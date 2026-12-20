#include "dock.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-dock");
    desktop::paths::ensure_user_dirs();
    auto app = Gtk::Application::create(argc, argv, "org.desktop.Dock",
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
    desktop::dock::DockWindow window;
    app->signal_activate().connect([&]() {
        static bool registered = false;
        if (!registered) {
            window.export_dbus(app->get_dbus_connection());
            registered = true;
        }
        window.present();
    });
    window.signal_delete_event().connect([](GdkEventAny*) { return false; });
    return app->run(window);
}
