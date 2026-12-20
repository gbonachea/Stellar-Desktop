#pragma once

#include <gdkmm/pixbuf.h>
#include <giomm/appinfo.h>
#include <giomm/icon.h>
#include <glibmm/refptr.h>

#include <string>
#include <unordered_map>

namespace desktop {

/// Loads bundled monochrome SVG glyphs, recolouring their alpha mask at
/// runtime so a single asset works for every theme and accent colour.
class Icons {
public:
    static std::string themed_name(const std::string& name);
    static Glib::RefPtr<Gdk::Pixbuf> symbolic(const std::string& name, int size, const std::string& color);
    static Glib::RefPtr<Gdk::Pixbuf> app_icon(const Glib::RefPtr<Gio::AppInfo>& app, int size);
    static Glib::RefPtr<Gdk::Pixbuf> gicon(const Glib::RefPtr<Gio::Icon>& icon, int size);
    static Glib::RefPtr<Gdk::Pixbuf> file_icon(const std::string& path, int size);
    static void clear_cache();

private:
    static std::unordered_map<std::string, Glib::RefPtr<Gdk::Pixbuf>> cache_;
};

} // namespace desktop
