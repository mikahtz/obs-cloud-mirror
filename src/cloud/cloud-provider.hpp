#pragma once

#include "../core/chunk-buffer.hpp"
#include "../core/types.hpp"

#include <string>

namespace CloudMirror {

struct UploadSession {
    std::string session_id;   // Dropbox session_id or internal ID
    std::string upload_url;   // Google Drive / OneDrive resumable upload URL
    std::string remote_path;  // Target path inside cloud drive
    std::string folder_id;    // Optional target folder ID (Google Drive)
    std::string mime_type;
    uint64_t bytes_committed = 0;
};

/**
 * Common interface for resumable chunked cloud uploads across
 * Dropbox, Google Drive, and Microsoft OneDrive.
 */
class ICloudProvider {
public:
    virtual ~ICloudProvider() = default;

    virtual CloudProviderType type() const = 0;

    virtual bool begin_upload_session(OAuthCredentials &creds,
                                      const std::string &remote_path,
                                      const std::string &mime_type,
                                      UploadSession &out_session,
                                      std::string &out_error) = 0;

    virtual bool upload_chunk(OAuthCredentials &creds,
                              UploadSession &session,
                              const UploadChunk &chunk,
                              std::string &out_error) = 0;

    virtual bool finalize_session(OAuthCredentials &creds,
                                  UploadSession &session,
                                  std::string &out_error) = 0;

    virtual void cancel_session(OAuthCredentials &creds,
                                const UploadSession &session) = 0;

    virtual bool ensure_folder(OAuthCredentials &creds,
                               const std::string &parent_folder_id,
                               const std::string &parent_remote_path,
                               const std::string &folder_name,
                               std::string &out_folder_id,
                               std::string &out_remote_path,
                               std::string &out_error) {
        (void)creds;
        (void)folder_name;
        (void)out_error;
        out_folder_id = parent_folder_id;
        out_remote_path = parent_remote_path;
        return true;
    }
};

} // namespace CloudMirror
