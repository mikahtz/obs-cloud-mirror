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

MirrorSession::MirrorSession(StreamKind kind, const PluginConfig &config)
    : kind_(kind), config_(config) {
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

    return format_filename_template(
        config_.filename_template, kind_, config_.container_format,
        date_ss.str(), time_ss.str());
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
    PluginConfig cfg = ConfigManager::instance().get_config();
    std::lock_guard<std::mutex> lock(mutex_);
    bool any_started = false;

    DiscoveredSignal h_sig;
    DiscoveredSignal v_sig;

    if (cfg.capture_target == CaptureTarget::Horizontal ||
        cfg.capture_target == CaptureTarget::Both) {
        h_sig = SignalRouter::find_horizontal_signal(
            cfg.horizontal_audio_track_mask,
            cfg.horizontal_match_output_audio,
            cfg.horizontal_create_independent_audio);
    }

    if (cfg.capture_target == CaptureTarget::Vertical ||
        cfg.capture_target == CaptureTarget::Both) {
        v_sig = SignalRouter::find_vertical_signal(
            cfg.vertical_audio_track_mask,
            cfg.vertical_match_output_audio,
            cfg.vertical_create_independent_audio);
    }

    // When capturing BOTH canvases, auto-create a shared "VOD <date>" folder in the cloud.
    PluginConfig session_cfg = cfg;
    if (cfg.capture_target == CaptureTarget::Both && (h_sig.is_active || v_sig.is_active)) {
        auto creds = ConfigManager::instance().get_config().credentials_for(cfg.active_provider);
        if (creds.is_connected()) {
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
            std::string vod_folder_name = format_both_vod_folder_name(date_ss.str());

            auto provider = create_provider(cfg.active_provider);
            std::string out_folder_id;
            std::string out_remote_path;
            std::string err;
            if (provider->ensure_folder(creds, cfg.gdrive_folder_id, cfg.remote_folder,
                                        vod_folder_name, out_folder_id, out_remote_path, err)) {
                session_cfg.gdrive_folder_id = out_folder_id;
                session_cfg.remote_folder = out_remote_path;
                ConfigManager::instance().update_credentials(cfg.active_provider, creds);
                blog(LOG_INFO, "[obs-cloud-mirror] Using VOD folder '%s' for Both mode",
                     vod_folder_name.c_str());
            } else {
                blog(LOG_WARNING,
                     "[obs-cloud-mirror] Could not create VOD folder '%s': %s (uploading to base folder)",
                     vod_folder_name.c_str(), err.c_str());
            }
        }
    }

    if (cfg.capture_target == CaptureTarget::Horizontal ||
        cfg.capture_target == CaptureTarget::Both) {
        if (h_sig.is_active) {
            horizontal_session_ =
                std::make_unique<MirrorSession>(StreamKind::Horizontal, session_cfg);
            any_started |= horizontal_session_->start(h_sig);
        } else {
            SignalRouter::release_signal(h_sig);
        }
    }

    if (cfg.capture_target == CaptureTarget::Vertical ||
        cfg.capture_target == CaptureTarget::Both) {
        if (v_sig.is_active) {
            vertical_session_ =
                std::make_unique<MirrorSession>(StreamKind::Vertical, session_cfg);
            any_started |= vertical_session_->start(v_sig);
        } else {
            SignalRouter::release_signal(v_sig);
        }
    }

    return any_started;
}

void UploadPipeline::stop_all() {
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
