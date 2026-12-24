#pragma once

#include "cloud-provider.hpp"

namespace CloudMirror {

/**
 * Google Drive API v3 Resumable Upload:
 *  - POST https://www.googleapis.com/upload/drive/v3/files?uploadType=resumable
 *  - PUT  <Location URL> with Content-Range: bytes <start>-<end>/<total|*>
 */
class GoogleDriveProvider : public ICloudProvider {
public:
    CloudProviderType type() const override { return CloudProviderType::GoogleDrive; }

    bool begin_upload_session(OAuthCredentials &creds,
                              const std::string &remote_path,
                              const std::string &mime_type,
                              UploadSession &out_session,
                              std::string &out_error) override;

    bool upload_chunk(OAuthCredentials &creds,
                      UploadSession &session,
                      const UploadChunk &chunk,
                      std::string &out_error) override;

    bool finalize_session(OAuthCredentials &creds,
                          UploadSession &session,
                          std::string &out_error) override;

    void cancel_session(OAuthCredentials &creds,
                        const UploadSession &session) override;

    bool ensure_folder(OAuthCredentials &creds,
                       const std::string &parent_folder_id,
                       const std::string &parent_remote_path,
                       const std::string &folder_name,
                       std::string &out_folder_id,
                       std::string &out_remote_path,
                       std::string &out_error) override;
};

} // namespace CloudMirror
