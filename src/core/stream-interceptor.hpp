#pragma once

#include "stream-muxer.hpp"
#include "types.hpp"

#include <obs.h>

#include <atomic>
#include <functional>
#include <memory>
#include <string>

namespace CloudMirror {

/**
 * Custom OBS encoded output (OBS_OUTPUT_ENCODED | OBS_OUTPUT_AV) that shares the
 * exact video and audio obs_encoder_t* instances already used by the active stream.
 *
 * This guarantees ZERO additional video encoding overhead (critical for low-end PCs)
 * because OBS delivers identical encoded packets (H.264/HEVC/AV1 + AAC/Opus) straight
 * to our in-memory StreamMuxer.
 */
struct InterceptorContext {
    obs_output_t *output = nullptr;
    StreamKind kind = StreamKind::Horizontal;
    std::shared_ptr<StreamMuxer> muxer;
    std::atomic<bool> active{false};
    std::atomic<bool> muxer_initialized{false};
    std::atomic<uint64_t> packets_received{0};
    std::function<void()> on_stopped_cb;
};

/**
 * Registers the "obs_cloud_mirror_output" obs_output_info with libobs.
 * Call once from obs_module_load().
 */
void register_interceptor_output();

/**
 * Creates a new interceptor obs_output_t attached to the provided muxer.
 */
obs_output_t *create_interceptor_output(const char *name, StreamKind kind,
                                        std::shared_ptr<StreamMuxer> muxer,
                                        std::function<void()> on_stopped);

InterceptorContext *get_interceptor_context(obs_output_t *output);

} // namespace CloudMirror
