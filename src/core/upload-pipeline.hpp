#pragma once

#include "../cloud/cloud-provider.hpp"
#include "chunk-buffer.hpp"
#include "signal-router.hpp"
#include "stream-muxer.hpp"
#include "types.hpp"

#include <atomic>
#include <memory>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

namespace CloudMirror {

/**
 * Owns one active mirror session for a single StreamKind (Horizontal or Vertical).
 * Wires: DiscoveredSignal -> Interceptor obs_output -> StreamMuxer -> ChunkBuffer -> CloudProvider.
 */
class MirrorSession {
public:
    MirrorSession(StreamKind kind, const PluginConfig &config,
                  const std::string &date_override = {});
    ~MirrorSession();

    bool start(const DiscoveredSignal &signal);
    void stop();

    StreamTelemetry telemetry() const;
    bool is_running() const { return running_.load(); }
    StreamKind kind() const { return kind_; }

private:
    void upload_worker_loop(std::shared_ptr<ICloudProvider> provider,
                            std::string remote_path,
                            std::string mime_type);
    std::string build_remote_filename() const;

    StreamKind kind_;
    PluginConfig config_;
    std::string date_override_;

    std::shared_ptr<ChunkBuffer> buffer_;
    std::shared_ptr<StreamMuxer> muxer_;
    obs_output_t *interceptor_out_ = nullptr;
    DiscoveredSignal bound_signal_;
    std::atomic<uint64_t> captured_packets_{0};

    std::thread upload_thread_;
    std::atomic<bool> running_{false};
    std::atomic<bool> cancel_requested_{false};

    mutable std::mutex tel_mutex_;
    StreamTelemetry telemetry_;
};

/**
 * Singleton coordinator managing Horizontal and/or Vertical mirror sessions
 * based on PluginConfig::capture_target.
 */
class UploadPipeline {
public:
    static UploadPipeline &instance();

    bool start_active_targets();
    void stop_all();
    bool is_any_running() const;

    std::vector<StreamTelemetry> get_telemetry() const;

    void on_obs_stream_started();
    void on_obs_stream_stopped();

private:
    UploadPipeline() = default;

    mutable std::mutex mutex_;
    std::unique_ptr<MirrorSession> horizontal_session_;
    std::unique_ptr<MirrorSession> vertical_session_;
    std::thread retry_thread_;
    std::atomic<bool> stop_retry_{false};
};

} // namespace CloudMirror
