#pragma once

#include <memory>
#include <string>
#include <vector>

namespace desktop::applications {

struct DefaultHandler {
    std::string mime;
    std::string label;
    std::string desktop_id;
    std::string application_name;
};

/// Helpers around the XDG MIME association database; no association is
/// invented when the system has none.
std::vector<DefaultHandler> defaults();
std::vector<DefaultHandler> handlers_for(const std::string& mime);

bool set_default_for_mime(const std::string& mime, const std::string& desktop_id);
bool open_with_default(const std::string& uri);

std::string terminal_desktop_id();
std::string file_manager_desktop_id();
bool launch_terminal(const std::string& directory);
bool open_directory(const std::string& path);
bool open_file_manager_uri(const std::string& uri);
bool launch_file_manager_window(const std::string& path);

} // namespace desktop::applications
