#include "dropbox-provider.hpp"

#include "http-client.hpp"
#include "oauth-manager.hpp"

namespace CloudMirror {

bool DropboxProvider::begin_upload_session(OAuthCredentials &creds,
                                           const std::string &remote_path,
                                           const std::string &mime_type,
                                           UploadSession &out_session,
                                           std::string &out_error) {
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    HttpRequest req;
    req.method = "POST";
    req.url = "https://content.dropboxapi.com/2/files/upload_session/start";
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = "application/octet-stream";
    req.headers["Dropbox-API-Arg"] = R"({"close":false})";

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Dropbox upload_session/start failed (HTTP " +
                    std::to_string(resp.status_code) + "): " + resp.body;
        return false;
    }

    out_session.session_id = HttpClient::json_extract_string(resp.body, "session_id");
    if (out_session.session_id.empty()) {
        out_error = "Dropbox did not return a session_id.";
        return false;
    }

    // Dropbox paths must start with '/'
    out_session.remote_path = (!remote_path.empty() && remote_path.front() == '/')
                                  ? remote_path
                                  : "/" + remote_path;
    out_session.mime_type = mime_type;
    out_session.bytes_committed = 0;
    return true;
}

bool DropboxProvider::upload_chunk(OAuthCredentials &creds,
                                   UploadSession &session,
                                   const UploadChunk &chunk,
                                   std::string &out_error) {
    if (chunk.data.empty() && chunk.is_final) {
        return true;
    }
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    std::string api_arg = R"({"cursor":{"session_id":")" +
                          HttpClient::json_escape(session.session_id) +
                          R"(","offset":)" + std::to_string(chunk.offset) +
                          R"(},"close":false})";

    HttpRequest req;
    req.method = "POST";
    req.url = "https://content.dropboxapi.com/2/files/upload_session/append_v2";
    req.timeout_ms = 120000;
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = "application/octet-stream";
    req.headers["Dropbox-API-Arg"] = api_arg;
    req.body = chunk.data;

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Dropbox append_v2 failed (HTTP " +
                    std::to_string(resp.status_code) + "): " +
                    (!resp.body.empty() ? resp.body : resp.error);
        return false;
    }

    session.bytes_committed = chunk.offset + chunk.data.size();
    return true;
}

bool DropboxProvider::finalize_session(OAuthCredentials &creds,
                                       UploadSession &session,
                                       std::string &out_error) {
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    std::string api_arg = R"({"cursor":{"session_id":")" +
                          HttpClient::json_escape(session.session_id) +
                          R"(","offset":)" + std::to_string(session.bytes_committed) +
                          R"(},"commit":{"path":")" +
                          HttpClient::json_escape(session.remote_path) +
                          R"(","mode":"add","autorename":true,"mute":false}})";

    HttpRequest req;
    req.method = "POST";
    req.url = "https://content.dropboxapi.com/2/files/upload_session/finish";
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = "application/octet-stream";
    req.headers["Dropbox-API-Arg"] = api_arg;

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Dropbox upload_session/finish failed (HTTP " +
                    std::to_string(resp.status_code) + "): " + resp.body;
        return false;
    }
    return true;
}

void DropboxProvider::cancel_session(OAuthCredentials &creds,
                                     const UploadSession &session) {
    // Dropbox automatically expires unclosed upload sessions after 7 days.
    (void)creds;
    (void)session;
}

bool DropboxProvider::ensure_folder(OAuthCredentials &creds,
                                    const std::string &parent_folder_id,
                                    const std::string &parent_remote_path,
                                    const std::string &folder_name,
                                    std::string &out_folder_id,
                                    std::string &out_remote_path,
                                    std::string &out_error) {
    out_folder_id = parent_folder_id;
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    std::string base = parent_remote_path;
    while (!base.empty() && base.back() == '/') base.pop_back();
    if (!base.empty() && base.front() != '/') base.insert(base.begin(), '/');
    std::string full_path = base + "/" + folder_name;

    std::string payload = R"({"path":")" + HttpClient::json_escape(full_path) +
                          R"(","autorename":false})";

    HttpRequest req;
    req.method = "POST";
    req.url = "https://api.dropboxapi.com/2/files/create_folder_v2";
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = "application/json";
    req.body.assign(payload.begin(), payload.end());

    HttpResponse resp = HttpClient::send(req);
    // 200 OK = created; 409 Conflict (already exists) is fine and we reuse it.
    if (resp.ok() || (resp.status_code == 409 &&
                      resp.body.find("conflict") != std::string::npos)) {
        out_remote_path = full_path;
        return true;
    }

    out_error = "Dropbox create_folder_v2 failed (HTTP " +
                std::to_string(resp.status_code) + "): " +
                (!resp.body.empty() ? resp.body : resp.error);
    return false;
}

} // namespace CloudMirror
