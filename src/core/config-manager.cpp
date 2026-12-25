#include "config-manager.hpp"

#include <obs-module.h>
#include <util/platform.h>

#ifdef _WIN32
#include <windows.h>
#include <wincrypt.h>
#endif

#include <vector>

namespace CloudMirror {

namespace {

static const char *kBase64Chars =
    "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";

std::string base64_encode(const uint8_t *data, size_t len) {
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(kBase64Chars[(v >> 18) & 0x3F]);
        out.push_back(kBase64Chars[(v >> 12) & 0x3F]);
        out.push_back((i + 1 < len) ? kBase64Chars[(v >> 6) & 0x3F] : '=');
        out.push_back((i + 2 < len) ? kBase64Chars[v & 0x3F] : '=');
    }
    return out;
}

std::vector<uint8_t> base64_decode(const std::string &in) {
    std::vector<int> T(256, -1);
    for (int i = 0; i < 64; i++) T[static_cast<unsigned char>(kBase64Chars[i])] = i;
    std::vector<uint8_t> out;
    int val = 0, valb = -8;
    for (unsigned char c : in) {
        if (T[c] == -1) break;
        val = (val << 6) + T[c];
        valb += 6;
        if (valb >= 0) {
            out.push_back(static_cast<uint8_t>((val >> valb) & 0xFF));
            valb -= 8;
        }
    }
    return out;
}

void save_creds(obs_data_t *root, const char *key, const OAuthCredentials &creds) {
    obs_data_t *obj = obs_data_create();
    obs_data_set_string(obj, "client_id", creds.client_id.c_str());
    obs_data_set_string(obj, "client_secret_enc",
                        ConfigManager::protect_secret(creds.client_secret).c_str());
    obs_data_set_string(obj, "access_token_enc",
                        ConfigManager::protect_secret(creds.access_token).c_str());
    obs_data_set_string(obj, "refresh_token_enc",
                        ConfigManager::protect_secret(creds.refresh_token).c_str());
    obs_data_set_int(obj, "expires_at_unix", creds.expires_at_unix);
    obs_data_set_string(obj, "account_email", creds.account_email.c_str());
    obs_data_set_string(obj, "account_name", creds.account_name.c_str());
    obs_data_set_obj(root, key, obj);
    obs_data_release(obj);
}

void load_creds(obs_data_t *root, const char *key, OAuthCredentials &creds) {
    obs_data_t *obj = obs_data_get_obj(root, key);
    if (!obj) return;
    creds.client_id = obs_data_get_string(obj, "client_id");
    creds.client_secret =
        ConfigManager::unprotect_secret(obs_data_get_string(obj, "client_secret_enc"));
    creds.access_token =
        ConfigManager::unprotect_secret(obs_data_get_string(obj, "access_token_enc"));
    creds.refresh_token =
        ConfigManager::unprotect_secret(obs_data_get_string(obj, "refresh_token_enc"));
    creds.expires_at_unix = obs_data_get_int(obj, "expires_at_unix");
    creds.account_email = obs_data_get_string(obj, "account_email");
    creds.account_name = obs_data_get_string(obj, "account_name");
    obs_data_release(obj);
}

} // namespace

ConfigManager &ConfigManager::instance() {
    static ConfigManager mgr;
    return mgr;
}

std::string ConfigManager::config_file_path() const {
    char *dir = obs_module_config_path("config.json");
    if (!dir) return {};
    std::string path(dir);
    bfree(dir);
    return path;
}

std::string ConfigManager::protect_secret(const std::string &plaintext) {
    if (plaintext.empty()) return {};
#ifdef _WIN32
    DATA_BLOB in_blob{};
    in_blob.pbData = reinterpret_cast<BYTE *>(const_cast<char *>(plaintext.data()));
    in_blob.cbData = static_cast<DWORD>(plaintext.size());
    DATA_BLOB out_blob{};
    if (CryptProtectData(&in_blob, L"OBSCloudMirror", nullptr, nullptr, nullptr,
                         CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
        std::string encoded = "dpapi:" + base64_encode(out_blob.pbData, out_blob.cbData);
        LocalFree(out_blob.pbData);
        return encoded;
    }
#endif
    return "b64:" + base64_encode(
        reinterpret_cast<const uint8_t *>(plaintext.data()), plaintext.size());
}

std::string ConfigManager::unprotect_secret(const std::string &encoded) {
    if (encoded.empty()) return {};
#ifdef _WIN32
    if (encoded.rfind("dpapi:", 0) == 0) {
        auto bytes = base64_decode(encoded.substr(6));
        if (bytes.empty()) return {};
        DATA_BLOB in_blob{};
        in_blob.pbData = bytes.data();
        in_blob.cbData = static_cast<DWORD>(bytes.size());
        DATA_BLOB out_blob{};
        if (CryptUnprotectData(&in_blob, nullptr, nullptr, nullptr, nullptr,
                               CRYPTPROTECT_UI_FORBIDDEN, &out_blob)) {
            std::string plain(reinterpret_cast<char *>(out_blob.pbData), out_blob.cbData);
            LocalFree(out_blob.pbData);
            return plain;
        }
        return {};
    }
#endif
    if (encoded.rfind("b64:", 0) == 0) {
        auto bytes = base64_decode(encoded.substr(4));
        return std::string(bytes.begin(), bytes.end());
    }
    return encoded;
}

bool ConfigManager::load() {
    std::string path = config_file_path();
    if (path.empty()) return false;

    obs_data_t *root = obs_data_create_from_json_file_safe(path.c_str(), "bak");
    if (!root) {
        return false;
    }

    std::lock_guard<std::mutex> lock(mutex_);
    config_.capture_target =
        static_cast<CaptureTarget>(obs_data_get_int(root, "capture_target"));
    int provider_raw = static_cast<int>(obs_data_get_int(root, "active_provider"));
    if (provider_raw != static_cast<int>(CloudProviderType::Dropbox) &&
        provider_raw != static_cast<int>(CloudProviderType::GoogleDrive)) {
        provider_raw = static_cast<int>(CloudProviderType::GoogleDrive);
    }
    config_.active_provider = static_cast<CloudProviderType>(provider_raw);
    config_.container_format =
        static_cast<ContainerFormat>(obs_data_get_int(root, "container_format"));
    if (obs_data_has_user_value(root, "audio_track_mask")) {
        uint8_t mask = static_cast<uint8_t>(obs_data_get_int(root, "audio_track_mask") & 0x3F);
        config_.audio_track_mask = (mask != 0) ? mask : 0x01;
        config_.horizontal_audio_track_mask = config_.audio_track_mask;
        config_.vertical_audio_track_mask = config_.audio_track_mask;
    } else if (obs_data_has_user_value(root, "audio_track_index")) {
        int idx = static_cast<int>(obs_data_get_int(root, "audio_track_index"));
        if (idx >= 0 && idx < 6) {
            config_.audio_track_mask = static_cast<uint8_t>(1u << idx);
            config_.horizontal_audio_track_mask = config_.audio_track_mask;
            config_.vertical_audio_track_mask = config_.audio_track_mask;
        }
    }

    if (obs_data_has_user_value(root, "horizontal_audio_track_mask")) {
        uint8_t mask = static_cast<uint8_t>(obs_data_get_int(root, "horizontal_audio_track_mask") & 0x3F);
        config_.horizontal_audio_track_mask = (mask != 0) ? mask : 0x01;
    }
    if (obs_data_has_user_value(root, "horizontal_match_output_audio")) {
        config_.horizontal_match_output_audio =
            obs_data_get_bool(root, "horizontal_match_output_audio");
    }
    if (obs_data_has_user_value(root, "horizontal_create_independent_audio")) {
        config_.horizontal_create_independent_audio =
            obs_data_get_bool(root, "horizontal_create_independent_audio");
    }

    if (obs_data_has_user_value(root, "vertical_audio_track_mask")) {
        uint8_t mask = static_cast<uint8_t>(obs_data_get_int(root, "vertical_audio_track_mask") & 0x3F);
        config_.vertical_audio_track_mask = (mask != 0) ? mask : 0x01;
    }
    if (obs_data_has_user_value(root, "vertical_match_output_audio")) {
        config_.vertical_match_output_audio =
            obs_data_get_bool(root, "vertical_match_output_audio");
    }
    if (obs_data_has_user_value(root, "vertical_create_independent_audio")) {
        config_.vertical_create_independent_audio =
            obs_data_get_bool(root, "vertical_create_independent_audio");
    }

    const char *folder = obs_data_get_string(root, "remote_folder");
    if (folder && *folder) config_.remote_folder = folder;

    const char *gdrive_fid = obs_data_get_string(root, "gdrive_folder_id");
    if (gdrive_fid) config_.gdrive_folder_id = gdrive_fid;

    const char *tmpl = obs_data_get_string(root, "filename_template");
    if (tmpl && *tmpl) config_.filename_template = tmpl;

    if (obs_data_has_user_value(root, "auto_start_with_stream")) {
        config_.auto_start_with_stream = obs_data_get_bool(root, "auto_start_with_stream");
    }

    int64_t chunk_sz = obs_data_get_int(root, "chunk_size_bytes");
    if (chunk_sz >= 256 * 1024) {
        config_.chunk_size_bytes = static_cast<size_t>(chunk_sz);
    }

    int64_t max_buf = obs_data_get_int(root, "max_buffer_bytes");
    if (max_buf >= 8 * 1024 * 1024) {
        config_.max_buffer_bytes = static_cast<size_t>(max_buf);
    }

    load_creds(root, "dropbox", config_.dropbox);
    load_creds(root, "gdrive", config_.gdrive);

    obs_data_release(root);
    return true;
}

bool ConfigManager::save() const {
    std::string path = config_file_path();
    if (path.empty()) return false;

    // Ensure parent directory exists
    size_t slash = path.find_last_of("/\\");
    if (slash != std::string::npos) {
        os_mkdirs(path.substr(0, slash).c_str());
    }

    obs_data_t *root = obs_data_create();
    {
        std::lock_guard<std::mutex> lock(mutex_);
        obs_data_set_int(root, "capture_target", static_cast<int>(config_.capture_target));
        obs_data_set_int(root, "active_provider", static_cast<int>(config_.active_provider));
        obs_data_set_int(root, "container_format", static_cast<int>(config_.container_format));
        obs_data_set_int(root, "audio_track_mask", config_.horizontal_audio_track_mask);
        obs_data_set_int(root, "horizontal_audio_track_mask", config_.horizontal_audio_track_mask);
        obs_data_set_bool(root, "horizontal_match_output_audio",
                          config_.horizontal_match_output_audio);
        obs_data_set_bool(root, "horizontal_create_independent_audio",
                          config_.horizontal_create_independent_audio);
        obs_data_set_int(root, "vertical_audio_track_mask", config_.vertical_audio_track_mask);
        obs_data_set_bool(root, "vertical_match_output_audio",
                          config_.vertical_match_output_audio);
        obs_data_set_bool(root, "vertical_create_independent_audio",
                          config_.vertical_create_independent_audio);
        obs_data_set_string(root, "remote_folder", config_.remote_folder.c_str());
        obs_data_set_string(root, "gdrive_folder_id", config_.gdrive_folder_id.c_str());
        obs_data_set_string(root, "filename_template", config_.filename_template.c_str());
        obs_data_set_bool(root, "auto_start_with_stream", config_.auto_start_with_stream);
        obs_data_set_int(root, "chunk_size_bytes", static_cast<int64_t>(config_.chunk_size_bytes));
        obs_data_set_int(root, "max_buffer_bytes", static_cast<int64_t>(config_.max_buffer_bytes));

        save_creds(root, "dropbox", config_.dropbox);
        save_creds(root, "gdrive", config_.gdrive);
    }

    bool ok = obs_data_save_json_safe(root, path.c_str(), "tmp", "bak");
    obs_data_release(root);
    return ok;
}

PluginConfig ConfigManager::get_config() const {
    std::lock_guard<std::mutex> lock(mutex_);
    return config_;
}

void ConfigManager::set_config(const PluginConfig &config) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        config_ = config;
    }
    save();
}

void ConfigManager::update_credentials(CloudProviderType provider,
                                       const OAuthCredentials &creds) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        config_.credentials_for(provider) = creds;
    }
    save();
}

void ConfigManager::clear_credentials(CloudProviderType provider) {
    {
        std::lock_guard<std::mutex> lock(mutex_);
        auto &c = config_.credentials_for(provider);
        c.access_token.clear();
        c.refresh_token.clear();
        c.expires_at_unix = 0;
        c.account_email.clear();
        c.account_name.clear();
    }
    save();
}

} // namespace CloudMirror
