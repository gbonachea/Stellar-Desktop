#include "input_service.hpp"

#include "desktop/common/log.hpp"

#include <gtkmm/settings.h>
#include <gdk/gdkx.h>

#include <X11/XKBlib.h>
#include <X11/Xlib.h>
#include <X11/keysym.h>

#include <glib.h>

#include <cmath>
#include <fstream>
#include <sstream>

namespace desktop::input {

namespace {

Display* display() {
    GdkDisplay* gdk_display = gdk_display_get_default();
    return gdk_display != nullptr ? GDK_DISPLAY_XDISPLAY(gdk_display) : nullptr;
}

} // namespace

std::vector<LayoutEntry> keyboard_layouts() {
    std::vector<LayoutEntry> entries;
    std::ifstream stream("/usr/share/X11/xkb/rules/evdev.lst");
    if (!stream) {
        return entries;
    }
    bool in_layouts = false;
    std::string line;
    while (std::getline(stream, line)) {
        if (!line.empty() && line[0] == '!') {
            in_layouts = line.find("layout") != std::string::npos;
            continue;
        }
        if (!in_layouts) {
            continue;
        }
        if (line.empty()) {
            in_layouts = false;
            continue;
        }
        std::istringstream parser(line);
        std::string code;
        parser >> code;
        std::string description;
        std::getline(parser, description);
        if (!description.empty() && description.front() == ' ') {
            description.erase(0, description.find_first_not_of(' '));
        }
        if (!code.empty()) {
            entries.push_back(LayoutEntry{code, description});
        }
    }
    return entries;
}

bool apply_keyboard_layout(const std::string& layout, const std::string& variant,
                           std::function<void(bool, std::string)> done) {
    if (g_find_program_in_path("setxkbmap") == nullptr) {
        if (done) {
            done(false, "setxkbmap no está instalado");
        }
        return false;
    }
    std::vector<std::string> owned = {"setxkbmap", "-layout", layout};
    if (!variant.empty()) {
        owned.push_back("-variant");
        owned.push_back(variant);
    }
    std::vector<char*> raw;
    for (std::string& argument : owned) {
        raw.push_back(argument.data());
    }
    raw.push_back(nullptr);
    GError* error = nullptr;
    const gboolean spawned =
        g_spawn_async(nullptr, raw.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr, nullptr,
                      nullptr, &error);
    const bool ok = spawned != FALSE;
    std::string message;
    if (!ok) {
        message = error != nullptr ? error->message : "No se pudo ejecutar setxkbmap";
        log::warning(message);
    }
    if (error != nullptr) {
        g_error_free(error);
    }
    if (done) {
        done(ok, message);
    }
    return ok;
}

bool apply_repeat(int delay_ms, int interval_ms, std::string& error) {
    Display* dpy = display();
    if (dpy == nullptr) {
        error = "No hay conexión X11";
        return false;
    }
    if (XkbSetAutoRepeatRate(dpy, XkbUseCoreKbd, static_cast<unsigned int>(delay_ms),
                             static_cast<unsigned int>(interval_ms)) == 0) {
        error = "El servidor X rechazó la configuración de repetición";
        return false;
    }
    XFlush(dpy);
    return true;
}

bool apply_pointer_acceleration(double acceleration, std::string& error) {
    Display* dpy = display();
    if (dpy == nullptr) {
        error = "No hay conexión X11";
        return false;
    }
    int numerator = 1;
    int denominator = 1;
    if (acceleration <= -0.01) {
        numerator = 1;
        denominator = static_cast<int>(std::lround(1.0 + std::fabs(acceleration) * 5.0));
    } else if (acceleration >= 0.01) {
        numerator = static_cast<int>(std::lround(1.0 + acceleration * 5.0));
        denominator = 1;
    }
    if (XChangePointerControl(dpy, True, True, numerator, denominator, 4) == 0) {
        error = "El servidor X rechazó la configuración del puntero";
        return false;
    }
    XFlush(dpy);
    return true;
}

void apply_double_click_time(int milliseconds) {
    auto settings = Gtk::Settings::get_default();
    if (settings) {
        settings->set_property("gtk-double-click-time", milliseconds);
    }
}

} // namespace desktop::input
