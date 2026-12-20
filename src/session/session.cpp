#include "session.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/xdg.hpp"
#include "platform/x11/x11.hpp"
#include "wm/wm_backend.hpp"

#include <gdk/gdkx.h>
#include <gdkmm/display.h>
#include <gio/gio.h>
#include <glib-unix.h>
#include <glibmm/fileutils.h>
#include <glibmm/miscutils.h>
#include <gtkmm/messagedialog.h>
#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <xfconf/xfconf.h>

#include <algorithm>
#include <cctype>
#include <csignal>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <sys/wait.h>
#include <unistd.h>
#include <vector>

namespace desktop::session {

namespace {

void apply_xfwm_theme(const Settings& settings) {
    std::string theme = settings.str("xfwm4-theme");
    if (theme.empty()) {
        theme = settings.str("theme") == "light" ? "Greybird" : "Greybird-dark";
        if (!Glib::file_test("/usr/share/themes/" + theme + "/xfwm4/themerc",
                             Glib::FILE_TEST_IS_REGULAR)) return;
    }
    GError* error = nullptr;
    if (!xfconf_init(&error)) {
        log::warning(error->message);
        g_clear_error(&error);
        return;
    }
    auto* channel = xfconf_channel_new("xfwm4");
    if (!xfconf_channel_set_string(channel, "/general/theme", theme.c_str())) {
        log::warning("No se pudo aplicar el tema de Xfwm4: " + theme);
    }
    g_object_unref(channel);
    xfconf_shutdown();
}

constexpr const char* kSessionXml =
    "<node>"
    "  <interface name='org.desktop.Session'>"
    "    <method name='Lock'/>"
    "    <method name='Logout'/>"
    "    <method name='Suspend'/>"
    "    <method name='Hibernate'/>"
    "    <method name='Reboot'/>"
    "    <method name='Shutdown'/>"
    "    <method name='GetState'>"
    "      <arg type='s' direction='out'/>"
    "      <arg type='s' direction='out'/>"
    "    </method>"
    "  </interface>"
    "</node>";

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

bool is_executable(const std::string& path) {
    return !path.empty() && Glib::file_test(path, Glib::FILE_TEST_IS_EXECUTABLE);
}

std::string resolve_executable(const std::string& candidate) {
    if (candidate.find('/') != std::string::npos) {
        return is_executable(candidate) ? candidate : std::string();
    }
    gchar* found = g_find_program_in_path(candidate.c_str());
    if (found == nullptr) {
        return {};
    }
    std::string path(found);
    g_free(found);
    return path;
}

std::vector<std::string> shell_argv(const std::string& command, bool& ok) {
    ok = false;
    gchar** argv = nullptr;
    gint argc = 0;
    GError* error = nullptr;
    if (!g_shell_parse_argv(command.c_str(), &argc, &argv, &error)) {
        if (error != nullptr) {
            g_error_free(error);
        }
        return {};
    }
    std::vector<std::string> result;
    result.reserve(static_cast<std::size_t>(argc));
    for (gint i = 0; i < argc; ++i) {
        result.emplace_back(argv[i]);
    }
    g_strfreev(argv);
    ok = !result.empty();
    return result;
}

/// Removes the desktop-entry field codes from one Exec token.
std::string strip_field_codes(const std::string& token) {
    std::string result;
    result.reserve(token.size());
    for (std::size_t index = 0; index < token.size(); ++index) {
        const char current = token[index];
        if (current != '%' || index + 1 >= token.size()) {
            result.push_back(current);
            continue;
        }
        const char code = token[++index];
        switch (code) {
        case '%':
            result.push_back('%');
            break;
        case 'f':
        case 'F':
        case 'u':
        case 'U':
        case 'i':
        case 'c':
        case 'k':
        case 'd':
        case 'D':
        case 'n':
        case 'N':
        case 'v':
        case 'm':
            break;
        default:
            result.push_back(code);
            break;
        }
    }
    return result;
}

std::string key_string(GKeyFile* file, const char* key) {
    gchar* value = g_key_file_get_string(file, "Desktop Entry", key, nullptr);
    if (value == nullptr) {
        return {};
    }
    std::string result(value);
    g_free(value);
    return result;
}

bool key_boolean(GKeyFile* file, const char* key, bool fallback) {
    GError* error = nullptr;
    const gboolean value = g_key_file_get_boolean(file, "Desktop Entry", key, &error);
    if (error != nullptr) {
        g_error_free(error);
        return fallback;
    }
    return value != FALSE;
}

bool list_contains(const std::string& list, const std::string& item) {
    if (list.empty()) {
        return false;
    }
    gchar** parts = g_strsplit(list.c_str(), ";", -1);
    bool found = false;
    for (gint index = 0; parts[index] != nullptr && !found; ++index) {
        if (g_strcmp0(parts[index], item.c_str()) == 0) {
            found = true;
        }
    }
    g_strfreev(parts);
    return found;
}

bool shown_in_stellar(const std::string& only_show_in, const std::string& not_show_in) {
    if (list_contains(not_show_in, "Stellar") || list_contains(not_show_in, "stellar")) {
        return false;
    }
    if (only_show_in.empty()) {
        return true;
    }
    return list_contains(only_show_in, "Stellar") || list_contains(only_show_in, "stellar");
}

std::vector<std::string> autostart_directories() {
    std::vector<std::string> directories;
    directories.push_back(Glib::build_filename(Glib::get_user_config_dir(), "autostart"));
    const char* configured = g_getenv("XDG_CONFIG_DIRS");
    const std::string dirs = configured != nullptr && *configured != '\0' ? configured : "/etc/xdg";
    std::istringstream stream(dirs);
    std::string entry;
    while (std::getline(stream, entry, ':')) {
        if (!entry.empty()) {
            directories.push_back(Glib::build_filename(entry, "autostart"));
        }
    }
    return directories;
}

std::vector<std::string> read_directory_names(const std::string& path) {
    std::vector<std::string> names;
    try {
        for (const std::string& name : Glib::Dir(path)) {
            names.push_back(name);
        }
    } catch (const Glib::Error&) {
        return names;
    }
    std::sort(names.begin(), names.end());
    return names;
}

unsigned long supporting_wm_window() {
    GdkDisplay* display = gdk_display_get_default();
    if (display == nullptr) {
        return 0;
    }
    Display* dpy = GDK_DISPLAY_XDISPLAY(display);
    if (dpy == nullptr) {
        return 0;
    }
    const Atom check = XInternAtom(dpy, "_NET_SUPPORTING_WM_CHECK", False);
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, DefaultRootWindow(dpy), check, 0, 1, False, XA_WINDOW, &type,
                           &format, &count, &remaining, &data) != Success ||
        data == nullptr || count == 0) {
        if (data != nullptr) {
            XFree(data);
        }
        return 0;
    }
    const unsigned long window = *reinterpret_cast<unsigned long*>(data);
    XFree(data);
    return window;
}

long wm_window_pid(unsigned long window) {
    GdkDisplay* display = gdk_display_get_default();
    if (display == nullptr || window == 0) {
        return 0;
    }
    Display* dpy = GDK_DISPLAY_XDISPLAY(display);
    if (dpy == nullptr) {
        return 0;
    }
    const Atom atom = XInternAtom(dpy, "_NET_WM_PID", False);
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, window, atom, 0, 1, False, XA_CARDINAL, &type, &format, &count,
                           &remaining, &data) != Success ||
        data == nullptr || count == 0) {
        if (data != nullptr) {
            XFree(data);
        }
        return 0;
    }
    const long pid = *reinterpret_cast<long*>(data);
    XFree(data);
    return pid;
}

} // namespace

Session::Session() = default;

Session::~Session() {
    stop();
}

void Session::start(const Glib::RefPtr<Gtk::Application>& app) {
    app_ = app;
    if (app_) {
        app_->hold();
    }
    log::info("Iniciando Stellar Desktop");

    if (g_getenv("DISPLAY") == nullptr || !Gdk::Display::get_default()) {
        log::error("No hay una conexión X11 disponible; la sesión no puede iniciarse");
        if (app_) {
            app_->quit();
        }
        return;
    }

    apply_environment();
    if (!connect_bus()) {
        log::warning("La sesión continúa sin bus D-Bus de sesión; las llamadas entre "
                     "componentes no estarán disponibles");
    } else {
        register_dbus();
        export_activation_environment();
    }

    Theme::apply(settings_);
    settings_.signal_changed().connect([this](const Glib::ustring& key) {
        if ((key == "theme" || key == "xfwm4-theme") && active_wm_ == "xfwm4") {
            apply_xfwm_theme(settings_);
        }
    });

    selected_wm_ = settings_.str("wm-selected");
    if (const auto edition = Glib::getenv("STELLAR_SESSION_WM");
        edition == "xfwm4" || edition == "muffin") {
        selected_wm_ = edition;
        packaged_wm_ = true;
    }
    if (selected_wm_ != "xfwm4" && selected_wm_ != "muffin") {
        selected_wm_ = "xfwm4";
    }

    wm::WindowManagerInfo info = wm::detect_backend(selected_wm_);
    if (!packaged_wm_ && (!info.installed || info.compatibility == "incompatible")) {
        auto alternative = wm::detect_backend(selected_wm_ == "muffin" ? "xfwm4" : "muffin");
        if (alternative.installed) {
            log::warning("No se puede usar " + info.name + " como primera opción; se inicia " +
                         alternative.name);
            selected_wm_ = alternative.id;
            info = std::move(alternative);
        }
    }
    if (!info.installed) {
        fatal_wm(packaged_wm_ ? "Falta el gestor requerido por esta edición: " + info.name
                              : "No hay un gestor de ventanas instalado. Instala xfwm4 o muffin.");
        return;
    }

    startup_phase_ = true;
    std::string error;
    bool acquired = launch_wm(selected_wm_, error);
    if (acquired) {
        acquired = wait_wm_acquisition(10000, error);
    }
    if (shutting_down_) {
        log::debug("El cierre de sesión se solicitó durante el inicio; se detiene la secuencia");
        return;
    }

    if (!acquired) {
        log::error("El gestor " + selected_wm_ + " no adquirió la gestión de ventanas: " + error);
        if (selected_wm_ == "muffin") {
            settings_.set_str("wm-muffin-compatibility", "incompatible");
            if (packaged_wm_) {
                fatal_wm("Muffin no pudo gestionar esta sesión X11: " + error);
                return;
            }
            std::string cleanup_error;
            cleanup_wm(cleanup_error);
            if (!wait_no_wm(2000)) {
                fatal_wm("Muffin falló y otro gestor de ventanas sigue activo. No se iniciará "
                         "un segundo gestor.");
                return;
            }
            if (!wm::detect_backend("xfwm4").installed) {
                fatal_wm("Muffin no pudo gestionar esta sesión X11: " + error +
                         "\nXfwm4 no está instalado como alternativa.");
                return;
            }
            selected_wm_ = "xfwm4";
            std::string fallback_error;
            bool fallback = launch_wm(selected_wm_, fallback_error);
            if (fallback) {
                fallback = wait_wm_acquisition(10000, fallback_error);
            }
            if (!fallback) {
                fatal_wm("Muffin falló durante el inicio y Xfwm4 tampoco pudo adquirir la "
                         "gestión de ventanas: " +
                         fallback_error);
                return;
            }
            set_active_wm("xfwm4");
            send_notification("Gestor de ventanas",
                              "Muffin no pudo iniciarse. Se ha activado Xfwm4 como "
                              "recuperación para esta sesión.");
        } else {
            fatal_wm("Xfwm4 no pudo adquirir la gestión de ventanas: " + error);
            return;
        }
    } else {
        set_active_wm(selected_wm_);
    }

    if (shutting_down_) {
        log::debug("El cierre de sesión se solicitó durante el inicio; no se cargan componentes");
        return;
    }

    startup_phase_ = false;
    log::info("Gestor de ventanas activo: " + active_wm_);
    log::info(std::string("Compositor ") +
              (x11::compositor_active() ? "activo" : "inactivo"));

    start_components();
    if (!shutting_down_) {
        start_autostart();
    }
    if (!shutting_down_) {
        log::info("Sesión preparada");
    }
}

void Session::apply_environment() {
    g_setenv("XDG_CURRENT_DESKTOP", "Stellar", TRUE);
    g_setenv("XDG_SESSION_DESKTOP", "stellar", TRUE);
    g_setenv("DESKTOP_SESSION", "stellar", TRUE);
    if (g_getenv("XDG_SESSION_TYPE") == nullptr) {
        g_setenv("XDG_SESSION_TYPE", "x11", FALSE);
    }
    g_setenv("GDK_BACKEND", "x11", TRUE);
    const std::string language = settings_.str("language");
    if (!language.empty()) {
        g_setenv("LANG", language.c_str(), TRUE);
        g_setenv("LANGUAGE", language.c_str(), TRUE);
    }
    const char* runtime = g_getenv("XDG_RUNTIME_DIR");
    if (runtime == nullptr || *runtime == '\0') {
        log::warning("XDG_RUNTIME_DIR no está definido; algunos servicios pueden no funcionar");
    }
}

bool Session::connect_bus() {
    if (app_) {
        bus_ = app_->get_dbus_connection();
    }
    if (!bus_) {
        GError* error = nullptr;
        GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
        if (connection == nullptr) {
            if (error != nullptr) {
                log::warning("No se pudo conectar al bus de sesión: " +
                             std::string(error->message));
                g_error_free(error);
            }
            return false;
        }
        bus_ = Glib::wrap(connection, true);
    }
    return static_cast<bool>(bus_);
}

void Session::register_dbus() {
    static GDBusNodeInfo* node = []() {
        GError* error = nullptr;
        GDBusNodeInfo* info = g_dbus_node_info_new_for_xml(kSessionXml, &error);
        if (error != nullptr) {
            log::error("XML D-Bus de la sesión inválido: " + std::string(error->message));
            g_error_free(error);
        }
        return info;
    }();
    if (node == nullptr || node->interfaces == nullptr || node->interfaces[0] == nullptr) {
        return;
    }
    static const GDBusInterfaceVTable vtable = {&Session::dbus_method_call, nullptr, nullptr,
                                                {nullptr}};
    GError* error = nullptr;
    dbus_registration_ = g_dbus_connection_register_object(
        bus_->gobj(), "/org/desktop/Session", node->interfaces[0], &vtable, this, nullptr, &error);
    if (error != nullptr) {
        log::warning("No se pudo registrar org.desktop.Session: " +
                     std::string(error->message));
        g_error_free(error);
    }
}

void Session::export_activation_environment() {
    std::string program = resolve_executable("dbus-update-activation-environment");
    if (program.empty()) {
        return;
    }
    std::vector<std::string> argv{program};
    for (const char* name :
         {"DESKTOP_SESSION", "XDG_CURRENT_DESKTOP", "XDG_SESSION_DESKTOP", "XDG_SESSION_TYPE",
          "DISPLAY", "XAUTHORITY", "XDG_RUNTIME_DIR", "XDG_DATA_DIRS", "GSETTINGS_SCHEMA_DIR",
          "DESKTOP_RESOURCE_DIR", "LANG", "LANGUAGE"}) {
        argv.emplace_back(name);
    }
    std::vector<gchar*> raw;
    raw.reserve(argv.size() + 1);
    for (const std::string& argument : argv) {
        raw.push_back(const_cast<gchar*>(argument.c_str()));
    }
    raw.push_back(nullptr);
    GError* error = nullptr;
    gint status = 0;
    const gboolean ok = g_spawn_sync(nullptr, raw.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr,
                                     nullptr, nullptr, nullptr, &status, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    if (!ok) {
        log::debug("dbus-update-activation-environment no pudo ejecutarse");
    }
}

pid_t Session::spawn_child(const std::vector<std::string>& argv, const std::string& key,
                           const std::string& label, bool is_wm, bool restartable,
                           int restarts) {
    if (argv.empty()) {
        return -1;
    }
    std::vector<gchar*> raw;
    raw.reserve(argv.size() + 1);
    for (const std::string& argument : argv) {
        raw.push_back(const_cast<gchar*>(argument.c_str()));
    }
    raw.push_back(nullptr);
    GError* error = nullptr;
    GPid pid = 0;
    const gboolean ok = g_spawn_async(
        nullptr, raw.data(), nullptr,
        static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_DO_NOT_REAP_CHILD), nullptr,
        nullptr, &pid, &error);
    if (error != nullptr) {
        log::error("No se pudo iniciar " + label + ": " + std::string(error->message));
        g_error_free(error);
        return -1;
    }
    if (!ok || pid <= 0) {
        log::error("No se pudo iniciar " + label);
        return -1;
    }

    Child child;
    child.key = key;
    child.label = label;
    child.argv = argv;
    child.pid = static_cast<pid_t>(pid);
    child.is_wm = is_wm;
    child.restartable = restartable;
    child.restarts = restarts;
    children_.push_back(child);
    g_child_watch_add(pid, &Session::on_child_exit, this);
    log::debug("Proceso iniciado: " + label + " (PID " + std::to_string(pid) + ")");
    return child.pid;
}

void Session::on_child_exit(GPid pid, gint status, gpointer data) {
    auto* self = static_cast<Session*>(data);
    if (self != nullptr) {
        self->child_exited(static_cast<pid_t>(pid), static_cast<int>(status));
    }
    g_spawn_close_pid(pid);
}

void Session::child_exited(pid_t pid, int status) {
    auto found = std::find_if(children_.begin(), children_.end(),
                              [pid](const Child& child) { return child.pid == pid; });
    if (found == children_.end()) {
        return;
    }
    Child child = *found;
    children_.erase(found);

    const int code = WIFEXITED(status) ? WEXITSTATUS(status) : -1;
    log::debug(child.label + " terminó (estado " + std::to_string(code) + ")");

    if (child.key == "screen-lock" && !shutting_down_ && code != 0) {
        log::warning("El bloqueador terminó con error; la sesión podría no estar bloqueada.");
        send_notification("Error al bloquear la sesión",
                          "El bloqueador terminó con error. La sesión podría no estar protegida.");
    }

    if (child.is_wm) {
        if (pid == wm_pid_) {
            wm_pid_ = -1;
            wm_exited_ = true;
            wm_exit_status_ = status;
        }
        if (!shutting_down_ && !startup_phase_) {
            schedule_wm_recovery();
        }
        return;
    }

    if (shutting_down_ || !child.restartable) {
        return;
    }

    const std::string name = bus_name_for_key(child.key);
    if (!name.empty() && name_owned(name)) {
        log::debug("Otra instancia mantiene " + name + "; no se reinicia " + child.label);
        return;
    }
    if (child.restarts >= 2) {
        log::error(child.label + " falló repetidamente; se deja de supervisar");
        return;
    }
    schedule_restart(child);
}

void Session::schedule_restart(const Child& child) {
    Glib::signal_timeout().connect(
        [this, child]() {
            if (shutting_down_) {
                return false;
            }
            const std::string name = bus_name_for_key(child.key);
            if (!name.empty() && name_owned(name)) {
                return false;
            }
            spawn_child(child.argv, child.key, child.label, false, child.restartable,
                        child.restarts + 1);
            return false;
        },
        900);
}

std::string Session::bus_name_for_key(const std::string& key) const {
    if (key == "notifications") {
        return "org.freedesktop.Notifications";
    }
    if (key == "shell") {
        return "org.desktop.Shell";
    }
    if (key == "panel") {
        return "org.desktop.Panel";
    }
    if (key == "dock") {
        return "org.desktop.Dock";
    }
    return {};
}

bool Session::name_owned(const std::string& name) const {
    if (!bus_ || name.empty()) {
        return false;
    }
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        bus_->gobj(), "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "NameHasOwner", g_variant_new("(s)", name.c_str()), G_VARIANT_TYPE("(b)"),
        G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &error);
    bool owned = false;
    if (reply != nullptr) {
        gboolean value = FALSE;
        g_variant_get(reply, "(b)", &value);
        owned = value != FALSE;
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        g_error_free(error);
    }
    return owned;
}

bool Session::wait_for_name(const std::string& name, int timeout_ms) {
    if (name.empty() || name_owned(name)) {
        return true;
    }
    const gint64 deadline = g_get_monotonic_time() + static_cast<gint64>(timeout_ms) * 1000;
    while (g_get_monotonic_time() < deadline) {
        if (shutting_down_) {
            return false;
        }
        pump(50);
        if (name_owned(name)) {
            return true;
        }
    }
    return false;
}

void Session::pump(int milliseconds) {
    const gint64 deadline = g_get_monotonic_time() + static_cast<gint64>(milliseconds) * 1000;
    do {
        g_main_context_iteration(nullptr, FALSE);
        g_usleep(20 * 1000);
    } while (g_get_monotonic_time() < deadline);
}

bool Session::launch_wm(const std::string& id, std::string& error) {
    const std::string binary = id == "muffin" ? "muffin" : "xfwm4";
    const std::string resolved = resolve_executable(binary);
    if (resolved.empty()) {
        error = "El ejecutable " + binary + " no está instalado";
        return false;
    }
    if (id == "xfwm4") apply_xfwm_theme(settings_);
    if (x11::wm_running()) {
        log::warning("Ya había un gestor de ventanas activo; se solicita la sustitución");
    }
    wm_exited_ = false;
    wm_exit_status_ = 0;
    wm_acquired_ = false;
    ++wm_attempts_;
    const std::string label = id == "muffin" ? "Muffin" : "Xfwm4";
    wm_pid_ = spawn_child({resolved, "--replace"}, "wm", label, true, false);
    if (wm_pid_ <= 0) {
        error = "No se pudo iniciar " + binary;
        return false;
    }
    log::info("Iniciando " + label);
    return true;
}

bool Session::wait_wm_acquisition(int timeout_ms, std::string& error) {
    const gint64 deadline = g_get_monotonic_time() + static_cast<gint64>(timeout_ms) * 1000;
    while (g_get_monotonic_time() < deadline) {
        if (shutting_down_) {
            error = "la sesión se está cerrando";
            return false;
        }
        pump(50);
        if (shutting_down_) {
            error = "la sesión se está cerrando";
            return false;
        }
        if (wm_exited_) {
            const int code = WIFEXITED(wm_exit_status_) ? WEXITSTATUS(wm_exit_status_) : -1;
            error = "el proceso terminó con estado " + std::to_string(code);
            return false;
        }
        if (acquired_by(wm_pid_, selected_wm_)) {
            return true;
        }
    }
    if (wm_exited_) {
        error = "el proceso terminó antes de adquirir la gestión de ventanas";
    } else {
        error = "se agotó el tiempo de espera para _NET_SUPPORTING_WM_CHECK";
    }
    return false;
}

bool Session::acquired_by(pid_t pid, const std::string& id) const {
    if (!x11::wm_running()) {
        return false;
    }
    const unsigned long window = supporting_wm_window();
    if (window != 0 && pid > 0) {
        const long wm_pid = wm_window_pid(window);
        if (wm_pid > 0 && wm_pid == pid) {
            return true;
        }
    }
    const std::string name = lower(x11::wm_name());
    const std::string wanted = id == "muffin" ? "muffin" : "xfwm4";
    return name.find(wanted) != std::string::npos;
}

bool Session::cleanup_wm(std::string& error) {
    if (wm_pid_ > 0) {
        log::warning("Deteniendo el gestor de ventanas fallido (PID " +
                     std::to_string(wm_pid_) + ")");
        kill(wm_pid_, SIGTERM);
        const gint64 deadline = g_get_monotonic_time() + 1500 * 1000;
        while (g_get_monotonic_time() < deadline && kill(wm_pid_, 0) == 0) {
            pump(50);
        }
        if (kill(wm_pid_, 0) == 0) {
            kill(wm_pid_, SIGKILL);
            pump(150);
        }
        wm_pid_ = -1;
    }
    wm_acquired_ = false;
    if (!wait_no_wm(2000)) {
        error = "sigue existiendo un gestor de ventanas activo";
        return false;
    }
    return true;
}

bool Session::wait_no_wm(int timeout_ms) {
    const gint64 deadline = g_get_monotonic_time() + static_cast<gint64>(timeout_ms) * 1000;
    while (g_get_monotonic_time() < deadline) {
        pump(50);
        if (!x11::wm_running()) {
            return true;
        }
    }
    return !x11::wm_running();
}

void Session::set_active_wm(const std::string& id) {
    active_wm_ = id;
    wm_acquired_ = true;
    settings_.set_str("wm-active", id);
    if (id == "muffin") {
        settings_.set_str("wm-muffin-compatibility", "compatible");
    }
}

void Session::schedule_wm_recovery() {
    if (recovering_ || shutting_down_ || fatal_) {
        return;
    }
    recovering_ = true;
    Glib::signal_idle().connect_once([this]() { recover_wm(); });
}

void Session::recover_wm() {
    recovering_ = true;
    const std::string failed = active_wm_.empty() ? selected_wm_ : active_wm_;
    log::error("El gestor de ventanas " + failed + " terminó inesperadamente");
    settings_.set_str("wm-active", "");
    active_wm_.clear();
    wm_acquired_ = false;

    bool recovered = false;
    if (failed == "muffin") {
        settings_.set_str("wm-muffin-compatibility", "incompatible");
        if (packaged_wm_) {
            recovering_ = false;
            fatal_wm("Muffin terminó inesperadamente. La sesión se cerrará.");
            return;
        }
        std::string cleanup_error;
        if (!cleanup_wm(cleanup_error) || !wait_no_wm(2000)) {
            recovering_ = false;
            fatal_wm("Muffin falló y otro gestor de ventanas sigue activo. La sesión no puede "
                     "continuar sin un único gestor verificado.");
            return;
        }
        selected_wm_ = "xfwm4";
        std::string error;
        bool started = launch_wm("xfwm4", error);
        if (started) {
            started = wait_wm_acquisition(10000, error);
        }
        if (started) {
            set_active_wm("xfwm4");
            send_notification("Gestor de ventanas",
                              "Muffin falló durante la sesión. Se ha activado Xfwm4 como "
                              "recuperación.");
            recovered = true;
        } else {
            recovering_ = false;
            fatal_wm("Muffin falló y Xfwm4 no pudo iniciarse: " + error);
            return;
        }
    } else {
        // Xfwm4 only gets one bounded restart before the session is ended.
        std::string cleanup_error;
        cleanup_wm(cleanup_error);
        if (wm_attempts_ < 2 && wait_no_wm(2000)) {
            std::string error;
            bool started = launch_wm("xfwm4", error);
            if (started) {
                started = wait_wm_acquisition(10000, error);
            }
            if (started) {
                set_active_wm("xfwm4");
                send_notification("Gestor de ventanas",
                                  "Xfwm4 se reinició tras una finalización inesperada.");
                recovered = true;
            }
        }
        if (!recovered) {
            recovering_ = false;
            fatal_wm("Xfwm4 terminó inesperadamente y no pudo recuperarse. La sesión se cerrará "
                     "de forma ordenada.");
            return;
        }
    }
    recovering_ = false;
}

void Session::fatal_wm(const std::string& message) {
    if (fatal_) {
        return;
    }
    fatal_ = true;
    log::error(message);
    if (app_) {
        Gtk::MessageDialog dialog("Gestor de ventanas", false, Gtk::MESSAGE_ERROR,
                                  Gtk::BUTTONS_CLOSE, true);
        dialog.set_secondary_text(message + "\n\nLa sesión se cerrará.");
        dialog.run();
    }
    request_shutdown();
}

void Session::start_components() {
    log::info("Los servicios del escritorio se cargan dentro de la shell y el panel");

    const std::vector<std::string> polkit_candidates = {
        "/usr/lib/polkit-gnome/polkit-gnome-authentication-agent-1",
        "/usr/lib/x86_64-linux-gnu/polkit-gnome/polkit-gnome-authentication-agent-1",
        "/usr/libexec/polkit-gnome-authentication-agent-1",
        "/usr/lib/mate-polkit/polkit-mate-authentication-agent-1",
        "/usr/lib/x86_64-linux-gnu/polkit-mate-authentication-agent-1",
        "/usr/lib/policykit-1-gnome/polkit-gnome-authentication-agent-1",
        "/usr/lib/xfce-polkit/xfce-polkit",
        "/usr/bin/xfce-polkit",
        "/usr/bin/lxpolkit",
        "polkit-gnome-authentication-agent-1",
        "polkit-mate-authentication-agent-1",
        "xfce-polkit",
        "lxpolkit",
    };
    for (const std::string& candidate : polkit_candidates) {
        const std::string resolved = resolve_executable(candidate);
        if (!resolved.empty()) {
            spawn_child({resolved}, "polkit", "Agente PolicyKit", false, false);
            log::info("Agente PolicyKit iniciado: " + resolved);
            break;
        }
    }

    struct Component {
        const char* key;
        const char* label;
        const char* binary;
        const char* bus_name;
    };
    const Component components[] = {
        {"notifications", "Servidor de notificaciones", "stellar-notifications",
         "org.freedesktop.Notifications"},
        {"shell", "Escritorio", "stellar-shell", "org.desktop.Shell"},
        {"panel", "Panel", "stellar-panel", "org.desktop.Panel"},
        {"dock", "Dock", "stellar-dock", "org.desktop.Dock"},
    };
    for (const Component& component : components) {
        if (shutting_down_) {
            return;
        }
        if (name_owned(component.bus_name)) {
            log::info(std::string(component.label) +
                      " ya está activo; no se inicia una segunda instancia");
            continue;
        }
        const std::string resolved = resolve_executable(component.binary);
        if (resolved.empty()) {
            log::error("No se encontró el ejecutable " + std::string(component.binary));
            continue;
        }
        spawn_child({resolved}, component.key, component.label, false, true);
        if (!wait_for_name(component.bus_name, 6000)) {
            log::warning(std::string(component.label) +
                         " no anunció su nombre D-Bus durante el inicio");
        }
    }
}

void Session::start_autostart() {
    if (!settings_.boolean("session-autostart")) {
        return;
    }
    std::set<std::string> seen;
    for (const std::string& directory : autostart_directories()) {
        if (!Glib::file_test(directory, Glib::FILE_TEST_IS_DIR)) {
            continue;
        }
        for (const std::string& name : read_directory_names(directory)) {
            if (name.size() < 9 || name.compare(name.size() - 8, 8, ".desktop") != 0) {
                continue;
            }
            if (!seen.insert(name).second) {
                continue;
            }
            const std::string path = Glib::build_filename(directory, name);
            GKeyFile* file = g_key_file_new();
            GError* error = nullptr;
            if (!g_key_file_load_from_file(file, path.c_str(), G_KEY_FILE_NONE, &error)) {
                if (error != nullptr) {
                    g_error_free(error);
                }
                g_key_file_free(file);
                continue;
            }
            const std::string type = key_string(file, "Type");
            const std::string exec = key_string(file, "Exec");
            const std::string try_exec = key_string(file, "TryExec");
            const std::string only_show_in = key_string(file, "OnlyShowIn");
            const std::string not_show_in = key_string(file, "NotShowIn");
            const bool hidden = key_boolean(file, "Hidden", false);
            const bool enabled = key_boolean(file, "X-GNOME-Autostart-enabled", true);
            g_key_file_free(file);

            if (hidden || !enabled || type != "Application" || exec.empty()) {
                continue;
            }
            if (!shown_in_stellar(only_show_in, not_show_in)) {
                continue;
            }
            if (!try_exec.empty() && resolve_executable(try_exec).empty()) {
                log::debug("Inicio automático omitido por TryExec: " + name);
                continue;
            }
            bool parsed = false;
            std::vector<std::string> argv = shell_argv(exec, parsed);
            if (!parsed) {
                log::warning("La entrada de inicio automático " + name + " tiene un Exec inválido");
                continue;
            }
            std::vector<std::string> cleaned;
            for (const std::string& token : argv) {
                const std::string value = strip_field_codes(token);
                if (!value.empty()) {
                    cleaned.push_back(value);
                }
            }
            if (cleaned.empty()) {
                continue;
            }
            spawn_child(cleaned, "autostart:" + name, "Inicio automático: " + name, false, false);
        }
    }
}

bool Session::lock_screen(std::string& error) {
    const std::string configured = settings_.str("session-lock-command");
    if (!configured.empty()) {
        bool parsed = false;
        std::vector<std::string> argv = shell_argv(configured, parsed);
        if (!parsed) {
            error = "El comando de bloqueo configurado no se puede interpretar";
            return false;
        }
        std::vector<gchar*> raw;
        for (const std::string& argument : argv) {
            raw.push_back(const_cast<gchar*>(argument.c_str()));
        }
        raw.push_back(nullptr);
        GError* spawn_error = nullptr;
        GPid pid = 0;
        const gboolean ok = g_spawn_async(nullptr, raw.data(), nullptr, G_SPAWN_SEARCH_PATH,
                                          nullptr, nullptr, &pid, &spawn_error);
        if (spawn_error != nullptr) {
            error = spawn_error->message;
            g_error_free(spawn_error);
            return false;
        }
        if (!ok) {
            error = "No se pudo ejecutar el comando de bloqueo";
            return false;
        }
        log::info("Bloqueo de pantalla solicitado");
        return true;
    }

    for (const auto& child : children_) {
        if (child.key == "screen-lock" && child.pid > 0) return true;
    }
    const auto binary = resolve_executable("xsecurelock");
    if (binary.empty()) {
        error = "XSecureLock no está instalado. Instala el paquete xsecurelock.";
        return false;
    }
    if (spawn_child({binary}, "screen-lock", "Bloqueador de pantalla", false, false) <= 0) {
        error = "No se pudo iniciar XSecureLock; la sesión no está bloqueada.";
        return false;
    }
    log::info("Se solicitó el bloqueo de pantalla a XSecureLock");
    return true;
}

bool Session::power_action(const std::string& method, std::string& error) {
    GError* bus_error = nullptr;
    GDBusConnection* system = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &bus_error);
    if (system == nullptr) {
        error = bus_error != nullptr ? bus_error->message : "Bus del sistema no disponible";
        if (bus_error != nullptr) {
            g_error_free(bus_error);
        }
        return false;
    }

    const std::string can_method = "Can" + method;
    GError* error_object = nullptr;
    GVariant* can_reply = g_dbus_connection_call_sync(
        system, "org.freedesktop.login1", "/org/freedesktop/login1",
        "org.freedesktop.login1.Manager", can_method.c_str(), nullptr, G_VARIANT_TYPE("(s)"),
        G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error_object);
    if (error_object != nullptr) {
        error = error_object->message;
        g_error_free(error_object);
        g_object_unref(system);
        return false;
    }
    std::string allowed = "no";
    if (can_reply != nullptr) {
        const gchar* value = nullptr;
        g_variant_get(can_reply, "(&s)", &value);
        if (value != nullptr) {
            allowed = value;
        }
        g_variant_unref(can_reply);
    }
    if (allowed == "na") {
        error = "La operación no está disponible en este sistema";
        g_object_unref(system);
        return false;
    }

    error_object = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        system, "org.freedesktop.login1", "/org/freedesktop/login1",
        "org.freedesktop.login1.Manager", method.c_str(), g_variant_new("(b)", TRUE), nullptr,
        G_DBUS_CALL_FLAGS_NONE, 15000, nullptr, &error_object);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (error_object != nullptr) {
        error = error_object->message;
        g_error_free(error_object);
        g_object_unref(system);
        return false;
    }
    g_object_unref(system);
    return true;
}

void Session::send_notification(const std::string& summary, const std::string& body) {
    if (!bus_) {
        return;
    }
    GVariantBuilder actions;
    g_variant_builder_init(&actions, G_VARIANT_TYPE("as"));
    GVariantBuilder hints;
    g_variant_builder_init(&hints, G_VARIANT_TYPE("a{sv}"));
    GVariant* parameters = g_variant_new("(susssasa{sv}i)", "Stellar Desktop", 0u, "", summary.c_str(),
                                         body.c_str(), &actions, &hints, 6000);
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_sync(
        bus_->gobj(), "org.freedesktop.Notifications", "/org/freedesktop/Notifications",
        "org.freedesktop.Notifications", "Notify", parameters, G_VARIANT_TYPE("(u)"),
        G_DBUS_CALL_FLAGS_NONE, 4000, nullptr, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        log::warning("No se pudo mostrar la notificación de la sesión: " +
                     std::string(error->message));
        g_error_free(error);
    }
}

void Session::dbus_method_call(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                               const gchar* method_name, GVariant*, GDBusMethodInvocation* invocation,
                               gpointer data) {
    auto* self = static_cast<Session*>(data);
    if (self == nullptr) {
        g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                              "Sesión no disponible");
        return;
    }
    const std::string method = method_name != nullptr ? method_name : "";
    if (method == "GetState") {
        g_dbus_method_invocation_return_value(
            invocation, g_variant_new("(ss)", self->active_wm_.c_str(),
                                      self->selected_wm_.c_str()));
        return;
    }
    if (method == "Lock") {
        std::string error;
        if (!self->lock_screen(error)) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "%s", error.c_str());
            return;
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    if (method == "Logout") {
        g_dbus_method_invocation_return_value(invocation, nullptr);
        self->request_shutdown();
        return;
    }
    if (method == "Reboot" || method == "Shutdown" || method == "Suspend" ||
        method == "Hibernate") {
        const std::string logind = method == "Shutdown" ? "PowerOff" : method;
        std::string error;
        if (!self->power_action(logind, error)) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "%s", error.c_str());
            return;
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Método de sesión no soportado");
}

void Session::request_shutdown() {
    if (shutting_down_) {
        return;
    }
    shutting_down_ = true;
    recovering_ = false;
    startup_phase_ = false;
    log::info("Finalizando la sesión de forma ordenada");

    for (Child& child : children_) {
        if (!child.is_wm && child.pid > 0) {
            kill(child.pid, SIGTERM);
        }
    }
    for (Child& child : children_) {
        if (child.is_wm && child.pid > 0) {
            kill(child.pid, SIGTERM);
        }
    }

    Glib::signal_timeout().connect(
        [this]() {
            finalize_shutdown();
            return false;
        },
        1500);
}

void Session::finalize_shutdown() {
    kill_all(SIGKILL);
    if (app_) {
        app_->quit();
    }
}

void Session::kill_all(int signal_number) {
    for (Child& child : children_) {
        if (child.pid > 0 && kill(child.pid, 0) == 0) {
            kill(child.pid, signal_number);
        }
    }
    wm_pid_ = -1;
}

void Session::stop() {
    if (!shutting_down_) {
        shutting_down_ = true;
        kill_all(SIGTERM);
    }
    if (bus_ && dbus_registration_ != 0) {
        g_dbus_connection_unregister_object(bus_->gobj(), dbus_registration_);
        dbus_registration_ = 0;
    }
    bus_.reset();
    children_.clear();
}

} // namespace desktop::session
