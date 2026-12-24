#include "gdrive-provider.hpp"

#include "../core/helpers.hpp"
#include "http-client.hpp"
#include "oauth-manager.hpp"

namespace CloudMirror {

namespace {

std::string extract_basename(const std::string &path) {
    size_t slash = path.find_last_of("/\\");
    return (slash == std::string::npos) ? path : path.substr(slash + 1);
}

} // namespace

bool GoogleDriveProvider::begin_upload_session(OAuthCredentials &creds,
                                               const std::string &remote_path,
                                               const std::string &mime_type,
                                               UploadSession &out_session,
                                               std::string &out_error) {
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    std::string filename = extract_basename(remote_path);
    std::string folder_id = extract_gdrive_folder_id(out_session.folder_id);
    std::string metadata = R"({"name":")" + HttpClient::json_escape(filename) + R"(")";
    if (!folder_id.empty()) {
        metadata += R"(,"parents":[")" + HttpClient::json_escape(folder_id) + R"("])";
    }
    metadata += "}";

    HttpRequest req;
    req.method = "POST";
    req.url = "https://www.googleapis.com/upload/drive/v3/files?uploadType=resumable";
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = "application/json; charset=UTF-8";
    req.headers["X-Upload-Content-Type"] = mime_type;
    req.body.assign(metadata.begin(), metadata.end());

    HttpResponse resp = HttpClient::send(req);
    if (!resp.ok()) {
        out_error = "Google Drive init resumable upload failed (HTTP " +
                    std::to_string(resp.status_code) + "): " + resp.body;
        return false;
    }

    out_session.upload_url = resp.header("location");
    if (out_session.upload_url.empty()) {
        out_error = "Google Drive did not return a resumable Location header.";
        return false;
    }

    out_session.remote_path = remote_path;
    out_session.mime_type = mime_type;
    out_session.bytes_committed = 0;
    return true;
}

bool GoogleDriveProvider::upload_chunk(OAuthCredentials &creds,
                                       UploadSession &session,
                                       const UploadChunk &chunk,
                                       std::string &out_error) {
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    HttpRequest req;
    req.method = "PUT";
    req.url = session.upload_url;
    req.timeout_ms = 120000;
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    req.headers["Content-Type"] = session.mime_type;

    if (chunk.data.empty() && chunk.is_final) {
        req.headers["Content-Range"] =
            "bytes */" + std::to_string(session.bytes_committed);
    } else {
        uint64_t start = chunk.offset;
        uint64_t end = chunk.offset + chunk.data.size() - 1;
        std::string total_str =
            chunk.is_final ? std::to_string(end + 1) : std::string("*");
        req.headers["Content-Range"] =
            "bytes " + std::to_string(start) + "-" + std::to_string(end) + "/" + total_str;
        req.body = chunk.data;
    }

    HttpResponse resp = HttpClient::send(req);
    // Google Drive responds with 308 Resume Incomplete for non-final chunks, 200/201 for final
    if (resp.status_code == 308 || resp.ok()) {
        session.bytes_committed = chunk.offset + chunk.data.size();
        return true;
    }

    out_error = "Google Drive chunk upload failed (HTTP " +
                std::to_string(resp.status_code) + "): " +
                (!resp.body.empty() ? resp.body : resp.error);
    return false;
}

bool GoogleDriveProvider::finalize_session(OAuthCredentials &creds,
                                           UploadSession &session,
                                           std::string &out_error) {
    // Google Drive commits the file automatically when the final chunk includes total size.
    (void)creds;
    (void)session;
    (void)out_error;
    return true;
}

void GoogleDriveProvider::cancel_session(OAuthCredentials &creds,
                                         const UploadSession &session) {
    if (session.upload_url.empty()) return;
    HttpRequest req;
    req.method = "DELETE";
    req.url = session.upload_url;
    req.headers["Authorization"] = "Bearer " + creds.access_token;
    HttpClient::send(req);
}

bool GoogleDriveProvider::ensure_folder(OAuthCredentials &creds,
                                        const std::string &parent_folder_id,
                                        const std::string &parent_remote_path,
                                        const std::string &folder_name,
                                        std::string &out_folder_id,
                                        std::string &out_remote_path,
                                        std::string &out_error) {
    out_remote_path = parent_remote_path;
    if (!OAuthManager::ensure_valid_token(type(), creds, out_error)) {
        return false;
    }

    std::string parent_id = extract_gdrive_folder_id(parent_folder_id);

    // Check if a folder with this exact name already exists inside parent_id
    std::string query = "name = '" + folder_name +
                        "' and mimeType = 'application/vnd.google-apps.folder' and trashed = false";
    if (!parent_id.empty()) {
        query += " and '" + parent_id + "' in parents";
    }

    HttpRequest find_req;
    find_req.method = "GET";
    find_req.url = "https://www.googleapis.com/drive/v3/files?q=" +
                   HttpClient::url_encode(query) +
                   "&fields=files(id,name)&pageSize=1";
    find_req.headers["Authorization"] = "Bearer " + creds.access_token;

    HttpResponse find_resp = HttpClient::send(find_req);
    if (find_resp.ok()) {
        std::string existing_id = HttpClient::json_extract_string(find_resp.body, "id");
        if (!existing_id.empty()) {
            out_folder_id = existing_id;
            return true;
        }
    }

    // Create the folder
    std::string metadata = R"({"name":")" + HttpClient::json_escape(folder_name) +
                           R"(","mimeType":"application/vnd.google-apps.folder")";
    if (!parent_id.empty()) {
        metadata += R"(,"parents":[")" + HttpClient::json_escape(parent_id) + R"("])";
    }
    metadata += "}";

    HttpRequest create_req;
    create_req.method = "POST";
    create_req.url = "https://www.googleapis.com/drive/v3/files?fields=id";
    create_req.headers["Authorization"] = "Bearer " + creds.access_token;
    create_req.headers["Content-Type"] = "application/json; charset=UTF-8";
    create_req.body.assign(metadata.begin(), metadata.end());

    HttpResponse create_resp = HttpClient::send(create_req);
    if (!create_resp.ok()) {
        out_error = "Google Drive create folder failed (HTTP " +
                    std::to_string(create_resp.status_code) + "): " +
                    (!create_resp.body.empty() ? create_resp.body : create_resp.error);
        return false;
    }

    std::string new_id = HttpClient::json_extract_string(create_resp.body, "id");
    if (new_id.empty()) {
        out_error = "Google Drive did not return a folder id.";
        return false;
    }

    out_folder_id = new_id;
    return true;
}

} // namespace CloudMirror
