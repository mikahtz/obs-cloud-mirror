#pragma once

#include "chunk-buffer.hpp"
#include "types.hpp"

#include <obs.h>

#include <atomic>
#include <cstdint>
#include <map>
#include <memory>
#include <mutex>
#include <vector>

struct AVFormatContext;
struct AVIOContext;
struct AVStream;

namespace CloudMirror {

/**
 * In-memory FFmpeg muxer that writes encoded OBS packets (without re-encoding)
 * directly into a ChunkBuffer via a custom AVIOContext callback.
 *
 * Uses fragmented MP4 (movflags=frag_keyframe+empty_moov+default_base_moof) or
 * Matroska (MKV) so the stream is continuously valid and crash-safe while uploading.
 */
class StreamMuxer {
public:
    StreamMuxer(ContainerFormat format, std::shared_ptr<ChunkBuffer> buffer);
    ~StreamMuxer();

    bool open_from_encoders(obs_encoder_t *video_encoder,
                            const std::vector<obs_encoder_t *> &audio_encoders);
    bool write_packet(const struct encoder_packet *packet);
    void close();

    uint64_t bytes_muxed() const { return bytes_muxed_.load(); }
    bool is_open() const { return is_open_.load(); }

private:
    static int avio_write_callback(void *opaque, const uint8_t *buf, int buf_size);

    bool configure_video_stream(obs_encoder_t *video_encoder);
    bool configure_audio_stream(obs_encoder_t *audio_encoder, size_t track_slot);

    ContainerFormat format_;
    std::shared_ptr<ChunkBuffer> buffer_;

    std::mutex mutex_;
    AVFormatContext *fmt_ctx_ = nullptr;
    AVIOContext *avio_ctx_ = nullptr;
    uint8_t *avio_buffer_ = nullptr;
    AVStream *video_stream_ = nullptr;
    std::map<size_t, AVStream *> audio_streams_;

    bool has_video_dts_offset_ = false;
    std::map<size_t, int64_t> audio_start_dts_;
    int64_t video_start_dts_ = 0;
    int64_t video_timebase_num_ = 1;
    int64_t video_timebase_den_ = 30;

    std::atomic<bool> is_open_{false};
    std::atomic<uint64_t> bytes_muxed_{0};
    bool waiting_for_keyframe_ = true;
};

} // namespace CloudMirror
