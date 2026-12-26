#include "helpers.hpp"

namespace CloudMirror {

namespace {

void replace_all(std::string &s, const std::string &from, const std::string &to) {
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
}

std::string trim(const std::string &s) {
    size_t start = 0;
    while (start < s.size() && (s[start] == ' ' || s[start] == '\t' || s[start] == '\r' || s[start] == '\n')) {
        ++start;
    }
    size_t end = s.size();
    while (end > start && (s[end - 1] == ' ' || s[end - 1] == '\t' || s[end - 1] == '\r' || s[end - 1] == '\n')) {
        --end;
    }
    return s.substr(start, end - start);
}

} // namespace

std::string extract_gdrive_folder_id(const std::string &input) {
    std::string s = trim(input);
    if (s.empty()) return {};

    // Handle URL forms: .../folders/<ID>?... or .../folders/<ID>/...
    const std::string marker = "/folders/";
    size_t pos = s.find(marker);
    if (pos != std::string::npos) {
        s = s.substr(pos + marker.size());
    }

    // Strip query string, fragment, or trailing slash
    size_t cut = s.find_first_of("?#/&");
    if (cut != std::string::npos) {
        s = s.substr(0, cut);
    }

    return trim(s);
}

std::string format_filename_template(const std::string &tmpl,
                                     StreamKind kind,
                                     ContainerFormat format,
                                     const std::string &date_str,
                                     const std::string &time_str) {
    std::string name = tmpl.empty() ? "stream_{kind}_{date}_{time}" : tmpl;
    replace_all(name, "{kind}", stream_kind_name(kind));
    replace_all(name, "{date}", date_str);
    replace_all(name, "{time}", time_str);
    name += container_extension(format);
    return name;
}

std::string format_both_vod_folder_name(const std::string &date_str) {
    return "VOD " + date_str;
}

std::string format_both_vod_filename(StreamKind kind,
                                     ContainerFormat format,
                                     const std::string &date_str) {
    return std::string("VOD ") + stream_kind_name(kind) + " " + date_str +
           container_extension(format);
}

} // namespace CloudMirror
