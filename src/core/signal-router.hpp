#pragma once

#include "types.hpp"

#include <obs.h>

#include <string>
#include <vector>

namespace CloudMirror {

struct AudioTrackBinding {
    int mixer_index = 0;                 // 0..5 (UI: Pista 1..6)
    obs_encoder_t *encoder = nullptr;    // Ref-counted
    bool owns_encoder = false;           // True only if a fallback AAC encoder was created
};

struct DiscoveredSignal {
    StreamKind kind = StreamKind::Horizontal;
    std::string output_name;
    obs_output_t *output = nullptr;                 // Caller must obs_output_release()
    obs_encoder_t *video_encoder = nullptr;         // Ref-counted
    std::vector<AudioTrackBinding> audio_tracks;    // One per checked track in audio_track_mask
    bool is_active = false;

    bool all_audio_reused() const {
        for (const auto &t : audio_tracks) {
            if (t.owns_encoder) return false;
        }
        return true;
    }
};

/**
 * Discovers active OBS streaming outputs (Horizontal program output and Aitum
 * Vertical plugin output) and resolves every selected audio track (1..6).
 *
 * Audio track reuse strategy (per selected track):
 *   1. If the target output already has an audio encoder on that track -> REUSE (0 extra CPU)
 *   2. If any other active OBS output has an audio encoder on that track -> REUSE (0 extra CPU)
 *   3. Otherwise, create a lightweight AAC encoder for that track.
 */
class SignalRouter {
public:
    static DiscoveredSignal find_horizontal_signal(uint8_t audio_track_mask,
                                                   bool match_output_audio = false,
                                                   bool create_independent_audio = true);
    static DiscoveredSignal find_vertical_signal(uint8_t audio_track_mask,
                                                 bool match_output_audio = false,
                                                 bool create_independent_audio = true);
    static std::vector<std::string> list_candidate_output_names();

    static void release_signal(DiscoveredSignal &sig);

private:
    static uint8_t detect_output_audio_mask(obs_output_t *source_output);
    static std::vector<AudioTrackBinding> resolve_audio_tracks(StreamKind kind,
                                                               obs_output_t *source_output,
                                                               uint8_t audio_track_mask,
                                                               bool match_output_audio,
                                                               bool create_independent_audio);
    static obs_encoder_t *resolve_single_audio_encoder(StreamKind kind,
                                                       obs_output_t *source_output,
                                                       int mixer_index,
                                                       bool create_independent_audio,
                                                       bool &out_owns_encoder);
};

} // namespace CloudMirror
