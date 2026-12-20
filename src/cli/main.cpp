#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/settings.hpp"

#include <gio/gio.h>
#include <giomm/init.h>
#include <glib.h>

#include <iostream>
#include <string>
#include <vector>

namespace {

int usage() {
    std::cout
        << "Uso: stellar-ctl <comando> [argumentos]\n"
        << "Comandos:\n"
        << "  status\n"
        << "  session logout|reboot|shutdown|suspend|hibernate|lock\n"
        << "  panel toggle-launcher\n"
        << "  dock toggle-launcher\n"
        << "  settings [--page <id>]\n"
        << "  wm list|active|select <xfwm4|muffin>\n"
        << "  notify <summary> [body]\n";
    return 1;
}

bool call(const char* bus, const char* path, const char* iface, const char* method,
          GVariant* params) {
    GError* error = nullptr;
    GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (connection == nullptr) {
        if (error != nullptr) {
            std::cerr << error->message << "\n";
            g_error_free(error);
        }
        return false;
    }
    GVariant* result = g_dbus_connection_call_sync(connection, bus, path, iface, method, params,
                                                   nullptr, G_DBUS_CALL_FLAGS_NONE, 5000,
                                                   nullptr, &error);
    g_object_unref(connection);
    if (result != nullptr) {
        g_variant_unref(result);
    }
    if (error != nullptr) {
        std::cerr << error->message << "\n";
        g_error_free(error);
        return false;
    }
    return true;
}

} // namespace

int main(int argc, char* argv[]) {
    Gio::init();
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-ctl");
    if (argc < 2) {
        return usage();
    }
    const std::string cmd = argv[1];
    if (cmd == "status") {
        desktop::Settings settings;
        std::cout << "wm-selected=" << settings.str("wm-selected") << "\n";
        std::cout << "wm-active=" << settings.str("wm-active") << "\n";
        std::cout << "theme=" << settings.str("theme") << "\n";
        return 0;
    }
    if (cmd == "session" && argc >= 3) {
        const std::string action = argv[2];
        const char* method = nullptr;
        if (action == "logout") method = "Logout";
        else if (action == "reboot") method = "Reboot";
        else if (action == "shutdown") method = "Shutdown";
        else if (action == "suspend") method = "Suspend";
        else if (action == "hibernate") method = "Hibernate";
        else if (action == "lock") method = "Lock";
        if (method == nullptr) return usage();
        return call("org.desktop.Session", "/org/desktop/Session", "org.desktop.Session", method,
                    nullptr)
                   ? 0
                   : 1;
    }
    if (cmd == "panel" && argc >= 3 && std::string(argv[2]) == "toggle-launcher") {
        return call("org.desktop.Panel", "/org/desktop/Panel", "org.desktop.Panel",
                    "ToggleLauncher", nullptr)
                   ? 0
                   : 1;
    }
    if (cmd == "dock" && argc >= 3 && std::string(argv[2]) == "toggle-launcher") {
        return call("org.desktop.Dock", "/org/desktop/Dock", "org.desktop.Dock", "ToggleLauncher",
                    nullptr)
                   ? 0
                   : 1;
    }
    if (cmd == "settings") {
        std::string page = "general";
        for (int i = 2; i < argc; ++i) {
            if (std::string(argv[i]) == "--page" && i + 1 < argc) {
                page = argv[++i];
            }
        }
        return call("org.desktop.Settings", "/org/desktop/Settings", "org.desktop.Settings",
                    "Activate", g_variant_new("(s)", page.c_str()))
                   ? 0
                   : 1;
    }
    if (cmd == "wm") {
        desktop::Settings settings;
        if (argc >= 3 && std::string(argv[2]) == "list") {
            std::cout << "xfwm4\nmuffin\n";
            return 0;
        }
        if (argc >= 3 && std::string(argv[2]) == "active") {
            std::cout << settings.str("wm-active") << "\n";
            return 0;
        }
        if (argc >= 4 && std::string(argv[2]) == "select") {
            std::string wm = argv[3];
            if (wm != "xfwm4" && wm != "muffin") return usage();
            settings.set_str("wm-selected", wm);
            std::cout << "El cambio de gestor de ventanas se aplicará la próxima vez que inicies sesión.\n";
            return 0;
        }
        return usage();
    }
    if (cmd == "notify" && argc >= 3) {
        const char* summary = argv[2];
        const char* body = argc >= 4 ? argv[3] : "";
        GError* error = nullptr;
        GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
        if (connection == nullptr) {
            if (error) { std::cerr << error->message << "\n"; g_error_free(error); }
            return 1;
        }
        GVariantBuilder actions;
        g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
        GVariantBuilder hints;
        g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
        GVariant* result = g_dbus_connection_call_sync(
            connection, "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
            "org.freedesktop.Notifications", "Notify",
            g_variant_new("(susssasa{sv}i)", "desktop-ctl", 0u, "", summary, body, &actions,
                          &hints, -1),
            G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
        g_object_unref(connection);
        if (result) g_variant_unref(result);
        if (error) { std::cerr << error->message << "\n"; g_error_free(error); return 1; }
        return 0;
    }
    return usage();
}
