#include "desktop/common/paths.hpp"

#include <glib.h>
#include <glibmm/miscutils.h>
#include <glibmm/fileutils.h>
#include <glibmm/keyfile.h>

#include <cstdlib>
#include <filesystem>

namespace desktop::paths {

namespace {

bool exists(const std::string& path) {
    return !path.empty() && Glib::file_test(path, Glib::FILE_TEST_EXISTS);
}

std::string env_or_empty(const char* name) {
    const char* value = g_getenv(name);
    return value != nullptr ? std::string(value) : std::string();
}

} // namespace

std::string resource_dir() {
    static const std::string dir = [] {
        const std::string from_env = env_or_empty("DESKTOP_RESOURCE_DIR");
        if (exists(from_env)) {
            return from_env;
        }
        if (exists(std::string(DESKTOP_INSTALL_DATA_DIR) + "/themes")) {
            return std::string(DESKTOP_INSTALL_DATA_DIR);
        }
        return std::string(DESKTOP_SOURCE_RESOURCE_DIR);
    }();
    return dir;
}

std::string icons_dir() {
    return resource_dir() + "/icons";
}

std::string wallpapers_dir() {
    return resource_dir() + "/wallpapers";
}

std::string themes_dir() {
    return resource_dir() + "/themes";
}

std::string default_wallpaper() {
    return wallpapers_dir() + "/default.png";
}

bool default_wallpaper_available() {
    return exists(default_wallpaper());
}

std::string user_config_dir() {
    return Glib::build_filename(Glib::get_user_config_dir(), "stellar-desktop");
}

std::string user_data_dir() {
    return Glib::build_filename(Glib::get_user_data_dir(), "stellar-desktop");
}

std::string user_desktop_dir() {
    const std::string from_config = Glib::build_filename(Glib::get_user_config_dir(), "user-dirs.dirs");
    if (exists(from_config)) {
        Glib::KeyFile key_file;
        try {
            key_file.load_from_file(from_config, Glib::KEY_FILE_NONE);
            const std::string value = key_file.get_string("XDG", "DESKTOP").raw();
            if (!value.empty()) {
                return value;
            }
        } catch (const Glib::Error&) {
        }
    }
    return Glib::build_filename(Glib::get_home_dir(), "Desktop");
}

std::string applications_dir() {
    return Glib::build_filename(Glib::get_user_data_dir(), "applications");
}

bool ensure_user_dirs() {
    bool ok = true;
    for (const std::string& dir : {user_config_dir(), user_data_dir(), applications_dir()}) {
        std::error_code error;
        std::filesystem::create_directories(dir, error);
        if (error) {
            ok = false;
        }
    }
    return ok;
}

void prepare_environment() {
    if (g_getenv("GDK_BACKEND") == nullptr) {
        g_setenv("GDK_BACKEND", "x11", TRUE);
    }
    if (g_getenv("DESKTOP_RESOURCE_DIR") == nullptr) {
        g_setenv("DESKTOP_RESOURCE_DIR", resource_dir().c_str(), FALSE);
    }
    if (g_getenv("GSETTINGS_SCHEMA_DIR") == nullptr) {
        const std::string build_schemas = DESKTOP_BUILD_SCHEMA_DIR;
        if (exists(build_schemas + "/gschemas.compiled")) {
            g_setenv("GSETTINGS_SCHEMA_DIR", build_schemas.c_str(), FALSE);
        } else {
            const std::string bundled_schemas = resource_dir() + "/schemas";
            if (exists(bundled_schemas + "/gschemas.compiled")) {
                g_setenv("GSETTINGS_SCHEMA_DIR", bundled_schemas.c_str(), FALSE);
            }
        }
    }
}

} // namespace desktop::paths
