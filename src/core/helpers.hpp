#pragma once

#include "types.hpp"

#include <string>

namespace CloudMirror {

/**
 * Extracts a Google Drive folder ID from either a raw ID or a full Drive URL
 * such as "https://drive.google.com/drive/folders/1AbCdEfGhIjK?usp=sharing".
 */
std::string extract_gdrive_folder_id(const std::string &input);

/**
 * Renders a filename template replacing {kind}, {date}, and {time} and appending
 * the container extension (.mp4 or .mkv).
 */
std::string format_filename_template(const std::string &tmpl,
                                     StreamKind kind,
                                     ContainerFormat format,
                                     const std::string &date_str,
                                     const std::string &time_str);

} // namespace CloudMirror
