#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace CloudMirror {

struct HttpRequest {
    std::string method = "GET"; // GET, POST, PUT, DELETE
    std::string url;
    std::map<std::string, std::string> headers;
    std::vector<uint8_t> body;
    int timeout_ms = 60000;
};

struct HttpResponse {
    int status_code = 0;
    std::string body;
    std::map<std::string, std::string> headers; // lower-cased keys
    std::string error;

    bool ok() const { return status_code >= 200 && status_code < 300; }
    std::string header(const std::string &lower_key) const {
        auto it = headers.find(lower_key);
        return (it != headers.end()) ? it->second : std::string();
    }
};

/**
 * Lightweight HTTPS client implemented natively via WinHTTP on Windows
 * (zero extra DLL dependencies in the OBS plugin bundle) and libcurl on POSIX.
 */
class HttpClient {
public:
    static HttpResponse send(const HttpRequest &req);
    static std::string url_encode(const std::string &value);
    static std::string json_escape(const std::string &value);
    static std::string json_extract_string(const std::string &json, const std::string &key);
    static int64_t json_extract_int(const std::string &json, const std::string &key);
};

} // namespace CloudMirror
