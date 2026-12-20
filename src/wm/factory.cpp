#include "wm_backend.hpp"

#include "xfwm/xfwm_backend.hpp"
#include "muffin/muffin_backend.hpp"

#include "../platform/x11/x11.hpp"

#include "desktop/common/settings.hpp"

#include <glib.h>
#include <glibmm/ustring.h>

#include <algorithm>
#include <cctype>
#include <memory>

namespace desktop::wm {

namespace {

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string first_version(const std::string& text) {
    GRegex* regex = g_regex_new("([0-9]+\\.[0-9]+(?:\\.[0-9]+)?)", G_REGEX_DEFAULT,
                                G_REGEX_MATCH_DEFAULT, nullptr);
    if (regex == nullptr) {
        return {};
    }
    GMatchInfo* match = nullptr;
    std::string result;
    if (g_regex_match(regex, text.c_str(), G_REGEX_MATCH_DEFAULT, &match)) {
        gchar* value = g_match_info_fetch(match, 1);
        if (value != nullptr) {
            result = value;
            g_free(value);
        }
    }
    if (match != nullptr) {
        g_match_info_free(match);
    }
    g_regex_unref(regex);
    return result;
}

} // namespace

std::string installed_version(const std::string& binary) {
    if (g_find_program_in_path(binary.c_str()) == nullptr) {
        return {};
    }
    std::vector<gchar*> argv = {const_cast<gchar*>(binary.c_str()),
                                const_cast<gchar*>("--version"), nullptr};
    gchar* standard_output = nullptr;
    gchar* standard_error = nullptr;
    gint status = 0;
    GError* error = nullptr;
    const bool spawned = g_spawn_sync(nullptr, argv.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr,
                                      nullptr, &standard_output, &standard_error, &status, &error);
    std::string output;
    if (standard_output != nullptr) {
        output += standard_output;
        g_free(standard_output);
    }
    if (standard_error != nullptr) {
        output += standard_error;
        g_free(standard_error);
    }
    if (error != nullptr) {
        g_error_free(error);
    }
    if (!spawned) {
        return {};
    }
    return first_version(output);
}

bool backend_installed(const std::string& id) {
    const char* binary = id == "muffin" ? "muffin" : "xfwm4";
    return g_find_program_in_path(binary) != nullptr;
}

WindowManagerInfo detect_backend(const std::string& id) {
    WindowManagerInfo info;
    info.id = id;
    info.name = id == "muffin" ? "Muffin" : "Xfwm4";
    info.binary = id == "muffin" ? "muffin" : "xfwm4";
    info.installed = backend_installed(id);
    if (info.installed) {
        info.version = installed_version(info.binary);
    }
    const std::string active = lower(x11::wm_name());
    info.running = info.installed && !active.empty() &&
                   active.find(info.id == "muffin" ? "muffin" : "xfwm4") != std::string::npos;

    if (!info.installed) {
        info.compatibility = "unavailable";
        info.detail = "El ejecutable " + info.binary + " no está instalado";
        return info;
    }

    if (id == "muffin") {
        Settings settings;
        info.compatibility = settings.str("wm-muffin-compatibility");
        if (info.compatibility == "compatible") {
            info.detail = "Verificado como gestor de ventanas X11 independiente en esta sesión";
        } else if (info.compatibility == "incompatible") {
            info.detail = "La versión instalada no pudo gestionar ventanas de forma independiente";
        } else {
            info.detail = "Disponible; la compatibilidad independiente se verifica al iniciar sesión";
        }
    } else {
        info.compatibility = "compatible";
        info.detail = "Gestor de ventanas principal con compositor integrado";
    }
    return info;
}

std::vector<WindowManagerInfo> detect_backends() {
    return {detect_backend("xfwm4"), detect_backend("muffin")};
}

std::shared_ptr<WindowManagerBackend> create_backend(const std::string& id) {
    if (id == "muffin") {
        return std::make_shared<MuffinBackend>();
    }
    return std::make_shared<XfwmBackend>();
}

} // namespace desktop::wm
