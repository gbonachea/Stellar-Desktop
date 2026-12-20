#include "shell.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-shell");
    desktop::paths::ensure_user_dirs();
    auto app = Gtk::Application::create(argc, argv, "org.desktop.Shell",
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
    desktop::shell::DesktopShell shell;
    app->signal_activate().connect([&]() {
        // The desktop surface can legitimately have zero visible windows while a
        // monitor is being re-created; hold the application so GtkApplication does
        // not quit between rebuilds.
        app->hold();
        shell.present();
    });
    const int result = app->run();
    app->release();
    return result;
}
