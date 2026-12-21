#include "http-client.hpp"

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <sstream>

#ifdef _WIN32
#include <windows.h>
#include <winhttp.h>
#endif

namespace CloudMirror {

namespace {

std::string to_lower(std::string s) {
    std::transform(s.begin(), s.end(), s.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return s;
}

#ifdef _WIN32
std::wstring utf8_to_wide(const std::string &str) {
    if (str.empty()) return {};
    int size = MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), nullptr, 0);
    std::wstring out(size, L'\0');
    MultiByteToWideChar(CP_UTF8, 0, str.data(), static_cast<int>(str.size()), out.data(), size);
    return out;
}

std::string wide_to_utf8(const std::wstring &wstr) {
    if (wstr.empty()) return {};
    int size = WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()),
                                   nullptr, 0, nullptr, nullptr);
    std::string out(size, '\0');
    WideCharToMultiByte(CP_UTF8, 0, wstr.data(), static_cast<int>(wstr.size()),
                        out.data(), size, nullptr, nullptr);
    return out;
}
#endif

} // namespace

std::string HttpClient::url_encode(const std::string &value) {
    std::ostringstream escaped;
    for (unsigned char c : value) {
        if (std::isalnum(c) || c == '-' || c == '_' || c == '.' || c == '~') {
            escaped << c;
        } else {
            char buf[4];
            std::snprintf(buf, sizeof(buf), "%%%02X", c);
            escaped << buf;
        }
    }
    return escaped.str();
}

std::string HttpClient::json_escape(const std::string &value) {
    std::string out;
    out.reserve(value.size() + 8);
    for (char c : value) {
        switch (c) {
        case '\"': out += "\\\""; break;
        case '\\': out += "\\\\"; break;
        case '\n': out += "\\n"; break;
        case '\r': out += "\\r"; break;
        case '\t': out += "\\t"; break;
        default: out.push_back(c); break;
        }
    }
    return out;
}

std::string HttpClient::json_extract_string(const std::string &json, const std::string &key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return {};
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return {};
    pos = json.find('\"', pos + 1);
    if (pos == std::string::npos) return {};
    std::string result;
    for (size_t i = pos + 1; i < json.size(); ++i) {
        if (json[i] == '\\' && i + 1 < json.size()) {
            char next = json[++i];
            if (next == 'n') result.push_back('\n');
            else if (next == 'r') result.push_back('\r');
            else if (next == 't') result.push_back('\t');
            else result.push_back(next);
        } else if (json[i] == '\"') {
            break;
        } else {
            result.push_back(json[i]);
        }
    }
    return result;
}

int64_t HttpClient::json_extract_int(const std::string &json, const std::string &key) {
    std::string needle = "\"" + key + "\"";
    size_t pos = json.find(needle);
    if (pos == std::string::npos) return 0;
    pos = json.find(':', pos + needle.size());
    if (pos == std::string::npos) return 0;
    ++pos;
    while (pos < json.size() && (json[pos] == ' ' || json[pos] == '\t')) ++pos;
    return std::strtoll(json.c_str() + pos, nullptr, 10);
}

HttpResponse HttpClient::send(const HttpRequest &req) {
    HttpResponse resp;

#ifdef _WIN32
    std::wstring wurl = utf8_to_wide(req.url);
    URL_COMPONENTS uc{};
    uc.dwStructSize = sizeof(uc);
    wchar_t host[512]{};
    wchar_t path[4096]{};
    uc.lpszHostName = host;
    uc.dwHostNameLength = 512;
    uc.lpszUrlPath = path;
    uc.dwUrlPathLength = 4096;

    if (!WinHttpCrackUrl(wurl.c_str(), static_cast<DWORD>(wurl.size()), 0, &uc)) {
        resp.error = "Invalid URL";
        return resp;
    }

    HINTERNET session = WinHttpOpen(L"OBS-Cloud-Mirror/1.0",
                                    WINHTTP_ACCESS_TYPE_DEFAULT_PROXY,
                                    WINHTTP_NO_PROXY_NAME,
                                    WINHTTP_NO_PROXY_BYPASS, 0);
    if (!session) {
        resp.error = "WinHttpOpen failed";
        return resp;
    }

    WinHttpSetTimeouts(session, req.timeout_ms, req.timeout_ms,
                       req.timeout_ms, req.timeout_ms);

    HINTERNET connect = WinHttpConnect(session, host, uc.nPort, 0);
    if (!connect) {
        WinHttpCloseHandle(session);
        resp.error = "WinHttpConnect failed";
        return resp;
    }

    DWORD flags = (uc.nScheme == INTERNET_SCHEME_HTTPS) ? WINHTTP_FLAG_SECURE : 0;
    std::wstring wmethod = utf8_to_wide(req.method);
    HINTERNET hreq = WinHttpOpenRequest(connect, wmethod.c_str(), path,
                                        nullptr, WINHTTP_NO_REFERER,
                                        WINHTTP_DEFAULT_ACCEPT_TYPES, flags);
    if (!hreq) {
        WinHttpCloseHandle(connect);
        WinHttpCloseHandle(session);
        resp.error = "WinHttpOpenRequest failed";
        return resp;
    }

    // CRITICAL for Google Drive resumable uploads: do NOT let WinHTTP chase 308 Resume Incomplete
    DWORD redirect_policy = WINHTTP_OPTION_REDIRECT_POLICY_NEVER;
    WinHttpSetOption(hreq, WINHTTP_OPTION_REDIRECT_POLICY, &redirect_policy, sizeof(redirect_policy));

    std::wstring all_headers;
    for (const auto &kv : req.headers) {
        all_headers += utf8_to_wide(kv.first + ": " + kv.second + "\r\n");
    }

    DWORD body_len = static_cast<DWORD>(req.body.size());

    // Send headers first, then stream body in 64 KiB slices via WinHttpWriteData
    // (official WinHTTP pattern for large multi-MB PUT uploads).
    BOOL sent = WinHttpSendRequest(
        hreq,
        all_headers.empty() ? WINHTTP_NO_ADDITIONAL_HEADERS : all_headers.c_str(),
        all_headers.empty() ? 0 : static_cast<DWORD>(all_headers.size()),
        WINHTTP_NO_REQUEST_DATA, 0, body_len, 0);

    if (sent && body_len > 0) {
        DWORD written_total = 0;
        constexpr DWORD kSliceSize = 64 * 1024;
        while (written_total < body_len) {
            DWORD to_write = std::min(kSliceSize, body_len - written_total);
            DWORD written = 0;
            if (!WinHttpWriteData(hreq, req.body.data() + written_total, to_write, &written)) {
                sent = FALSE;
                resp.error = "WinHttpWriteData failed (err=" + std::to_string(GetLastError()) + ")";
                break;
            }
            written_total += written;
        }
    }

    if (sent && WinHttpReceiveResponse(hreq, nullptr)) {
        DWORD status = 0;
        DWORD status_size = sizeof(status);
        WinHttpQueryHeaders(hreq,
                            WINHTTP_QUERY_STATUS_CODE | WINHTTP_QUERY_FLAG_NUMBER,
                            WINHTTP_HEADER_NAME_BY_INDEX, &status, &status_size,
                            WINHTTP_NO_HEADER_INDEX);
        resp.status_code = static_cast<int>(status);

        // Read response headers
        DWORD hdr_size = 0;
        WinHttpQueryHeaders(hreq, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                            WINHTTP_HEADER_NAME_BY_INDEX, nullptr, &hdr_size,
                            WINHTTP_NO_HEADER_INDEX);
        if (hdr_size > 0) {
            std::wstring raw_hdrs(hdr_size / sizeof(wchar_t), L'\0');
            if (WinHttpQueryHeaders(hreq, WINHTTP_QUERY_RAW_HEADERS_CRLF,
                                    WINHTTP_HEADER_NAME_BY_INDEX, raw_hdrs.data(),
                                    &hdr_size, WINHTTP_NO_HEADER_INDEX)) {
                std::istringstream iss(wide_to_utf8(raw_hdrs));
                std::string line;
                while (std::getline(iss, line)) {
                    size_t colon = line.find(':');
                    if (colon != std::string::npos) {
                        std::string k = to_lower(line.substr(0, colon));
                        std::string v = line.substr(colon + 1);
                        while (!v.empty() && (v.front() == ' ' || v.front() == '\t'))
                            v.erase(v.begin());
                        while (!v.empty() && (v.back() == '\r' || v.back() == '\n'))
                            v.pop_back();
                        resp.headers[k] = v;
                    }
                }
            }
        }

        // Read response body
        DWORD avail = 0;
        while (WinHttpQueryDataAvailable(hreq, &avail) && avail > 0) {
            std::string chunk(avail, '\0');
            DWORD read = 0;
            if (WinHttpReadData(hreq, chunk.data(), avail, &read) && read > 0) {
                resp.body.append(chunk.data(), read);
            } else {
                break;
            }
        }
    } else if (resp.error.empty()) {
        resp.error = "WinHTTP request failed (err=" + std::to_string(GetLastError()) + ")";
    }

    WinHttpCloseHandle(hreq);
    WinHttpCloseHandle(connect);
    WinHttpCloseHandle(session);
#else
    (void)req;
    resp.error = "POSIX libcurl backend: link CURL::libcurl when compiling on Linux/macOS.";
#endif

    return resp;
}

} // namespace CloudMirror
