#include "oauth-manager.hpp"

#include "http-client.hpp"

#include <chrono>
#include <cstring>
#include <random>
#include <sstream>

#ifdef _WIN32
#include <winsock2.h>
#include <ws2tcpip.h>
#include <windows.h>
#include <shellapi.h>
#include <bcrypt.h>
#endif

namespace CloudMirror {

namespace {

constexpr int kDefaultCallbackPort = 53682;

std::string base64url_encode(const uint8_t *data, size_t len) {
    static const char *tbl =
        "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    std::string out;
    out.reserve(((len + 2) / 3) * 4);
    for (size_t i = 0; i < len; i += 3) {
        uint32_t v = static_cast<uint32_t>(data[i]) << 16;
        if (i + 1 < len) v |= static_cast<uint32_t>(data[i + 1]) << 8;
        if (i + 2 < len) v |= static_cast<uint32_t>(data[i + 2]);
        out.push_back(tbl[(v >> 18) & 0x3F]);
        out.push_back(tbl[(v >> 12) & 0x3F]);
        if (i + 1 < len) out.push_back(tbl[(v >> 6) & 0x3F]);
        if (i + 2 < len) out.push_back(tbl[v & 0x3F]);
    }
    return out;
}

int64_t unix_now() {
    return std::chrono::duration_cast<std::chrono::seconds>(
               std::chrono::system_clock::now().time_since_epoch())
        .count();
}

std::string extract_query_param(const std::string &query, const std::string &key) {
    std::string needle = key + "=";
    size_t pos = query.find(needle);
    if (pos == std::string::npos) return {};
    size_t start = pos + needle.size();
    size_t end = query.find('&', start);
    return (end == std::string::npos) ? query.substr(start) : query.substr(start, end - start);
}

} // namespace

std::string OAuthManager::auth_endpoint(CloudProviderType provider) {
    switch (provider) {
    case CloudProviderType::Dropbox:
        return "https://www.dropbox.com/oauth2/authorize";
    case CloudProviderType::GoogleDrive:
        return "https://accounts.google.com/o/oauth2/v2/auth";
    }
    return {};
}

std::string OAuthManager::token_endpoint(CloudProviderType provider) {
    switch (provider) {
    case CloudProviderType::Dropbox:
        return "https://api.dropboxapi.com/oauth2/token";
    case CloudProviderType::GoogleDrive:
        return "https://oauth2.googleapis.com/token";
    }
    return {};
}

std::string OAuthManager::default_scopes(CloudProviderType provider) {
    switch (provider) {
    case CloudProviderType::Dropbox:
        return "files.content.write files.content.read account_info.read";
    case CloudProviderType::GoogleDrive:
        return "https://www.googleapis.com/auth/drive.file email profile";
    }
    return {};
}

std::string OAuthManager::generate_random_urlsafe(size_t length) {
    static const char *chars =
        "abcdefghijklmnopqrstuvwxyzABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789-._~";
    std::random_device rd;
    std::mt19937 gen(rd());
    std::uniform_int_distribution<size_t> dist(0, 65);
    std::string out;
    out.reserve(length);
    for (size_t i = 0; i < length; ++i) {
        out.push_back(chars[dist(gen)]);
    }
    return out;
}

std::string OAuthManager::sha256_base64url(const std::string &input) {
#ifdef _WIN32
    BCRYPT_ALG_HANDLE hAlg = nullptr;
    BCRYPT_HASH_HANDLE hHash = nullptr;
    uint8_t digest[32]{};
    if (BCryptOpenAlgorithmProvider(&hAlg, BCRYPT_SHA256_ALGORITHM, nullptr, 0) == 0) {
        if (BCryptCreateHash(hAlg, &hHash, nullptr, 0, nullptr, 0, 0) == 0) {
            BCryptHashData(hHash, reinterpret_cast<PUCHAR>(const_cast<char *>(input.data())),
                           static_cast<ULONG>(input.size()), 0);
            BCryptFinishHash(hHash, digest, sizeof(digest), 0);
            BCryptDestroyHash(hHash);
        }
        BCryptCloseAlgorithmProvider(hAlg, 0);
    }
    return base64url_encode(digest, sizeof(digest));
#else
    return input;
#endif
}

void OAuthManager::open_system_browser(const std::string &url) {
#ifdef _WIN32
    ShellExecuteA(nullptr, "open", url.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
#else
    (void)url;
#endif
}

bool OAuthManager::wait_for_loopback_code(int port,
                                          const std::string &expected_state,
                                          std::string &out_code,
                                          std::string &out_error,
                                          int timeout_seconds) {
#ifdef _WIN32
    WSADATA wsa{};
    WSAStartup(MAKEWORD(2, 2), &wsa);

    SOCKET listen_sock = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP);
    if (listen_sock == INVALID_SOCKET) {
        out_error = "No se pudo abrir socket local para OAuth.";
        return false;
    }

    int opt = 1;
    setsockopt(listen_sock, SOL_SOCKET, SO_REUSEADDR, reinterpret_cast<char *>(&opt), sizeof(opt));

    sockaddr_in addr{};
    addr.sin_family = AF_INET;
    addr.sin_port = htons(static_cast<u_short>(port));
    addr.sin_addr.s_addr = htonl(INADDR_LOOPBACK);

    if (bind(listen_sock, reinterpret_cast<sockaddr *>(&addr), sizeof(addr)) == SOCKET_ERROR ||
        listen(listen_sock, 1) == SOCKET_ERROR) {
        closesocket(listen_sock);
        out_error = "El puerto local de OAuth está ocupado (" + std::to_string(port) + ").";
        return false;
    }

    fd_set fds;
    FD_ZERO(&fds);
    FD_SET(listen_sock, &fds);
    timeval tv{};
    tv.tv_sec = timeout_seconds;

    int sel = select(0, &fds, nullptr, nullptr, &tv);
    if (sel <= 0) {
        closesocket(listen_sock);
        out_error = "Tiempo de espera agotado esperando la autorización en el navegador.";
        return false;
    }

    SOCKET client = accept(listen_sock, nullptr, nullptr);
    char buf[4096]{};
    int recvd = (client != INVALID_SOCKET) ? recv(client, buf, sizeof(buf) - 1, 0) : 0;

    std::string response_html =
        "HTTP/1.1 200 OK\r\nContent-Type: text/html; charset=utf-8\r\nConnection: close\r\n\r\n"
        "<html><body style='font-family:sans-serif;text-align:center;padding:40px;'>"
        "<h2>¡Cuenta conectada a OBS Cloud Mirror!</h2>"
        "<p>Ya puedes cerrar esta pestaña y volver a OBS Studio.</p>"
        "</body></html>";

    if (client != INVALID_SOCKET) {
        send(client, response_html.c_str(), static_cast<int>(response_html.size()), 0);
        closesocket(client);
    }
    closesocket(listen_sock);

    if (recvd <= 0) {
        out_error = "Respuesta vacía del navegador.";
        return false;
    }

    std::string req(buf, recvd);
    size_t q_start = req.find('?');
    size_t q_end = req.find(' ', q_start);
    if (q_start == std::string::npos) {
        out_error = "No se recibieron parámetros de autorización.";
        return false;
    }

    std::string query = req.substr(q_start + 1,
                                   (q_end == std::string::npos) ? std::string::npos : q_end - q_start - 1);
    std::string state = extract_query_param(query, "state");
    if (state != expected_state) {
        out_error = "Error de seguridad OAuth: parámetro 'state' inválido.";
        return false;
    }

    out_code = extract_query_param(query, "code");
    if (out_code.empty()) {
        out_error = "Autorización cancelada o denegada por el usuario.";
        return false;
    }
    return true;
#else
    (void)port;
    (void)expected_state;
    (void)out_code;
    (void)timeout_seconds;
    out_error = "OAuth loopback server implemented for Windows Winsock2.";
    return false;
#endif
}

bool OAuthManager::run_interactive_login(CloudProviderType provider,
                                         OAuthCredentials &creds,
                                         std::string &out_error) {
    if (creds.client_id.empty()) {
        out_error = "Debes configurar el Client ID de tu app OAuth antes de conectar.";
        return false;
    }

    std::string redirect_uri = "http://127.0.0.1:" + std::to_string(kDefaultCallbackPort) + "/callback";
    std::string verifier = generate_random_urlsafe(64);
    std::string challenge = sha256_base64url(verifier);
    std::string state = generate_random_urlsafe(24);

    std::ostringstream url;
    url << auth_endpoint(provider)
        << "?client_id=" << HttpClient::url_encode(creds.client_id)
        << "&response_type=code"
        << "&redirect_uri=" << HttpClient::url_encode(redirect_uri)
        << "&scope=" << HttpClient::url_encode(default_scopes(provider))
        << "&code_challenge=" << HttpClient::url_encode(challenge)
        << "&code_challenge_method=S256"
        << "&state=" << HttpClient::url_encode(state);

    if (provider == CloudProviderType::Dropbox) {
        url << "&token_access_type=offline";
    } else if (provider == CloudProviderType::GoogleDrive) {
        url << "&access_type=offline&prompt=consent";
    }

    open_system_browser(url.str());

    std::string code;
    if (!wait_for_loopback_code(kDefaultCallbackPort, state, code, out_error)) {
        return false;
    }

    HttpRequest req;
    req.method = "POST";

#ifdef CLOUD_MIRROR_OAUTH_PROXY_URL
    if (provider == CloudProviderType::GoogleDrive && std::strlen(CLOUD_MIRROR_OAUTH_PROXY_URL) > 0) {
        req.url = std::string(CLOUD_MIRROR_OAUTH_PROXY_URL);
        req.headers["Content-Type"] = "application/json";
        std::string json_body =
            R"({"grant_type":"authorization_code","code":")" + HttpClient::json_escape(code) +
            R"(","code_verifier":")" + HttpClient::json_escape(verifier) +
            R"(","redirect_uri":")" + HttpClient::json_escape(redirect_uri) + R"("})";
        req.body.assign(json_body.begin(), json_body.end());
    } else
#endif
    {
        // Exchange authorization code for access_token + refresh_token directly
        std::ostringstream form;
        form << "grant_type=authorization_code"
             << "&code=" << HttpClient::url_encode(code)
             << "&redirect_uri=" << HttpClient::url_encode(redirect_uri)
             << "&client_id=" << HttpClient::url_encode(creds.client_id)
             << "&code_verifier=" << HttpClient::url_encode(verifier);
        if (!creds.client_secret.empty()) {
            form << "&client_secret=" << HttpClient::url_encode(creds.client_secret);
        }
        req.url = token_endpoint(provider);
        req.headers["Content-Type"] = "application/x-www-form-urlencoded";
        std::string body_str = form.str();
        req.body.assign(body_str.begin(), body_str.end());
    }

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Error intercambiando token OAuth (HTTP " +
                    std::to_string(resp.status_code) + "): " + resp.body;
        return false;
    }

    creds.access_token = HttpClient::json_extract_string(resp.body, "access_token");
    std::string rt = HttpClient::json_extract_string(resp.body, "refresh_token");
    if (!rt.empty()) creds.refresh_token = rt;
    int64_t expires_in = HttpClient::json_extract_int(resp.body, "expires_in");
    creds.expires_at_unix = unix_now() + (expires_in > 0 ? expires_in : 3600);

    if (creds.access_token.empty()) {
        out_error = "La respuesta OAuth no incluyó un access_token válido.";
        return false;
    }

    return true;
}

bool OAuthManager::refresh_access_token(CloudProviderType provider,
                                        OAuthCredentials &creds,
                                        std::string &out_error) {
    if (creds.refresh_token.empty()) {
        out_error = "No hay refresh_token disponible; vuelve a conectar la cuenta.";
        return false;
    }

    HttpRequest req;
    req.method = "POST";

#ifdef CLOUD_MIRROR_OAUTH_PROXY_URL
    if (provider == CloudProviderType::GoogleDrive && std::strlen(CLOUD_MIRROR_OAUTH_PROXY_URL) > 0) {
        req.url = std::string(CLOUD_MIRROR_OAUTH_PROXY_URL);
        req.headers["Content-Type"] = "application/json";
        std::string json_body =
            R"({"grant_type":"refresh_token","refresh_token":")" +
            HttpClient::json_escape(creds.refresh_token) + R"("})";
        req.body.assign(json_body.begin(), json_body.end());
    } else
#endif
    {
        std::ostringstream form;
        form << "grant_type=refresh_token"
             << "&refresh_token=" << HttpClient::url_encode(creds.refresh_token)
             << "&client_id=" << HttpClient::url_encode(creds.client_id);
        if (!creds.client_secret.empty()) {
            form << "&client_secret=" << HttpClient::url_encode(creds.client_secret);
        }
        req.url = token_endpoint(provider);
        req.headers["Content-Type"] = "application/x-www-form-urlencoded";
        std::string body_str = form.str();
        req.body.assign(body_str.begin(), body_str.end());
    }

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Error renovando token OAuth (HTTP " +
                    std::to_string(resp.status_code) + "): " + resp.error;
        return false;
    }

    std::string new_access = HttpClient::json_extract_string(resp.body, "access_token");
    if (new_access.empty()) {
        out_error = "Respuesta de renovación sin access_token.";
        return false;
    }
    creds.access_token = new_access;
    std::string new_rt = HttpClient::json_extract_string(resp.body, "refresh_token");
    if (!new_rt.empty()) creds.refresh_token = new_rt;
    int64_t expires_in = HttpClient::json_extract_int(resp.body, "expires_in");
    creds.expires_at_unix = unix_now() + (expires_in > 0 ? expires_in : 3600);
    return true;
}

bool OAuthManager::ensure_valid_token(CloudProviderType provider,
                                      OAuthCredentials &creds,
                                      std::string &out_error) {
    if (creds.access_token.empty() || unix_now() + 120 >= creds.expires_at_unix) {
        if (!creds.refresh_token.empty()) {
            return refresh_access_token(provider, creds, out_error);
        }
        if (creds.access_token.empty()) {
            out_error = "Cuenta no autenticada.";
            return false;
        }
    }
    return true;
}

} // namespace CloudMirror
