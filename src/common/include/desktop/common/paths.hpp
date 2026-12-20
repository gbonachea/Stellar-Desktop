#pragma once

#include <string>

namespace desktop::paths {

/// Root directory that contains icons/, wallpapers/, themes/ and schemas/.
std::string resource_dir();
std::string icons_dir();
std::string wallpapers_dir();
std::string themes_dir();
std::string default_wallpaper();
std::string user_config_dir();
std::string user_data_dir();
std::string user_desktop_dir();
std::string applications_dir();

/// Creates the private configuration/data directories when missing.
bool ensure_user_dirs();

/// Sets the environment required by every desktop process: X11 backend and,
/// during development, the directory holding the compiled GSettings schema.
void prepare_environment();

/// True when the bundled default wallpaper file exists.
bool default_wallpaper_available();

} // namespace desktop::paths
