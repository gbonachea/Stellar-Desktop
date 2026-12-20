#include "desktop/common/icons.hpp"

#include "desktop/common/paths.hpp"

#include <gdk/gdkcairo.h>
#include <gtk/gtk.h>
#include <gtkmm/icontheme.h>
#include <giomm/file.h>

#include <cairo.h>

#include <cstdlib>

namespace desktop {

std::unordered_map<std::string, Glib::RefPtr<Gdk::Pixbuf>> Icons::cache_;

namespace {

bool parse_hex(const std::string& color, double& r, double& g, double& b) {
    std::string hex = color;
    if (!hex.empty() && hex.front() == '#') {
        hex.erase(hex.begin());
    }
    if (hex.size() != 6) {
        return false;
    }
    try {
        r = std::stoi(hex.substr(0, 2), nullptr, 16) / 255.0;
        g = std::stoi(hex.substr(2, 2), nullptr, 16) / 255.0;
        b = std::stoi(hex.substr(4, 2), nullptr, 16) / 255.0;
    } catch (const std::exception&) {
        return false;
    }
    return true;
}

Glib::RefPtr<Gdk::Pixbuf> recolor(const Glib::RefPtr<Gdk::Pixbuf>& source, const std::string& color) {
    double r = 1.0;
    double g = 1.0;
    double b = 1.0;
    parse_hex(color, r, g, b);

    const int width = source->get_width();
    const int height = source->get_height();
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t* cr = cairo_create(surface);
    gdk_cairo_set_source_pixbuf(cr, source->gobj(), 0, 0);
    cairo_paint(cr);
    cairo_set_operator(cr, CAIRO_OPERATOR_IN);
    cairo_set_source_rgba(cr, r, g, b, 1.0);
    cairo_paint(cr);
    cairo_destroy(cr);
    cairo_surface_flush(surface);

    GdkPixbuf* raw = gdk_pixbuf_get_from_surface(surface, 0, 0, width, height);
    cairo_surface_destroy(surface);
    if (raw == nullptr) {
        return source;
    }
    Glib::RefPtr<Gdk::Pixbuf> result = Glib::wrap(raw, true);
    g_object_unref(raw);
    return result;
}

} // namespace

std::string Icons::themed_name(const std::string& name) {
    // Use freedesktop names so installed GTK themes can supply the same roles.
    static const std::unordered_map<std::string, std::string> names{
        {"logo","start-here"}, {"launcher","view-app-grid"}, {"dock-launcher","view-app-grid"},
        {"dock-folder","folder"}, {"settings","preferences-system"}, {"dock-settings","preferences-system"},
        {"appearance","preferences-desktop-appearance"}, {"dock-appearance","preferences-desktop-appearance"},
        {"trash-empty","user-trash"}, {"dock-trash","user-trash"}, {"trash-full","user-trash-full"},
        {"dock-trash-full","user-trash-full"}, {"ac-power","ac-adapter"}, {"add","list-add"},
        {"remove","list-remove"}, {"arrow-down","go-down"}, {"arrow-up","go-up"},
        {"chevron-down","pan-down"}, {"chevron-up","pan-up"}, {"chevron-left","go-previous"},
        {"chevron-right","go-next"}, {"battery-charging","battery-good-charging"},
        {"battery-high","battery-good"}, {"battery-medium","battery-level-50"},
        {"bell","notifications"}, {"calendar","x-office-calendar"}, {"check","object-select"},
        {"clock","preferences-system-time"}, {"close","window-close"}, {"defaults","document-revert"},
        {"display","video-display"}, {"documents","folder-documents"}, {"downloads","folder-download"},
        {"ethernet","network-wired"}, {"hibernate","system-hibernate"}, {"home","user-home"},
        {"info","dialog-information"}, {"keyboard","input-keyboard"}, {"lock","system-lock-screen"},
        {"logout","system-log-out"}, {"mouse","input-mouse"}, {"network-off","network-offline"},
        {"network","preferences-system-network"}, {"power","system-shutdown"}, {"reboot","system-reboot"},
        {"search","edit-find"}, {"star","non-starred"}, {"star-filled","starred"}, {"suspend","system-suspend"},
        {"user","avatar-default"}, {"volume-high","audio-volume-high"}, {"volume-low","audio-volume-low"},
        {"volume-medium","audio-volume-medium"}, {"volume-muted","audio-volume-muted"},
        {"warning","dialog-warning"}, {"wifi-disconnected","network-wireless-offline"},
        {"wifi-high","network-wireless-signal-excellent"}, {"wifi-low","network-wireless-signal-weak"},
        {"wifi-medium","network-wireless-signal-ok"}, {"wifi-off","network-wireless-disabled"},
        {"workspaces","preferences-desktop-multitasking"}
    };
    auto it = names.find(name);
    const auto& standard = it == names.end() ? name : it->second;
    auto theme = Gtk::IconTheme::get_default();
    if (theme && theme->has_icon(standard)) return standard;
    if (theme && theme->has_icon(standard + "-symbolic")) return standard + "-symbolic";
    return {};
}

Glib::RefPtr<Gdk::Pixbuf> Icons::symbolic(const std::string& name, int size, const std::string& color) {
    const auto themed = themed_name(name);
    if (!themed.empty()) {
        try {
            return Gtk::IconTheme::get_default()->load_icon(themed, size, Gtk::ICON_LOOKUP_FORCE_SIZE);
        } catch (const Glib::Error&) {
            // A missing or unreadable theme asset falls back to the bundled SVG.
        }
    }
    const std::string key = "sym|" + name + "|" + std::to_string(size) + "|" + color;
    const auto cached = cache_.find(key);
    if (cached != cache_.end()) {
        return cached->second;
    }

    const std::string path = paths::icons_dir() + "/symbolic/" + name + ".svg";
    Glib::RefPtr<Gdk::Pixbuf> loaded;
    try {
        loaded = Gdk::Pixbuf::create_from_file(path, size, size, true);
    } catch (const Glib::Error&) {
        return {};
    }
    auto colored = recolor(loaded, color);
    if (cache_.size() > 512) {
        cache_.clear();
    }
    cache_[key] = colored;
    return colored;
}

Glib::RefPtr<Gdk::Pixbuf> Icons::gicon(const Glib::RefPtr<Gio::Icon>& icon, int size) {
    if (!icon) {
        return {};
    }
    auto theme = Gtk::IconTheme::get_default();
    if (!theme) {
        return {};
    }
    GError* error = nullptr;
    GtkIconInfo* info = gtk_icon_theme_lookup_by_gicon(theme->gobj(), icon->gobj(), size,
                                                       GTK_ICON_LOOKUP_FORCE_SIZE);
    if (info == nullptr) {
        return {};
    }
    GdkPixbuf* raw = gtk_icon_info_load_icon(info, &error);
    g_object_unref(info);
    if (error != nullptr) {
        g_error_free(error);
    }
    if (raw == nullptr) {
        return {};
    }
    Glib::RefPtr<Gdk::Pixbuf> pixbuf = Glib::wrap(raw, true);
    g_object_unref(raw);
    return pixbuf;
}

Glib::RefPtr<Gdk::Pixbuf> Icons::app_icon(const Glib::RefPtr<Gio::AppInfo>& app, int size) {
    if (app) {
        auto pixbuf = gicon(app->get_icon(), size);
        if (pixbuf) {
            return pixbuf;
        }
    }
    try {
        auto theme = Gtk::IconTheme::get_default();
        return theme->load_icon("application-x-executable", size, Gtk::ICON_LOOKUP_FORCE_SIZE);
    } catch (const Glib::Error&) {
        return {};
    }
}

Glib::RefPtr<Gdk::Pixbuf> Icons::file_icon(const std::string& path, int size) {
    try {
        auto file = Gio::File::create_for_path(path);
        auto info = file->query_info("standard::icon,standard::content-type",
                                     Gio::FILE_QUERY_INFO_NONE);
        if (info) {
            auto pixbuf = gicon(info->get_icon(), size);
            if (pixbuf) {
                return pixbuf;
            }
        }
    } catch (const Glib::Error&) {
    }
    try {
        auto theme = Gtk::IconTheme::get_default();
        return theme->load_icon("text-x-generic", size, Gtk::ICON_LOOKUP_FORCE_SIZE);
    } catch (const Glib::Error&) {
        return {};
    }
}

void Icons::clear_cache() {
    cache_.clear();
}

} // namespace desktop
