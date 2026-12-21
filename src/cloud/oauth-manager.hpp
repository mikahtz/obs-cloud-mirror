#pragma once

#include "../core/types.hpp"

#include <string>

namespace CloudMirror {

/**
 * Handles OAuth 2.0 Authorization Code flow with PKCE (RFC 7636) using a
 * temporary loopback HTTP listener on http://127.0.0.1:<port>/callback,
 * plus automatic access_token refresh for Dropbox, Google Drive, and OneDrive.
 */
class OAuthManager {
public:
    static bool run_interactive_login(CloudProviderType provider,
                                      OAuthCredentials &creds,
                                      std::string &out_error);

    static bool ensure_valid_token(CloudProviderType provider,
                                   OAuthCredentials &creds,
                                   std::string &out_error);

    static bool refresh_access_token(CloudProviderType provider,
                                     OAuthCredentials &creds,
                                     std::string &out_error);

private:
    static std::string auth_endpoint(CloudProviderType provider);
    static std::string token_endpoint(CloudProviderType provider);
    static std::string default_scopes(CloudProviderType provider);

    static std::string generate_random_urlsafe(size_t length);
    static std::string sha256_base64url(const std::string &input);
    static bool wait_for_loopback_code(int port,
                                       const std::string &expected_state,
                                       std::string &out_code,
                                       std::string &out_error,
                                       int timeout_seconds = 180);
    static void open_system_browser(const std::string &url);
};

} // namespace CloudMirror
