#include "launcher.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-launcher");
    desktop::paths::ensure_user_dirs();
    auto app = Gtk::Application::create(argc, argv, "org.desktop.Launcher",
                                       Gio::APPLICATION_NON_UNIQUE);
    desktop::Settings settings;
    desktop::Theme::apply(settings);
    desktop::launcher::LauncherWindow window;
    window.open_menu(72);
    return app->run(window);
}
