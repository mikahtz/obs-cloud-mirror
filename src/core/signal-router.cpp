#include "signal-router.hpp"

#include <obs-frontend-api.h>
#include <obs-module.h>

#include <algorithm>
#include <cctype>
#include <cstring>

namespace CloudMirror {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

bool enum_vertical_cb(void *param, obs_output_t *out) {
    auto **found = static_cast<obs_output_t **>(param);
    if (!out) return true;

    const uint32_t flags = obs_output_get_flags(out);
    if ((flags & OBS_OUTPUT_ENCODED) == 0 || (flags & OBS_OUTPUT_VIDEO) == 0) {
        return true;
    }

    const char *raw_name = obs_output_get_name(out);
    const char *raw_id = obs_output_get_id(out);
    std::string name = raw_name ? to_lower(raw_name) : "";
    std::string id = raw_id ? to_lower(raw_id) : "";

    // Ignore our own interceptor outputs
    if (id == "obs_cloud_mirror_output") {
        return true;
    }

    bool looks_vertical = (name.find("vertical") != std::string::npos ||
                           name.find("aitum") != std::string::npos ||
                           name.find("backtrack") != std::string::npos);

    if (looks_vertical && obs_output_active(out)) {
        *found = obs_output_get_ref(out);
        return false; // Stop at first active vertical streaming output
    }
    return true;
}

struct EnumAudioEncCtx {
    int target_mixer = 0;
    obs_encoder_t *found = nullptr;
};

bool enum_audio_encoder_cb(void *param, obs_encoder_t *enc) {
    auto *ctx = static_cast<EnumAudioEncCtx *>(param);
    if (!enc) return true;
    if (obs_encoder_get_type(enc) != OBS_ENCODER_AUDIO) return true;
    if (!obs_encoder_active(enc)) return true;

    int mixer_idx = static_cast<int>(obs_encoder_get_mixer_index(enc));
    if (mixer_idx == ctx->target_mixer) {
        ctx->found = obs_encoder_get_ref(enc);
        return false;
    }
    return true;
}

bool enum_names_cb(void *param, obs_output_t *out) {
    auto *list = static_cast<std::vector<std::string> *>(param);
    if (!out) return true;
    const char *name = obs_output_get_name(out);
    const char *id = obs_output_get_id(out);
    if (name && id && std::strcmp(id, "obs_cloud_mirror_output") != 0) {
        list->emplace_back(name);
    }
    return true;
}

} // namespace

obs_encoder_t *SignalRouter::resolve_single_audio_encoder(StreamKind kind,
                                                          obs_output_t *source_output,
                                                          int mixer_index,
                                                          bool create_independent_audio,
                                                          bool &out_owns_encoder) {
    out_owns_encoder = false;
    int target_mixer = std::max(0, std::min(5, mixer_index));
    const char *kind_tag = (kind == StreamKind::Horizontal) ? "h" : "v";

    // 1. Check audio encoders directly attached to the source streaming output
    if (source_output) {
        for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
            obs_encoder_t *enc = obs_output_get_audio_encoder(source_output, i);
            if (!enc) continue;
            if (static_cast<int>(obs_encoder_get_mixer_index(enc)) == target_mixer) {
                blog(LOG_INFO,
                     "[obs-cloud-mirror] (%s) Reusing source output audio encoder on track %d (0 extra CPU)",
                     stream_kind_name(kind), target_mixer + 1);
                return obs_encoder_get_ref(enc);
            }
        }
    }

    // 2. If independent audio creation is disabled, avoid creating a new encoder.
    //    Otherwise still check if an active global encoder already encodes this exact track.
    EnumAudioEncCtx ctx{};
    ctx.target_mixer = target_mixer;
    obs_enum_encoders(enum_audio_encoder_cb, &ctx);
    if (ctx.found) {
        blog(LOG_INFO,
             "[obs-cloud-mirror] (%s) Reusing active global audio encoder on track %d (0 extra CPU)",
             stream_kind_name(kind), target_mixer + 1);
        return ctx.found;
    }

    if (!create_independent_audio) {
        blog(LOG_INFO,
             "[obs-cloud-mirror] (%s) Track %d is not active and independent encoder creation is disabled; skipping",
             stream_kind_name(kind), target_mixer + 1);
        return nullptr;
    }

    // 3. Create an isolated lightweight AAC encoder ONLY for this VOD interceptor output.
    //    Unique name per canvas (h/v) prevents collisions when both canvases pick the same track.
    //    (Video is NEVER re-encoded, and the live stream outputs are untouched.)
    std::string enc_name = std::string("obs_cloud_mirror_") + kind_tag +
                           "_audio_t" + std::to_string(target_mixer + 1);
    obs_data_t *settings = obs_data_create();
    obs_data_set_int(settings, "bitrate", 160);
    obs_encoder_t *new_enc = obs_audio_encoder_create(
        "ffmpeg_aac", enc_name.c_str(), settings,
        static_cast<size_t>(target_mixer), nullptr);
    obs_data_release(settings);

    if (new_enc) {
        obs_encoder_set_audio(new_enc, obs_get_audio());
        out_owns_encoder = true;
        blog(LOG_INFO,
             "[obs-cloud-mirror] (%s) Created isolated AAC audio encoder '%s' for track %d (VOD only)",
             stream_kind_name(kind), enc_name.c_str(), target_mixer + 1);
    }

    return new_enc;
}

uint8_t SignalRouter::detect_output_audio_mask(obs_output_t *source_output) {
    if (!source_output) return 0;
    uint8_t detected = 0;
    for (size_t i = 0; i < MAX_AUDIO_MIXES; ++i) {
        obs_encoder_t *enc = obs_output_get_audio_encoder(source_output, i);
        if (!enc) continue;
        int mixer_idx = static_cast<int>(obs_encoder_get_mixer_index(enc));
        if (mixer_idx >= 0 && mixer_idx < 6) {
            detected |= static_cast<uint8_t>(1u << mixer_idx);
        }
    }
    return detected;
}

std::vector<AudioTrackBinding> SignalRouter::resolve_audio_tracks(StreamKind kind,
                                                                  obs_output_t *source_output,
                                                                  uint8_t audio_track_mask,
                                                                  bool match_output_audio,
                                                                  bool create_independent_audio) {
    std::vector<AudioTrackBinding> bindings;
    uint8_t mask = (audio_track_mask & 0x3F);

    if (match_output_audio && source_output) {
        uint8_t detected = detect_output_audio_mask(source_output);
        if (detected != 0) {
            mask = detected;
            blog(LOG_INFO,
                 "[obs-cloud-mirror] (%s) Matching canvas output audio track mask: 0x%02X",
                 stream_kind_name(kind), mask);
        }
    }

    if (mask == 0) mask = 0x01; // Ensure at least track 1

    for (int track = 0; track < 6; ++track) {
        if ((mask & (1u << track)) == 0) continue;
        bool owns = false;
        obs_encoder_t *enc = resolve_single_audio_encoder(
            kind, source_output, track, create_independent_audio, owns);
        if (enc) {
            AudioTrackBinding b;
            b.mixer_index = track;
            b.encoder = enc;
            b.owns_encoder = owns;
            bindings.push_back(b);
        }
    }

    // Last resort: reuse primary stream audio encoder if nothing resolved
    if (bindings.empty() && source_output) {
        obs_encoder_t *primary = obs_output_get_audio_encoder(source_output, 0);
        if (primary) {
            AudioTrackBinding b;
            b.mixer_index = static_cast<int>(obs_encoder_get_mixer_index(primary));
            b.encoder = obs_encoder_get_ref(primary);
            b.owns_encoder = false;
            bindings.push_back(b);
        }
    }

    return bindings;
}

DiscoveredSignal SignalRouter::find_horizontal_signal(uint8_t audio_track_mask,
                                                        bool match_output_audio,
                                                        bool create_independent_audio) {
    DiscoveredSignal sig;
    sig.kind = StreamKind::Horizontal;

    obs_output_t *stream_out = obs_frontend_get_streaming_output();
    if (!stream_out) {
        return sig;
    }

    sig.output = stream_out; // Already ref-counted by obs_frontend_get_streaming_output()
    const char *name = obs_output_get_name(stream_out);
    sig.output_name = name ? name : "adv_stream";
    sig.is_active = obs_output_active(stream_out);

    obs_encoder_t *v_enc = obs_output_get_video_encoder(stream_out);
    if (v_enc) {
        sig.video_encoder = obs_encoder_get_ref(v_enc);
    }

    if (sig.is_active) {
        sig.audio_tracks = resolve_audio_tracks(
            StreamKind::Horizontal, stream_out, audio_track_mask,
            match_output_audio, create_independent_audio);
    }

    return sig;
}

DiscoveredSignal SignalRouter::find_vertical_signal(uint8_t audio_track_mask,
                                                      bool match_output_audio,
                                                      bool create_independent_audio) {
    DiscoveredSignal sig;
    sig.kind = StreamKind::Vertical;

    obs_output_t *found = nullptr;
    obs_enum_outputs(enum_vertical_cb, &found);

    if (!found) {
        return sig;
    }

    sig.output = found;
    const char *name = obs_output_get_name(found);
    sig.output_name = name ? name : "vertical_streaming";
    sig.is_active = obs_output_active(found);

    obs_encoder_t *v_enc = obs_output_get_video_encoder(found);
    if (v_enc) {
        sig.video_encoder = obs_encoder_get_ref(v_enc);
    }

    if (sig.is_active) {
        sig.audio_tracks = resolve_audio_tracks(
            StreamKind::Vertical, found, audio_track_mask,
            match_output_audio, create_independent_audio);
    }

    return sig;
}

std::vector<std::string> SignalRouter::list_candidate_output_names() {
    std::vector<std::string> names;
    obs_enum_outputs(enum_names_cb, &names);
    return names;
}

void SignalRouter::release_signal(DiscoveredSignal &sig) {
    if (sig.video_encoder) {
        obs_encoder_release(sig.video_encoder);
        sig.video_encoder = nullptr;
    }
    for (auto &t : sig.audio_tracks) {
        if (t.encoder) {
            obs_encoder_release(t.encoder);
            t.encoder = nullptr;
        }
    }
    sig.audio_tracks.clear();
    if (sig.output) {
        obs_output_release(sig.output);
        sig.output = nullptr;
    }
    sig.is_active = false;
}

} // namespace CloudMirror
