#include "stream-muxer.hpp"

#include <obs-module.h>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/mathematics.h>
#include <libavutil/opt.h>
}

#include <cstring>

namespace CloudMirror {

namespace {

constexpr int kAvioBufferSize = 64 * 1024; // 64 KiB internal FFmpeg write buffer

AVCodecID map_codec_id(const char *obs_codec) {
    if (!obs_codec) return AV_CODEC_ID_NONE;
    if (std::strcmp(obs_codec, "h264") == 0) return AV_CODEC_ID_H264;
    if (std::strcmp(obs_codec, "hevc") == 0) return AV_CODEC_ID_HEVC;
    if (std::strcmp(obs_codec, "av1") == 0) return AV_CODEC_ID_AV1;
    if (std::strcmp(obs_codec, "aac") == 0) return AV_CODEC_ID_AAC;
    if (std::strcmp(obs_codec, "opus") == 0) return AV_CODEC_ID_OPUS;
    return AV_CODEC_ID_NONE;
}

} // namespace

StreamMuxer::StreamMuxer(ContainerFormat format, std::shared_ptr<ChunkBuffer> buffer)
    : format_(format), buffer_(std::move(buffer)) {}

StreamMuxer::~StreamMuxer() {
    close();
}

int StreamMuxer::avio_write_callback(void *opaque, const uint8_t *buf, int buf_size) {
    auto *self = static_cast<StreamMuxer *>(opaque);
    if (!self || !self->buffer_ || !buf || buf_size <= 0) {
        return buf_size;
    }

    self->buffer_->push(buf, static_cast<size_t>(buf_size));
    self->bytes_muxed_.fetch_add(static_cast<uint64_t>(buf_size), std::memory_order_relaxed);
    return buf_size;
}

bool StreamMuxer::configure_video_stream(obs_encoder_t *video_encoder) {
    if (!video_encoder || !fmt_ctx_) return false;

    const char *codec_name = obs_encoder_get_codec(video_encoder);
    AVCodecID codec_id = map_codec_id(codec_name);
    if (codec_id == AV_CODEC_ID_NONE) {
        blog(LOG_ERROR, "[obs-cloud-mirror] Unsupported video codec: %s",
             codec_name ? codec_name : "(null)");
        return false;
    }

    video_stream_ = avformat_new_stream(fmt_ctx_, nullptr);
    if (!video_stream_) return false;

    AVCodecParameters *par = video_stream_->codecpar;
    par->codec_type = AVMEDIA_TYPE_VIDEO;
    par->codec_id = codec_id;
    par->width = static_cast<int>(obs_encoder_get_width(video_encoder));
    par->height = static_cast<int>(obs_encoder_get_height(video_encoder));

    video_t *video = obs_encoder_video(video_encoder);
    if (video) {
        const struct video_output_info *voi = video_output_get_info(video);
        if (voi && voi->fps_num > 0 && voi->fps_den > 0) {
            video_stream_->avg_frame_rate = {static_cast<int>(voi->fps_num),
                                             static_cast<int>(voi->fps_den)};
            video_timebase_num_ = voi->fps_den;
            video_timebase_den_ = voi->fps_num;
        }
    }

    video_stream_->time_base = {static_cast<int>(video_timebase_num_),
                                static_cast<int>(video_timebase_den_)};

    uint8_t *extra = nullptr;
    size_t extra_size = 0;
    if (obs_encoder_get_extra_data(video_encoder, &extra, &extra_size) && extra && extra_size > 0) {
        par->extradata = static_cast<uint8_t *>(av_mallocz(extra_size + AV_INPUT_BUFFER_PADDING_SIZE));
        if (par->extradata) {
            std::memcpy(par->extradata, extra, extra_size);
            par->extradata_size = static_cast<int>(extra_size);
        }
    }

    return true;
}

bool StreamMuxer::configure_audio_stream(obs_encoder_t *audio_encoder, size_t track_slot) {
    if (!audio_encoder || !fmt_ctx_) return true; // Video-only fallback permitted

    const char *codec_name = obs_encoder_get_codec(audio_encoder);
    AVCodecID codec_id = map_codec_id(codec_name);
    if (codec_id == AV_CODEC_ID_NONE) {
        blog(LOG_WARNING, "[obs-cloud-mirror] Unsupported audio codec: %s",
             codec_name ? codec_name : "(null)");
        return true;
    }

    AVStream *a_stream = avformat_new_stream(fmt_ctx_, nullptr);
    if (!a_stream) return false;

    AVCodecParameters *par = a_stream->codecpar;
    par->codec_type = AVMEDIA_TYPE_AUDIO;
    par->codec_id = codec_id;
    par->sample_rate = static_cast<int>(obs_encoder_get_sample_rate(audio_encoder));

    audio_t *audio = obs_encoder_audio(audio_encoder);
    if (audio) {
        const struct audio_output_info *aoi = audio_output_get_info(audio);
        int channels = aoi ? static_cast<int>(get_audio_channels(aoi->speakers)) : 2;
        av_channel_layout_default(&par->ch_layout, channels);
    } else {
        av_channel_layout_default(&par->ch_layout, 2);
    }

    int tb_den = (par->sample_rate > 0) ? par->sample_rate : 48000;
    a_stream->time_base = {1, tb_den};

    uint8_t *extra = nullptr;
    size_t extra_size = 0;
    if (obs_encoder_get_extra_data(audio_encoder, &extra, &extra_size) && extra && extra_size > 0) {
        par->extradata = static_cast<uint8_t *>(av_mallocz(extra_size + AV_INPUT_BUFFER_PADDING_SIZE));
        if (par->extradata) {
            std::memcpy(par->extradata, extra, extra_size);
            par->extradata_size = static_cast<int>(extra_size);
        }
    }

    audio_streams_[track_slot] = a_stream;
    return true;
}

bool StreamMuxer::open_from_encoders(obs_encoder_t *video_encoder,
                                     const std::vector<obs_encoder_t *> &audio_encoders) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (is_open_) return true;

    const char *mux_name = container_ffmpeg_name(format_);
    if (avformat_alloc_output_context2(&fmt_ctx_, nullptr, mux_name, nullptr) < 0 || !fmt_ctx_) {
        blog(LOG_ERROR, "[obs-cloud-mirror] avformat_alloc_output_context2 failed for %s", mux_name);
        return false;
    }

    avio_buffer_ = static_cast<uint8_t *>(av_malloc(kAvioBufferSize));
    if (!avio_buffer_) {
        avformat_free_context(fmt_ctx_);
        fmt_ctx_ = nullptr;
        return false;
    }

    avio_ctx_ = avio_alloc_context(
        avio_buffer_, kAvioBufferSize, /* write_flag */ 1, this,
        /* read */ nullptr, avio_write_callback, /* seek */ nullptr);
    if (!avio_ctx_) {
        av_free(avio_buffer_);
        avio_buffer_ = nullptr;
        avformat_free_context(fmt_ctx_);
        fmt_ctx_ = nullptr;
        return false;
    }

    fmt_ctx_->pb = avio_ctx_;
    fmt_ctx_->flags |= AVFMT_FLAG_CUSTOM_IO | AVFMT_FLAG_NONBLOCK;

    audio_streams_.clear();
    audio_start_dts_.clear();

    if (!configure_video_stream(video_encoder)) {
        close();
        return false;
    }
    for (size_t i = 0; i < audio_encoders.size(); ++i) {
        if (!configure_audio_stream(audio_encoders[i], i)) {
            close();
            return false;
        }
    }

    AVDictionary *opts = nullptr;
    if (format_ == ContainerFormat::FragmentedMP4) {
        // Streamable fMP4: no seeking required, playable even if interrupted mid-stream
        av_dict_set(&opts, "movflags",
                    "frag_keyframe+empty_moov+default_base_moof+faststart", 0);
    }

    int ret = avformat_write_header(fmt_ctx_, &opts);
    av_dict_free(&opts);
    if (ret < 0) {
        blog(LOG_ERROR, "[obs-cloud-mirror] avformat_write_header failed: %d", ret);
        close();
        return false;
    }

    has_video_dts_offset_ = false;
    waiting_for_keyframe_ = true;
    is_open_ = true;
    return true;
}

bool StreamMuxer::write_packet(const struct encoder_packet *packet) {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!is_open_ || !fmt_ctx_ || !packet || !packet->data || packet->size == 0) {
        return false;
    }

    // Always start the intercepted backup on a clean video keyframe (IDR)
    if (waiting_for_keyframe_) {
        if (packet->type == OBS_ENCODER_VIDEO && packet->keyframe) {
            waiting_for_keyframe_ = false;
        } else {
            return true;
        }
    }

    AVStream *stream = nullptr;
    if (packet->type == OBS_ENCODER_VIDEO) {
        stream = video_stream_;
    } else {
        auto it = audio_streams_.find(packet->track_idx);
        if (it != audio_streams_.end()) {
            stream = it->second;
        }
    }
    if (!stream) return true;

    AVPacket *pkt = av_packet_alloc();
    if (!pkt) return false;

    if (av_new_packet(pkt, static_cast<int>(packet->size)) < 0) {
        av_packet_free(&pkt);
        return false;
    }
    std::memcpy(pkt->data, packet->data, packet->size);
    pkt->stream_index = stream->index;

    AVRational src_tb = {packet->timebase_num, packet->timebase_den};
    int64_t pts = packet->pts;
    int64_t dts = packet->dts;

    if (packet->type == OBS_ENCODER_VIDEO) {
        if (!has_video_dts_offset_) {
            video_start_dts_ = dts;
            has_video_dts_offset_ = true;
        }
        pts -= video_start_dts_;
        dts -= video_start_dts_;
        if (packet->keyframe) {
            pkt->flags |= AV_PKT_FLAG_KEY;
        }
    } else {
        auto &start_dts = audio_start_dts_[packet->track_idx];
        if (start_dts == 0 && dts != 0) {
            start_dts = dts;
        }
        pts -= start_dts;
        dts -= start_dts;
    }

    pkt->pts = av_rescale_q(pts, src_tb, stream->time_base);
    pkt->dts = av_rescale_q(dts, src_tb, stream->time_base);
    if (pkt->pts < pkt->dts) {
        pkt->pts = pkt->dts;
    }

    int ret = av_interleaved_write_frame(fmt_ctx_, pkt);
    av_packet_free(&pkt);
    return ret >= 0;
}

void StreamMuxer::close() {
    std::lock_guard<std::mutex> lock(mutex_);
    if (!fmt_ctx_) {
        is_open_ = false;
        return;
    }

    if (is_open_) {
        av_write_trailer(fmt_ctx_);
        if (avio_ctx_) {
            avio_flush(avio_ctx_);
        }
    }

    if (avio_ctx_) {
        av_freep(&avio_ctx_->buffer);
        avio_context_free(&avio_ctx_);
        avio_buffer_ = nullptr;
    }

    avformat_free_context(fmt_ctx_);
    fmt_ctx_ = nullptr;
    video_stream_ = nullptr;
    audio_streams_.clear();
    audio_start_dts_.clear();
    is_open_ = false;
}

} // namespace CloudMirror
