#include "upload-pipeline.hpp"

#include "../cloud/dropbox-provider.hpp"
#include "../cloud/gdrive-provider.hpp"
#include "config-manager.hpp"
#include "helpers.hpp"
#include "stream-interceptor.hpp"

#include <obs-module.h>

#include <chrono>
#include <ctime>
#include <iomanip>
#include <sstream>

namespace CloudMirror {

namespace {

std::shared_ptr<ICloudProvider> create_provider(CloudProviderType type) {
    switch (type) {
    case CloudProviderType::Dropbox:
        return std::make_shared<DropboxProvider>();
    case CloudProviderType::GoogleDrive:
        return std::make_shared<GoogleDriveProvider>();
    }
    return std::make_shared<GoogleDriveProvider>();
}

void replace_all(std::string &s, const std::string &from, const std::string &to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

} // namespace

MirrorSession::MirrorSession(StreamKind kind, const PluginConfig &config,
                             const std::string &date_override)
    : kind_(kind), config_(config), date_override_(date_override) {
    telemetry_.kind = kind;
    telemetry_.state = MirrorState::Idle;
}

MirrorSession::~MirrorSession() {
    stop();
}

std::string MirrorSession::build_remote_filename() const {
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif

    std::ostringstream date_ss, time_ss;
    date_ss << std::put_time(&tm_buf, "%Y-%m-%d");
    time_ss << std::put_time(&tm_buf, "%H-%M-%S");

    std::string date_str = date_override_.empty() ? date_ss.str() : date_override_;

    if (config_.capture_target == CaptureTarget::Both) {
        return format_both_vod_filename(kind_, config_.container_format, date_str);
    }

    return format_filename_template(
        config_.filename_template, kind_, config_.container_format,
        date_str, time_ss.str());
}

bool MirrorSession::start(const DiscoveredSignal &signal) {
    if (running_) return true;
    if (!signal.is_active || !signal.video_encoder) {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::WaitingForSignal;
        return false;
    }

    const OAuthCredentials &creds = config_.credentials_for(config_.active_provider);
    if (!creds.is_connected()) {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Error;
        telemetry_.last_error = std::string("Cuenta no conectada: ") +
                                provider_display_name(config_.active_provider);
        return false;
    }

    size_t aligned_chunk =
        align_chunk_size(config_.chunk_size_bytes, config_.active_provider);
    buffer_ = std::make_shared<ChunkBuffer>(aligned_chunk, config_.max_buffer_bytes);
    muxer_ = std::make_shared<StreamMuxer>(config_.container_format, buffer_);

    std::string out_name = (kind_ == StreamKind::Horizontal)
                               ? "obs_cloud_mirror_h_interceptor"
                               : "obs_cloud_mirror_v_interceptor";

    interceptor_out_ = create_interceptor_output(
        out_name.c_str(), kind_, muxer_, [this]() {
            if (buffer_) buffer_->finish();
        });

    if (!interceptor_out_) {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Error;
        telemetry_.last_error = "No se pudo crear la salida interceptora en OBS.";
        return false;
    }

    // Bind the EXACT SAME video encoder and all selected audio encoders
    obs_output_set_video_encoder(interceptor_out_, signal.video_encoder);
    for (size_t i = 0; i < signal.audio_tracks.size() && i < MAX_AUDIO_MIXES; ++i) {
        obs_output_set_audio_encoder(interceptor_out_, signal.audio_tracks[i].encoder, i);
    }

    bound_signal_ = signal;
    std::string filename = build_remote_filename();
    std::string remote_path = config_.remote_folder;
    if (!remote_path.empty() && remote_path.back() != '/') {
        remote_path += '/';
    }
    remote_path += filename;

    {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Active;
        telemetry_.remote_filename = remote_path;
        telemetry_.last_error.clear();
        telemetry_.bytes_muxed = 0;
        telemetry_.bytes_uploaded = 0;
        telemetry_.buffered_bytes = 0;
        telemetry_.upload_kbps = 0.0;
        telemetry_.retries = 0;
        telemetry_.using_shared_video_encoder = true;
        telemetry_.using_shared_audio_encoder = signal.all_audio_reused();
    }

    cancel_requested_ = false;
    running_ = true;

    if (!obs_output_start(interceptor_out_)) {
        running_ = false;
        obs_output_release(interceptor_out_);
        interceptor_out_ = nullptr;
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Error;
        telemetry_.last_error = "No se pudo iniciar la captura de paquetes.";
        return false;
    }

    auto provider = create_provider(config_.active_provider);
    upload_thread_ = std::thread(
        &MirrorSession::upload_worker_loop, this, provider, remote_path,
        std::string(container_mime_type(config_.container_format)));

    return true;
}

void MirrorSession::stop() {
    if (!running_ && !upload_thread_.joinable() && !interceptor_out_) {
        return;
    }

    {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        if (telemetry_.state == MirrorState::Active) {
            telemetry_.state = MirrorState::Finalizing;
        }
    }

    if (interceptor_out_) {
        InterceptorContext *ctx = get_interceptor_context(interceptor_out_);
        if (ctx) {
            captured_packets_.store(ctx->packets_received.load(std::memory_order_relaxed),
                                    std::memory_order_relaxed);
        }
        obs_output_stop(interceptor_out_);
        obs_output_release(interceptor_out_);
        interceptor_out_ = nullptr;
    }

    if (buffer_) {
        buffer_->finish();
    }

    if (upload_thread_.joinable()) {
        upload_thread_.join();
    }

    SignalRouter::release_signal(bound_signal_);
    running_ = false;

    std::lock_guard<std::mutex> lock(tel_mutex_);
    if (telemetry_.state != MirrorState::Error) {
        telemetry_.state = MirrorState::Idle;
    }
}

void MirrorSession::upload_worker_loop(std::shared_ptr<ICloudProvider> provider,
                                       std::string remote_path,
                                       std::string mime_type) {
    UploadSession session;
    session.folder_id = config_.gdrive_folder_id;
    std::string err;

    auto creds = ConfigManager::instance().get_config().credentials_for(config_.active_provider);
    if (!provider->begin_upload_session(creds, remote_path, mime_type, session, err)) {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Error;
        telemetry_.last_error = err.empty() ? "Error iniciando sesión de subida" : err;
        buffer_->abort();
        return;
    }

    // Persist refreshed token if provider renewed it
    ConfigManager::instance().update_credentials(config_.active_provider, creds);

    auto start_time = std::chrono::steady_clock::now();
    UploadChunk chunk;

    while (buffer_->pop(chunk)) {
        if (cancel_requested_) {
            provider->cancel_session(creds, session);
            break;
        }

        bool uploaded = false;
        constexpr int kMaxRetries = 5;
        for (int attempt = 0; attempt < kMaxRetries; ++attempt) {
            if (provider->upload_chunk(creds, session, chunk, err)) {
                uploaded = true;
                break;
            }
            {
                std::lock_guard<std::mutex> lock(tel_mutex_);
                telemetry_.retries++;
                telemetry_.last_error = err;
            }
            // Exponential backoff: 1s, 2s, 4s, 8s, 16s
            int delay_sec = 1 << attempt;
            std::this_thread::sleep_for(std::chrono::seconds(delay_sec));
        }

        if (!uploaded) {
            std::lock_guard<std::mutex> lock(tel_mutex_);
            telemetry_.state = MirrorState::Error;
            telemetry_.last_error = "Fallo al subir bloque tras varios reintentos: " + err;
            provider->cancel_session(creds, session);
            buffer_->abort();
            return;
        }

        auto elapsed = std::chrono::duration<double>(
            std::chrono::steady_clock::now() - start_time).count();
        uint64_t uploaded_total = chunk.offset + chunk.data.size();

        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.bytes_uploaded = uploaded_total;
        telemetry_.bytes_muxed = muxer_ ? muxer_->bytes_muxed() : uploaded_total;
        telemetry_.buffered_bytes = buffer_->buffered_bytes();
        telemetry_.upload_kbps = (elapsed > 0.1) ? (uploaded_total * 8.0 / 1000.0) / elapsed : 0.0;
        telemetry_.last_error.clear();

        if (chunk.is_final) {
            break;
        }
    }

    if (captured_packets_.load(std::memory_order_relaxed) == 0 &&
        telemetry_.bytes_uploaded == 0) {
        blog(LOG_WARNING,
             "[obs-cloud-mirror] Skipping finalize for %s (%s): 0 media packets captured",
             remote_path.c_str(), stream_kind_name(kind_));
        provider->cancel_session(creds, session);
        return;
    }

    if (!provider->finalize_session(creds, session, err)) {
        std::lock_guard<std::mutex> lock(tel_mutex_);
        telemetry_.state = MirrorState::Error;
        telemetry_.last_error = err.empty() ? "Error finalizando archivo en la nube" : err;
        return;
    }

    blog(LOG_INFO, "[obs-cloud-mirror] Finished uploading %s (%s)",
         remote_path.c_str(), stream_kind_name(kind_));
}

StreamTelemetry MirrorSession::telemetry() const {
    std::lock_guard<std::mutex> lock(tel_mutex_);
    StreamTelemetry snap = telemetry_;
    if (muxer_) snap.bytes_muxed = muxer_->bytes_muxed();
    if (buffer_) snap.buffered_bytes = buffer_->buffered_bytes();
    return snap;
}

// =============================================================================
// UploadPipeline
// =============================================================================

UploadPipeline &UploadPipeline::instance() {
    static UploadPipeline pipeline;
    return pipeline;
}

bool UploadPipeline::start_active_targets() {
    // Stop any previous retry watcher before starting a fresh session
    stop_retry_ = true;
    if (retry_thread_.joinable()) {
        retry_thread_.join();
    }
    stop_retry_ = false;

    PluginConfig cfg = ConfigManager::instance().get_config();
    auto now = std::chrono::system_clock::now();
    std::time_t tt = std::chrono::system_clock::to_time_t(now);
    std::tm tm_buf{};
#ifdef _WIN32
    localtime_s(&tm_buf, &tt);
#else
    localtime_r(&tt, &tm_buf);
#endif
    std::ostringstream date_ss;
    date_ss << std::put_time(&tm_buf, "%Y-%m-%d");
    std::string vod_date_str = date_ss.str();

    std::lock_guard<std::mutex> lock(mutex_);
    bool want_h = (cfg.capture_target == CaptureTarget::Horizontal ||
                   cfg.capture_target == CaptureTarget::Both);
    bool want_v = (cfg.capture_target == CaptureTarget::Vertical ||
                   cfg.capture_target == CaptureTarget::Both);

    // Prepare shared "VOD <date>" folder once when Both mode is selected
    PluginConfig session_cfg = cfg;
    bool vod_folder_ready = (cfg.capture_target != CaptureTarget::Both);
    auto ensure_both_folder = [&]() {
        if (vod_folder_ready) return;
        auto creds = ConfigManager::instance().get_config().credentials_for(cfg.active_provider);
        if (!creds.is_connected()) return;
        std::string vod_folder_name = format_both_vod_folder_name(vod_date_str);
        auto provider = create_provider(cfg.active_provider);
        std::string out_folder_id;
        std::string out_remote_path;
        std::string err;
        if (provider->ensure_folder(creds, cfg.gdrive_folder_id, cfg.remote_folder,
                                    vod_folder_name, out_folder_id, out_remote_path, err)) {
            session_cfg.gdrive_folder_id = out_folder_id;
            session_cfg.remote_folder = out_remote_path;
            vod_folder_ready = true;
            ConfigManager::instance().update_credentials(cfg.active_provider, creds);
            blog(LOG_INFO, "[obs-cloud-mirror] Using VOD folder '%s' for Both mode",
                 vod_folder_name.c_str());
        } else {
            blog(LOG_WARNING,
                 "[obs-cloud-mirror] Could not create VOD folder '%s': %s (uploading to base folder)",
                 vod_folder_name.c_str(), err.c_str());
            vod_folder_ready = true;
        }
    };

    bool started_h = false;
    bool started_v = false;

    if (want_h) {
        DiscoveredSignal h_sig = SignalRouter::find_horizontal_signal(
            cfg.horizontal_audio_track_mask,
            cfg.horizontal_match_output_audio,
            cfg.horizontal_create_independent_audio);
        if (h_sig.is_active) {
            ensure_both_folder();
            horizontal_session_ =
                std::make_unique<MirrorSession>(StreamKind::Horizontal, session_cfg, vod_date_str);
            started_h = horizontal_session_->start(h_sig);
        } else {
            SignalRouter::release_signal(h_sig);
            blog(LOG_INFO, "[obs-cloud-mirror] Horizontal signal not active yet; will retry");
        }
    }

    if (want_v) {
        DiscoveredSignal v_sig = SignalRouter::find_vertical_signal(
            cfg.vertical_audio_track_mask,
            cfg.vertical_match_output_audio,
            cfg.vertical_create_independent_audio);
        if (v_sig.is_active) {
            ensure_both_folder();
            vertical_session_ =
                std::make_unique<MirrorSession>(StreamKind::Vertical, session_cfg, vod_date_str);
            started_v = vertical_session_->start(v_sig);
        } else {
            SignalRouter::release_signal(v_sig);
            blog(LOG_INFO, "[obs-cloud-mirror] Vertical signal not active yet (still connecting?); will retry up to 30s");
        }
    }

    // If a requested canvas wasn't connected yet (e.g. Aitum Vertical RTMP handshake takes ~4-6s),
    // poll once per second for up to 30s and attach it into the exact same VOD folder.
    if ((want_h && !started_h) || (want_v && !started_v)) {
        PluginConfig retry_cfg = session_cfg;
        bool need_h = (want_h && !started_h);
        bool need_v = (want_v && !started_v);
        bool need_folder = !vod_folder_ready;
        retry_thread_ = std::thread([this, retry_cfg, vod_date_str, need_h, need_v, need_folder]() mutable {
            for (int attempt = 0; attempt < 30 && !stop_retry_.load(); ++attempt) {
                std::this_thread::sleep_for(std::chrono::seconds(1));
                if (stop_retry_.load()) break;

                std::lock_guard<std::mutex> lock(mutex_);
                if (stop_retry_.load()) break;

                auto maybe_create_folder = [&]() {
                    if (!need_folder) return;
                    auto creds = ConfigManager::instance().get_config().credentials_for(retry_cfg.active_provider);
                    if (!creds.is_connected()) return;
                    std::string vod_folder_name = format_both_vod_folder_name(vod_date_str);
                    auto provider = create_provider(retry_cfg.active_provider);
                    std::string out_fid, out_path, err;
                    if (provider->ensure_folder(creds, retry_cfg.gdrive_folder_id, retry_cfg.remote_folder,
                                                vod_folder_name, out_fid, out_path, err)) {
                        retry_cfg.gdrive_folder_id = out_fid;
                        retry_cfg.remote_folder = out_path;
                        ConfigManager::instance().update_credentials(retry_cfg.active_provider, creds);
                        blog(LOG_INFO, "[obs-cloud-mirror] Using VOD folder '%s' for Both mode",
                             vod_folder_name.c_str());
                    }
                    need_folder = false;
                };

                if (need_h && (!horizontal_session_ || !horizontal_session_->is_running())) {
                    DiscoveredSignal h_sig = SignalRouter::find_horizontal_signal(
                        retry_cfg.horizontal_audio_track_mask,
                        retry_cfg.horizontal_match_output_audio,
                        retry_cfg.horizontal_create_independent_audio);
                    if (h_sig.is_active) {
                        maybe_create_folder();
                        horizontal_session_ =
                            std::make_unique<MirrorSession>(StreamKind::Horizontal, retry_cfg, vod_date_str);
                        if (horizontal_session_->start(h_sig)) {
                            blog(LOG_INFO, "[obs-cloud-mirror] Horizontal session started on retry #%d", attempt + 1);
                            need_h = false;
                        }
                    } else {
                        SignalRouter::release_signal(h_sig);
                    }
                }

                if (need_v && (!vertical_session_ || !vertical_session_->is_running())) {
                    DiscoveredSignal v_sig = SignalRouter::find_vertical_signal(
                        retry_cfg.vertical_audio_track_mask,
                        retry_cfg.vertical_match_output_audio,
                        retry_cfg.vertical_create_independent_audio);
                    if (v_sig.is_active) {
                        maybe_create_folder();
                        vertical_session_ =
                            std::make_unique<MirrorSession>(StreamKind::Vertical, retry_cfg, vod_date_str);
                        if (vertical_session_->start(v_sig)) {
                            blog(LOG_INFO, "[obs-cloud-mirror] Vertical session started on retry #%d", attempt + 1);
                            need_v = false;
                        }
                    } else {
                        SignalRouter::release_signal(v_sig);
                    }
                }

                if (!need_h && !need_v) break;
            }
        });
    }

    return started_h || started_v;
}

void UploadPipeline::stop_all() {
    stop_retry_ = true;
    if (retry_thread_.joinable()) {
        retry_thread_.join();
    }
    std::lock_guard<std::mutex> lock(mutex_);
    if (horizontal_session_) {
        horizontal_session_->stop();
        horizontal_session_.reset();
    }
    if (vertical_session_) {
        vertical_session_->stop();
        vertical_session_.reset();
    }
}

bool UploadPipeline::is_any_running() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return (horizontal_session_ && horizontal_session_->is_running()) ||
           (vertical_session_ && vertical_session_->is_running());
}

std::vector<StreamTelemetry> UploadPipeline::get_telemetry() const {
    std::lock_guard<std::mutex> lock(mutex_);
    std::vector<StreamTelemetry> out;
    if (horizontal_session_) out.push_back(horizontal_session_->telemetry());
    if (vertical_session_) out.push_back(vertical_session_->telemetry());
    return out;
}

void UploadPipeline::on_obs_stream_started() {
    if (ConfigManager::instance().get_config().auto_start_with_stream) {
        start_active_targets();
    }
}

void UploadPipeline::on_obs_stream_stopped() {
    stop_all();
}

} // namespace CloudMirror
