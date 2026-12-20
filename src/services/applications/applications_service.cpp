#include "applications_service.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/settings.hpp"
#include "desktop/common/xdg.hpp"

#include <giomm/appinfo.h>
#include <giomm/desktopappinfo.h>
#include <giomm/file.h>

#include <gio/gdesktopappinfo.h>

#include <algorithm>

namespace desktop::applications {

namespace {

struct MimeEntry {
    const char* mime;
    const char* label;
};

const std::vector<MimeEntry>& mime_table() {
    static const std::vector<MimeEntry> table = {
        {"text/html", "Navegador web"},
        {"inode/directory", "Gestor de archivos"},
        {"x-scheme-handler/http", "Navegador web (HTTP)"},
        {"text/plain", "Editor de texto"},
        {"image/png", "Visor de imágenes"},
        {"video/mp4", "Reproductor multimedia"},
        {"audio/mpeg", "Reproductor de audio"},
    };
    return table;
}

std::string app_id(const Glib::RefPtr<Gio::AppInfo>& app) {
    if (!app) {
        return {};
    }
    auto desktop = Glib::RefPtr<Gio::DesktopAppInfo>::cast_dynamic(app);
    if (desktop) {
        return desktop->get_id();
    }
    const std::string id = app->get_id();
    if (id.size() > 8 && id.substr(id.size() - 8) == ".desktop") {
        return id;
    }
    return {};
}

Glib::RefPtr<Gio::DesktopAppInfo> find_desktop(const std::string& id) {
    if (id.empty()) {
        return {};
    }
    return Gio::DesktopAppInfo::create(id);
}

std::string pick_terminal() {
    Settings settings;
    const std::string configured = settings.str("default-terminal");
    auto configured_app = find_desktop(configured);
    if (configured_app) {
        return configured;
    }
    static const std::vector<std::string> candidates = {
        "org.gnome.Terminal.desktop", "xfce4-terminal.desktop", "org.xfce.Terminal.desktop",
        "kitty.desktop", "Alacritty.desktop", "org.wezfurlong.wezterm.desktop",
        "org.gnome.Console.desktop", "konsole.desktop", "xterm.desktop"};
    for (const std::string& candidate : candidates) {
        if (find_desktop(candidate)) {
            return candidate;
        }
    }
    for (const auto& entry : xdg::load_applications()) {
        if (std::find(entry.categories.begin(), entry.categories.end(), "TerminalEmulator") !=
            entry.categories.end()) {
            return entry.id;
        }
    }
    return {};
}

std::string pick_file_manager() {
    auto app = Gio::AppInfo::get_default_for_type("inode/directory");
    std::string id = app_id(app);
    if (!id.empty()) {
        return id;
    }
    for (const auto& entry : xdg::load_applications()) {
        if (std::find(entry.categories.begin(), entry.categories.end(), "FileManager") !=
            entry.categories.end()) {
            return entry.id;
        }
    }
    return {};
}

} // namespace

std::vector<DefaultHandler> defaults() {
    std::vector<DefaultHandler> out;
    for (const auto& entry : mime_table()) {
        DefaultHandler handler;
        handler.mime = entry.mime;
        handler.label = entry.label;
        auto app = Gio::AppInfo::get_default_for_type(entry.mime);
        if (app) {
            handler.desktop_id = app_id(app);
            handler.application_name = app->get_display_name();
        }
        out.push_back(handler);
    }
    return out;
}

std::vector<DefaultHandler> handlers_for(const std::string& mime) {
    std::vector<DefaultHandler> out;
    for (const auto& app : Gio::AppInfo::get_all_for_type(mime)) {
        DefaultHandler handler;
        handler.mime = mime;
        handler.desktop_id = app_id(app);
        handler.application_name = app->get_display_name();
        if (!handler.desktop_id.empty()) {
            out.push_back(handler);
        }
    }
    return out;
}

bool set_default_for_mime(const std::string& mime, const std::string& desktop_id) {
    if (mime.empty() || desktop_id.empty()) {
        return false;
    }
    auto app = find_desktop(desktop_id);
    if (!app) {
        return false;
    }
    try {
        app->set_as_default_for_type(mime);
        return true;
    } catch (const Glib::Error& error) {
        log::warning("No se pudo establecer la aplicación predeterminada para " + mime + ": " +
                     error.what());
        return false;
    }
}

bool open_with_default(const std::string& uri) {
    try {
        Gio::AppInfo::launch_default_for_uri(uri);
        return true;
    } catch (const Glib::Error& error) {
        log::warning("No se pudo abrir " + uri + ": " + error.what());
        return false;
    }
}

std::string terminal_desktop_id() { return pick_terminal(); }

std::string file_manager_desktop_id() { return pick_file_manager(); }

bool launch_terminal(const std::string& directory) {
    const std::string id = pick_terminal();
    auto app = find_desktop(id);
    if (!app) {
        log::warning("No hay una terminal compatible instalada");
        return false;
    }
    const auto apps = xdg::load_applications();
    for (const auto& entry : apps) {
        if (entry.id == id) {
            xdg::launch_in_directory(entry, directory);
            return true;
        }
    }
    try {
        app->launch(std::vector<Glib::RefPtr<Gio::File>>{});
        return true;
    } catch (const Glib::Error& error) {
        log::warning("No se pudo abrir la terminal: " + std::string(error.what()));
        return false;
    }
}

bool open_directory(const std::string& path) {
    if (path.empty()) {
        return false;
    }
    try {
        auto file = Gio::File::create_for_path(path);
        return open_with_default(file->get_uri());
    } catch (const Glib::Error&) {
        return false;
    }
}

bool open_file_manager_uri(const std::string& uri) {
    if (uri.empty()) return false;
    auto app = find_desktop(pick_file_manager());
    if (!app) {
        log::warning("No se encontró un gestor de archivos predeterminado.");
        return false;
    }
    try {
        const std::vector<std::string> uris{uri};
        return app->launch_uris(uris);
    } catch (const Glib::Error& error) {
        log::warning("No se pudo abrir " + uri + " en el gestor de archivos: " +
                     std::string(error.what()));
        return false;
    }
}

bool launch_file_manager_window(const std::string& path) {
    const std::string id = pick_file_manager();
    auto app = find_desktop(id);
    if (!app) {
        return open_directory(path);
    }
    auto file = Gio::File::create_for_path(path);
    try {
        app->launch(std::vector<Glib::RefPtr<Gio::File>>{file});
        return true;
    } catch (const Glib::Error& error) {
        log::warning("No se pudo abrir el gestor de archivos: " + std::string(error.what()));
        return false;
    }
}

} // namespace desktop::applications
