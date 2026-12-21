#pragma once

#include "types.hpp"

#include <mutex>
#include <string>

namespace CloudMirror {

/**
 * Loads and persists plugin configuration using OBS's obs_data_t JSON API.
 * On Windows, OAuth tokens (access_token & refresh_token) are encrypted at rest
 * via Windows DPAPI (CryptProtectData) bound to the current OS user profile.
 */
class ConfigManager {
public:
    static ConfigManager &instance();

    bool load();
    bool save() const;

    PluginConfig get_config() const;
    void set_config(const PluginConfig &config);
    void update_credentials(CloudProviderType provider, const OAuthCredentials &creds);
    void clear_credentials(CloudProviderType provider);

    std::string config_file_path() const;

    // Platform secret protection helpers (DPAPI on Windows)
    static std::string protect_secret(const std::string &plaintext);
    static std::string unprotect_secret(const std::string &encoded);

private:
    ConfigManager() = default;

    mutable std::mutex mutex_;
    PluginConfig config_;
};

} // namespace CloudMirror
