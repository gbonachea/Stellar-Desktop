#include "notifications.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-notifications");
    desktop::paths::ensure_user_dirs();
    auto app = Gtk::Application::create(argc, argv, "org.desktop.NotificationsService",
                                       Gio::APPLICATION_FLAGS_NONE);
    desktop::Settings settings;
    desktop::Theme::apply(settings);
    settings.signal_changed().connect([&settings](const Glib::ustring& key) {
        if (key == "theme" || key == "icon-theme" || key == "accent-color" || key == "font-family" ||
            key == "font-size" || key == "transparency" || key == "animations") {
            desktop::Theme::apply(settings);
        }
    });
    desktop::notifications::NotificationService service;
    if (!service.start()) {
        return 1;
    }
    app->hold();
    return app->run();
}
