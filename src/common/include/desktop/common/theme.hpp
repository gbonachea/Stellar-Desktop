#pragma once

#include <gtkmm/cssprovider.h>
#include <gtkmm/stylecontext.h>

#include <string>

namespace desktop {

class Settings;

struct Palette {
    std::string panel{"#262840"};
    std::string dock{"#303247"};
    std::string surface{"#393B53"};
    std::string window{"#292B40"};
    std::string text{"#E2E3EE"};
    std::string text_secondary{"#B7BACF"};
    std::string icon{"#AEB2D0"};
    std::string border{"#565971"};
    std::string accent{"#C0C4E5"};
    std::string selection{"#484C67"};
    std::string disabled{"#74788E"};
    std::string warning{"#D9A86C"};
    std::string danger{"#C97A7A"};
};

Palette palette_for(const std::string& theme, const std::string& accent);
std::string rgba_from_hex(const std::string& hex, double alpha);
std::string darken(const std::string& hex, double factor);

class Theme {
public:
    /// Loads the base stylesheet for the configured theme and re-applies the
    /// colour tokens, typography, opacity and animation settings.
    static void apply(const Settings& settings);
    /// Propagates the selected theme to system-wide GTK, icon and WM settings
    /// so third-party apps (Nemo, Muffin, etc.) follow the Stellar theme.
    static void apply_system_theme(const std::string& variant, const std::string& icon_theme);
    static const Palette& current();
    static Glib::RefPtr<Gtk::CssProvider> provider();

    /// Applies a CSS class to a widget style context.
    static void add_class(Gtk::Widget& widget, const std::string& css_class);
    static void remove_class(Gtk::Widget& widget, const std::string& css_class);
};

} // namespace desktop
