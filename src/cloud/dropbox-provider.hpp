#pragma once

#include "cloud-provider.hpp"

namespace CloudMirror {

/**
 * Dropbox Content API v2 Upload Sessions:
 *  - POST https://content.dropboxapi.com/2/files/upload_session/start
 *  - POST https://content.dropboxapi.com/2/files/upload_session/append_v2
 *  - POST https://content.dropboxapi.com/2/files/upload_session/finish
 */
class DropboxProvider : public ICloudProvider {
public:
    CloudProviderType type() const override { return CloudProviderType::Dropbox; }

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
};

} // namespace CloudMirror
