#pragma once

#include <cstdint>
#include <string>

namespace CloudMirror {

enum class CaptureTarget : int {
    Horizontal = 0, // Main OBS program streaming output
    Vertical = 1,   // Aitum Vertical streaming output
    Both = 2        // Intercept both signals independently
};

enum class CloudProviderType : int {
    Dropbox = 0,
    GoogleDrive = 1
};

enum class ContainerFormat : int {
    FragmentedMP4 = 0, // .mp4 (fMP4 - streamable, crash-resilient, widely compatible)
    Matroska = 1       // .mkv (ultra crash-resilient)
};

enum class StreamKind : int {
    Horizontal = 0,
    Vertical = 1
};

enum class MirrorState : int {
    Idle = 0,
    WaitingForSignal = 1,
    Active = 2,
    Finalizing = 3,
    Error = 4
};

struct OAuthCredentials {
    std::string client_id;
    std::string client_secret; // Optional for public PKCE apps
    std::string access_token;
    std::string refresh_token;
    int64_t expires_at_unix = 0;
    std::string account_email;
    std::string account_name;

    bool is_connected() const {
        return !refresh_token.empty() || !access_token.empty();
    }
};

struct PluginConfig {
    CaptureTarget capture_target = CaptureTarget::Horizontal;
    CloudProviderType active_provider = CloudProviderType::GoogleDrive;
    ContainerFormat container_format = ContainerFormat::FragmentedMP4;

    // Legacy shared bitmask (kept in sync with horizontal_audio_track_mask for older configs)
    uint8_t audio_track_mask = 0x01;

    // Per-canvas audio track selection (bit 0 = Track 1, ..., bit 5 = Track 6)
    uint8_t horizontal_audio_track_mask = 0x01;
    bool horizontal_match_output_audio = true;
    bool horizontal_create_independent_audio = true;

    uint8_t vertical_audio_track_mask = 0x01;
    bool vertical_match_output_audio = true;
    bool vertical_create_independent_audio = true;

    // Destination folder inside the cloud service (path for Dropbox/OneDrive)
    std::string remote_folder = "/OBS-Backups";

    // Optional Google Drive folder ID (or full Drive folder URL; overrides root)
    std::string gdrive_folder_id;

    // Filename template: {date}, {time}, {kind} (horizontal/vertical)
    std::string filename_template = "stream_{kind}_{date}_{time}";

    // Auto-start mirroring when OBS starts streaming
    bool auto_start_with_stream = true;

    // Chunk size in bytes (must align to provider requirements: 256 KiB / 320 KiB)
    // Default 5 MiB (divisible by both 256 KiB and 320 KiB -> 16 * 320 KiB = 20 * 256 KiB!)
    size_t chunk_size_bytes = 5 * 1024 * 1024;

    // Max RAM buffer before pausing oldest push warning (default 64 MiB per stream)
    size_t max_buffer_bytes = 64 * 1024 * 1024;

    OAuthCredentials dropbox;
    OAuthCredentials gdrive;

    OAuthCredentials &credentials_for(CloudProviderType type) {
        switch (type) {
        case CloudProviderType::Dropbox:
            return dropbox;
        case CloudProviderType::GoogleDrive:
        default:
            return gdrive;
        }
    }

    const OAuthCredentials &credentials_for(CloudProviderType type) const {
        switch (type) {
        case CloudProviderType::Dropbox:
            return dropbox;
        case CloudProviderType::GoogleDrive:
        default:
            return gdrive;
        }
    }
};

struct StreamTelemetry {
    StreamKind kind = StreamKind::Horizontal;
    MirrorState state = MirrorState::Idle;
    std::string remote_filename;
    std::string last_error;
    uint64_t bytes_muxed = 0;
    uint64_t bytes_uploaded = 0;
    uint64_t buffered_bytes = 0;
    double upload_kbps = 0.0;
    uint32_t retries = 0;
    bool using_shared_video_encoder = true;
    bool using_shared_audio_encoder = true;
};

inline const char *provider_display_name(CloudProviderType p) {
    switch (p) {
    case CloudProviderType::Dropbox:
        return "Dropbox";
    case CloudProviderType::GoogleDrive:
        return "Google Drive";
    }
    return "Unknown";
}

inline const char *provider_key(CloudProviderType p) {
    switch (p) {
    case CloudProviderType::Dropbox:
        return "dropbox";
    case CloudProviderType::GoogleDrive:
        return "gdrive";
    }
    return "gdrive";
}

inline const char *stream_kind_name(StreamKind k) {
    return (k == StreamKind::Horizontal) ? "horizontal" : "vertical";
}

inline const char *container_extension(ContainerFormat fmt) {
    return (fmt == ContainerFormat::Matroska) ? ".mkv" : ".mp4";
}

inline const char *container_mime_type(ContainerFormat fmt) {
    return (fmt == ContainerFormat::Matroska) ? "video/x-matroska" : "video/mp4";
}

inline const char *container_ffmpeg_name(ContainerFormat fmt) {
    return (fmt == ContainerFormat::Matroska) ? "matroska" : "mp4";
}

} // namespace CloudMirror
