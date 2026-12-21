#include "stream-interceptor.hpp"

#include <obs-module.h>

namespace CloudMirror {

namespace {

const char *interceptor_get_name(void *type_data) {
    UNUSED_PARAMETER(type_data);
    return "Cloud Mirror Encoded Interceptor";
}

void *interceptor_create(obs_data_t *settings, obs_output_t *output) {
    UNUSED_PARAMETER(settings);
    auto *ctx = new InterceptorContext();
    ctx->output = output;
    return ctx;
}

void interceptor_destroy(void *data) {
    auto *ctx = static_cast<InterceptorContext *>(data);
    delete ctx;
}

bool interceptor_start(void *data) {
    auto *ctx = static_cast<InterceptorContext *>(data);
    if (!ctx || !ctx->output || !ctx->muxer) {
        return false;
    }

    if (!obs_output_can_begin_data_capture(ctx->output, 0)) {
        blog(LOG_WARNING, "[obs-cloud-mirror] Output cannot begin data capture yet (%s)",
             stream_kind_name(ctx->kind));
        return false;
    }

    obs_encoder_t *v_enc = obs_output_get_video_encoder(ctx->output);
    std::vector<obs_encoder_t *> a_encs;
    for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
        obs_encoder_t *enc = obs_output_get_audio_encoder(ctx->output, i);
        if (enc) a_encs.push_back(enc);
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
    blog(LOG_INFO, "[obs-cloud-mirror] Zero-reencode capture started (%s)",
         stream_kind_name(ctx->kind));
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
        return nullptr;
    }
    auto *ctx = static_cast<InterceptorContext *>(obs_output_get_type_data(out));
    if (ctx) {
        ctx->kind = kind;
        ctx->muxer = std::move(muxer);
        ctx->on_stopped_cb = std::move(on_stopped);
    }
    return out;
}

InterceptorContext *get_interceptor_context(obs_output_t *output) {
    if (!output) return nullptr;
    return static_cast<InterceptorContext *>(obs_output_get_type_data(output));
}

} // namespace CloudMirror
