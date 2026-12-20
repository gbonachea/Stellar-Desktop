#include "settings.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-settings");
    desktop::paths::ensure_user_dirs();
    std::string page = "general";
    int kept = 1;
    for (int i = 1; i < argc; ++i) {
        std::string arg = argv[i];
        if ((arg == "--page" || arg == "-p") && i + 1 < argc) {
            page = argv[++i];
        } else {
            argv[kept++] = argv[i];
        }
    }
    argc = kept;
    argv[argc] = nullptr;
    auto app = Gtk::Application::create(argc, argv, "org.desktop.Settings",
                                       Gio::APPLICATION_FLAGS_NONE);
    desktop::Settings settings;
    desktop::Theme::apply(settings);
    settings.signal_changed().connect([&settings](const Glib::ustring& key) {
        if (key == "theme" || key == "icon-theme" || key == "accent-color" || key == "font-family" ||
            key == "font-size" || key == "transparency" || key == "panel-opacity" ||
            key == "dock-opacity" || key == "animations") {
            desktop::Theme::apply(settings);
        }
    });
    desktop::settings::SettingsWindow window;
    app->signal_activate().connect([&]() {
        static bool registered = false;
        if (!registered) {
            window.export_dbus(app->get_dbus_connection());
            registered = true;
        }
        window.show_page(page);
        window.present();
    });
    return app->run(window);
}
