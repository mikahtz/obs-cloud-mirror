#include "stream-interceptor.hpp"

#include <obs-module.h>

#include <mutex>
#include <unordered_map>
#include <vector>

namespace CloudMirror {

namespace {

// Maps obs_output_t* -> InterceptorContext* safely (obs_output_get_type_data()
// returns obs_output_info.type_data, NOT the per-instance data pointer!).
std::mutex g_ctx_mutex;
std::unordered_map<obs_output_t *, InterceptorContext *> g_ctx_map;

const char *interceptor_get_name(void *type_data) {
    UNUSED_PARAMETER(type_data);
    return "Cloud Mirror Encoded Interceptor";
}

void *interceptor_create(obs_data_t *settings, obs_output_t *output) {
    UNUSED_PARAMETER(settings);
    auto *ctx = new InterceptorContext();
    ctx->output = output;
    {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        g_ctx_map[output] = ctx;
    }
    return ctx;
}

void interceptor_destroy(void *data) {
    auto *ctx = static_cast<InterceptorContext *>(data);
    if (ctx) {
        std::lock_guard<std::mutex> lock(g_ctx_mutex);
        g_ctx_map.erase(ctx->output);
    }
    delete ctx;
}

bool interceptor_start(void *data) {
    auto *ctx = static_cast<InterceptorContext *>(data);
    if (!ctx || !ctx->output || !ctx->muxer) {
        blog(LOG_ERROR, "[obs-cloud-mirror] interceptor_start: missing ctx/output/muxer");
        return false;
    }

    if (!obs_output_can_begin_data_capture(ctx->output, 0)) {
        blog(LOG_WARNING, "[obs-cloud-mirror] Output cannot begin data capture yet (%s)",
             stream_kind_name(ctx->kind));
        return false;
    }

    // Initialize any newly created independent AAC audio encoders BEFORE reading
    // sample_rate / frame_size / extradata or calling obs_output_begin_data_capture().
    // Without this, libobs calculate_batch_size() divides by frame_size == 0 (0xC0000094).
    // Already-active shared encoders are a safe no-op inside obs_encoder_initialize().
    if (!obs_output_initialize_encoders(ctx->output, 0)) {
        blog(LOG_ERROR, "[obs-cloud-mirror] obs_output_initialize_encoders failed (%s): %s",
             stream_kind_name(ctx->kind),
             obs_output_get_last_error(ctx->output) ? obs_output_get_last_error(ctx->output) : "unknown");
        return false;
    }

    obs_encoder_t *v_enc = obs_output_get_video_encoder(ctx->output);
    std::vector<obs_encoder_t *> a_encs;
    for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
        obs_encoder_t *enc = obs_output_get_audio_encoder(ctx->output, i);
        if (!enc) continue;
        uint32_t sr = obs_encoder_get_sample_rate(enc);
        size_t fs = obs_encoder_get_frame_size(enc);
        if (sr == 0 || fs == 0) {
            blog(LOG_ERROR,
                 "[obs-cloud-mirror] Audio encoder '%s' has invalid sample_rate=%u or frame_size=%zu (%s); aborting start to avoid divide-by-zero",
                 obs_encoder_get_name(enc) ? obs_encoder_get_name(enc) : "unknown",
                 sr, fs, stream_kind_name(ctx->kind));
            return false;
        }
        a_encs.push_back(enc);
    }

    if (!v_enc) {
        blog(LOG_ERROR, "[obs-cloud-mirror] Missing shared video encoder (%s)",
             stream_kind_name(ctx->kind));
        return false;
    }

    if (!ctx->muxer->open_from_encoders(v_enc, a_encs)) {
        blog(LOG_ERROR, "[obs-cloud-mirror] Failed to open in-memory muxer (%s)",
             stream_kind_name(ctx->kind));
        return false;
    }

    ctx->muxer_initialized = true;
    ctx->active = true;

    obs_output_begin_data_capture(ctx->output, 0);
    blog(LOG_INFO, "[obs-cloud-mirror] Zero-reencode capture started (%s, video=%s, audio_tracks=%zu)",
         stream_kind_name(ctx->kind),
         obs_encoder_get_codec(v_enc) ? obs_encoder_get_codec(v_enc) : "unknown",
         a_encs.size());
    return true;
}

void interceptor_stop(void *data, uint64_t ts) {
    UNUSED_PARAMETER(ts);
    auto *ctx = static_cast<InterceptorContext *>(data);
    if (!ctx) return;

    ctx->active = false;
    obs_output_end_data_capture(ctx->output);

    if (ctx->muxer && ctx->muxer_initialized) {
        ctx->muxer->close();
        ctx->muxer_initialized = false;
    }

    if (ctx->on_stopped_cb) {
        ctx->on_stopped_cb();
    }

    blog(LOG_INFO, "[obs-cloud-mirror] Capture stopped (%s), packets=%llu",
         stream_kind_name(ctx->kind),
         static_cast<unsigned long long>(ctx->packets_received.load()));
}

void interceptor_encoded_packet(void *data, struct encoder_packet *packet) {
    auto *ctx = static_cast<InterceptorContext *>(data);
    if (!ctx || !ctx->active || !ctx->muxer || !packet) {
        return;
    }

    ctx->packets_received.fetch_add(1, std::memory_order_relaxed);
    ctx->muxer->write_packet(packet);
}

struct obs_output_info g_interceptor_info = {
    /* id */ "obs_cloud_mirror_output",
    /* flags */ OBS_OUTPUT_AV | OBS_OUTPUT_ENCODED,
    /* get_name */ interceptor_get_name,
    /* create */ interceptor_create,
    /* destroy */ interceptor_destroy,
    /* start */ interceptor_start,
    /* stop */ interceptor_stop,
    /* raw_video */ nullptr,
    /* raw_audio */ nullptr,
    /* encoded_packet */ interceptor_encoded_packet,
};

} // namespace

void register_interceptor_output() {
    obs_register_output(&g_interceptor_info);
}

obs_output_t *create_interceptor_output(const char *name, StreamKind kind,
                                        std::shared_ptr<StreamMuxer> muxer,
                                        std::function<void()> on_stopped) {
    obs_output_t *out = obs_output_create("obs_cloud_mirror_output", name, nullptr, nullptr);
    if (!out) {
        blog(LOG_ERROR, "[obs-cloud-mirror] obs_output_create failed for %s", name);
        return nullptr;
    }
    InterceptorContext *ctx = get_interceptor_context(out);
    if (ctx) {
        ctx->kind = kind;
        ctx->muxer = std::move(muxer);
        ctx->on_stopped_cb = std::move(on_stopped);
    } else {
        blog(LOG_ERROR, "[obs-cloud-mirror] InterceptorContext missing from registry for %s", name);
    }
    return out;
}

InterceptorContext *get_interceptor_context(obs_output_t *output) {
    if (!output) return nullptr;
    std::lock_guard<std::mutex> lock(g_ctx_mutex);
    auto it = g_ctx_map.find(output);
    return (it != g_ctx_map.end()) ? it->second : nullptr;
}

} // namespace CloudMirror
