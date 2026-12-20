#include "session.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"

#include <gtkmm/application.h>

int main(int argc, char* argv[]) {
    desktop::paths::prepare_environment();
    desktop::log::init("desktop-session");
    desktop::paths::ensure_user_dirs();

    auto app = Gtk::Application::create(argc, argv, "org.desktop.Session",
                                        Gio::APPLICATION_FLAGS_NONE);
    if (!app) {
        desktop::log::error("No se pudo crear la aplicación de sesión");
        return 1;
    }

    desktop::session::Session session;
    app->signal_activate().connect([&]() { session.start(app); });
    const int result = app->run();
    session.stop();
    return result;
}
