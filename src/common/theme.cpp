#include "desktop/common/theme.hpp"

#include "desktop/common/paths.hpp"
#include "desktop/common/settings.hpp"

#include <giomm/settings.h>
#include <giomm/settingsschemasource.h>
#include <glibmm/fileutils.h>
#include <glibmm/keyfile.h>
#include <glibmm/miscutils.h>
#include <glibmm/spawn.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/settings.h>

#include <algorithm>
#include <cctype>
#include <sstream>
#include <vector>

namespace desktop {

namespace {

Palette g_current;
Glib::RefPtr<Gtk::CssProvider> g_provider;

int hex_component(const std::string& hex, std::size_t offset) {
    if (hex.size() < offset + 2) {
        return 0;
    }
    return std::stoi(hex.substr(offset, 2), nullptr, 16);
}

std::string normalize_hex(const std::string& value, const std::string& fallback) {
    std::string hex = value;
    if (!hex.empty() && hex.front() == '#') {
        hex.erase(hex.begin());
    }
    if (hex.size() != 6) {
        return fallback;
    }
    for (char c : hex) {
        if (!std::isxdigit(static_cast<unsigned char>(c))) {
            return fallback;
        }
    }
    return "#" + hex;
}

std::string css_font_family(const std::string& family) {
    std::string escaped;
    for (char c : family) {
        if (c == '"' || c == '\\') {
            escaped.push_back('\\');
        }
        escaped.push_back(c);
    }
    return escaped;
}

std::string read_stylesheet(const std::string& variant) {
    const std::string path = paths::themes_dir() + "/" + variant + "/desktop.css";
    try {
        return Glib::file_get_contents(path);
    } catch (const Glib::Error&) {
        return {};
    }
}

} // namespace

Palette palette_for(const std::string& theme, const std::string& accent) {
    Palette palette;
    if (theme == "light") {
        palette.panel = "#E9E9F2";
        palette.dock = "#DEDEEC";
        palette.surface = "#F4F4FA";
        palette.window = "#FAFAFE";
        palette.text = "#26283B";
        palette.text_secondary = "#5A5D75";
        palette.icon = "#4A4D66";
        palette.border = "#B7BACF";
        palette.accent = "#5B5F86";
        palette.selection = "#C9CCE4";
        palette.disabled = "#9A9DB2";
        palette.warning = "#8A5A1E";
        palette.danger = "#8E3B3B";
    }
    palette.accent = normalize_hex(accent, palette.accent);
    return palette;
}

std::string rgba_from_hex(const std::string& hex, double alpha) {
    const std::string normalized = normalize_hex(hex, "#000000");
    const int r = hex_component(normalized, 1);
    const int g = hex_component(normalized, 3);
    const int b = hex_component(normalized, 5);
    const double clamped = std::clamp(alpha, 0.0, 1.0);
    std::ostringstream out;
    out << "rgba(" << r << "," << g << "," << b << "," << clamped << ")";
    return out.str();
}

std::string darken(const std::string& hex, double factor) {
    const std::string normalized = normalize_hex(hex, "#000000");
    const double clamped = std::clamp(factor, 0.0, 1.0);
    std::ostringstream out;
    out << "#";
    for (int offset : {1, 3, 5}) {
        const int value = static_cast<int>(hex_component(normalized, offset) * clamped);
        const int bounded = std::clamp(value, 0, 255);
        out.width(2);
        out.fill('0');
        out << std::hex << bounded;
    }
    return out.str();
}

namespace {

void set_gsettings_string(const std::string& schema, const std::string& key, const std::string& value) {
    try {
        auto source = Gio::SettingsSchemaSource::get_default();
        if (!source) return;
        auto definition = source->lookup(schema, true);
        if (!definition || !definition->has_key(key)) return;
        auto* schema_key = g_settings_schema_get_key(definition->gobj(), key.c_str());
        auto* candidate = g_variant_ref_sink(g_variant_new_string(value.c_str()));
        const bool accepted = g_settings_schema_key_range_check(schema_key, candidate);
        g_variant_unref(candidate);
        g_settings_schema_key_unref(schema_key);
        if (!accepted) return;
        auto settings = Gio::Settings::create(schema);
        if (settings->get_string(key) != value && settings->is_writable(key)) {
            settings->set_string(key, value);
        }
    } catch (const Glib::Error&) {
    }
}

void update_gtk_settings_ini(const std::string& path, const std::string& variant,
                             const std::string& theme_name, const std::string& icon_theme) {
    try {
        Glib::KeyFile ini;
        if (Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
            ini.load_from_file(path, Glib::KEY_FILE_KEEP_COMMENTS | Glib::KEY_FILE_KEEP_TRANSLATIONS);
        }
        const auto previous = ini.to_data();
        ini.set_string("Settings", "gtk-theme-name", theme_name);
        ini.set_boolean("Settings", "gtk-application-prefer-dark-theme", variant == "dark");
        if (!icon_theme.empty()) {
            ini.set_string("Settings", "gtk-icon-theme-name", icon_theme);
        } else if (ini.has_key("Settings", "gtk-icon-theme-name")) {
            ini.remove_key("Settings", "gtk-icon-theme-name");
        }
        const auto updated = ini.to_data();
        if (updated != previous) {
            g_mkdir_with_parents(Glib::path_get_dirname(path).c_str(), 0755);
            Glib::file_set_contents(path, updated);
        }
    } catch (const Glib::Error& error) {
        g_warning("No se pudo sincronizar %s: %s", path.c_str(), error.what().c_str());
    }
}

void try_spawn(const std::vector<std::string>& argv) {
    try {
        if (argv.empty() || Glib::find_program_in_path(argv.front()).empty()) return;
        Glib::spawn_async("", argv, Glib::SPAWN_SEARCH_PATH | Glib::SPAWN_STDOUT_TO_DEV_NULL |
                                     Glib::SPAWN_STDERR_TO_DEV_NULL);
    } catch (const Glib::Error&) {
    }
}

} // namespace

void Theme::apply_system_theme(const std::string& variant, const std::string& icon_theme) {
    const auto config = Glib::get_user_config_dir();
    const std::string color_scheme = variant == "dark" ? "prefer-dark" : "default";
    const std::string adwaita = variant == "dark" ? "Adwaita-dark" : "Adwaita";
    const std::string greybird = variant == "dark" ? "Greybird-dark" : "Greybird";
    const bool installed = Glib::file_test("/usr/share/themes/" + greybird + "/gtk-3.0/gtk.css",
                                          Glib::FILE_TEST_IS_REGULAR);
    const std::string& gtk_theme = installed ? greybird : adwaita;
    update_gtk_settings_ini(Glib::build_filename(config, "gtk-3.0", "settings.ini"),
                            variant, gtk_theme, icon_theme);
    update_gtk_settings_ini(Glib::build_filename(config, "gtk-4.0", "settings.ini"),
                            variant, adwaita, icon_theme);
    set_gsettings_string("org.gnome.desktop.interface", "color-scheme", color_scheme);
    set_gsettings_string("org.gnome.desktop.interface", "gtk-theme", gtk_theme);
    if (!icon_theme.empty())
        set_gsettings_string("org.gnome.desktop.interface", "icon-theme", icon_theme);
    // Commonly present on Cinnamon/Muffin desktops.
    set_gsettings_string("org.cinnamon.desktop.interface", "gtk-theme", gtk_theme);
    set_gsettings_string("org.cinnamon.desktop.interface", "color-scheme", color_scheme);
    if (!icon_theme.empty())
        set_gsettings_string("org.cinnamon.desktop.interface", "icon-theme", icon_theme);

    // Xfce/xsettings consumers (safe when xfconf is unavailable).
    try_spawn({"xfconf-query", "-c", "xsettings", "-p", "/Net/ThemeName", "-s",
               gtk_theme, "--create", "-t", "string"});
    if (!icon_theme.empty())
        try_spawn({"xfconf-query", "-c", "xsettings", "-p", "/Net/IconThemeName", "-s", icon_theme,
                   "--create", "-t", "string"});
}

void Theme::apply(const Settings& settings) {
    const std::string variant = settings.str("theme") == "light" ? "light" : "dark";
    const Palette palette = palette_for(variant, settings.str("accent-color"));
    g_current = palette;

    const double panel_opacity = settings.boolean("transparency") ? settings.number("panel-opacity") : 1.0;
    const double dock_opacity = settings.boolean("transparency") ? settings.number("dock-opacity") : 1.0;
    const int font_size = settings.integer("font-size");
    const std::string font_family = settings.str("font-family");

    std::ostringstream css;
    css << "@define-color panel_bg " << rgba_from_hex(palette.panel, panel_opacity) << ";\n";
    css << "@define-color dock_bg " << rgba_from_hex(palette.dock, dock_opacity) << ";\n";
    css << "@define-color surface_bg " << rgba_from_hex(palette.surface, 0.96) << ";\n";
    css << "@define-color menu_bg " << rgba_from_hex(palette.surface, 0.98) << ";\n";
    css << "@define-color window_bg " << palette.window << ";\n";
    css << "@define-color card_bg " << palette.surface << ";\n";
    css << "@define-color sidebar_bg " << palette.window << ";\n";
    css << "@define-color field_bg " << palette.selection << ";\n";
    css << "@define-color text " << palette.text << ";\n";
    css << "@define-color text_secondary " << palette.text_secondary << ";\n";
    css << "@define-color icon " << palette.icon << ";\n";
    css << "@define-color border " << palette.border << ";\n";
    css << "@define-color accent " << palette.accent << ";\n";
    css << "@define-color selection " << palette.selection << ";\n";
    css << "@define-color disabled " << palette.disabled << ";\n";
    css << "@define-color warning " << palette.warning << ";\n";
    css << "@define-color danger " << palette.danger << ";\n\n";
    css << read_stylesheet(variant);
    css << "\n* { font-family: \"" << css_font_family(font_family) << "\"; font-size: "
        << font_size << "pt; }\n";

    if (!g_provider) {
        g_provider = Gtk::CssProvider::create();
        if (auto screen = Gdk::Screen::get_default()) {
            Gtk::StyleContext::add_provider_for_screen(
                screen, g_provider, GTK_STYLE_PROVIDER_PRIORITY_APPLICATION);
        }
    }
    try {
        g_provider->load_from_data(css.str());
    } catch (const Glib::Error& error) {
        g_warning("Unable to load desktop stylesheet: %s", error.what().c_str());
    }

    const std::string icon_theme = settings.str("icon-theme");
    if (auto gtk_settings = Gtk::Settings::get_default()) {
        gtk_settings->property_gtk_application_prefer_dark_theme().set_value(variant == "dark");
        auto theme = Gtk::IconTheme::get_default();
        const auto roots = theme->get_search_path();
        const auto bundled = paths::icons_dir();
        if (std::find(roots.begin(), roots.end(), bundled) == roots.end()) {
            theme->prepend_search_path(bundled);
        }
        if (icon_theme.empty()) {
            gtk_settings_reset_property(gtk_settings->gobj(), "gtk-icon-theme-name");
        } else {
            gtk_settings->set_property("gtk-icon-theme-name", icon_theme);
        }
    }
    Theme::apply_system_theme(variant, icon_theme);
}

const Palette& Theme::current() {
    return g_current;
}

Glib::RefPtr<Gtk::CssProvider> Theme::provider() {
    return g_provider;
}

void Theme::add_class(Gtk::Widget& widget, const std::string& css_class) {
    widget.get_style_context()->add_class(css_class);
}

void Theme::remove_class(Gtk::Widget& widget, const std::string& css_class) {
    widget.get_style_context()->remove_class(css_class);
}

} // namespace desktop
