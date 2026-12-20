#pragma once

#include "desktop/common/settings.hpp"

#include <giomm/dbusconnection.h>
#include <glib.h>
#include <glibmm/main.h>
#include <glibmm/refptr.h>
#include <gtkmm/application.h>

#include <sys/types.h>

#include <string>
#include <vector>

namespace desktop::session {

/// Owns the lifecycle of one graphical session: verifies the X11 connection,
/// prepares the environment, launches the selected window manager, waits for
/// real EWMH acquisition, supervises every process started by this session,
/// performs the limited Xfwm4 recovery path and ends the session in order.
class Session {
public:
    Session();
    ~Session();

    Session(const Session&) = delete;
    Session& operator=(const Session&) = delete;

    /// Called from Gtk::Application::signal_activate(). Holds the application
    /// while the session is alive and runs the ordered startup sequence.
    void start(const Glib::RefPtr<Gtk::Application>& app);

    /// Final cleanup after the main loop has returned.
    void stop();

private:
    struct Child {
        std::string key;
        std::string label;
        std::vector<std::string> argv;
        pid_t pid{-1};
        bool is_wm{false};
        bool restartable{false};
        int restarts{0};
    };

    void apply_environment();
    bool connect_bus();
    void register_dbus();
    void export_activation_environment();
    void start_components();
    void start_autostart();

    bool launch_wm(const std::string& id, std::string& error);
    bool wait_wm_acquisition(int timeout_ms, std::string& error);
    bool acquired_by(pid_t pid, const std::string& id) const;
    void set_active_wm(const std::string& id);
    void schedule_wm_recovery();
    void recover_wm();
    void fatal_wm(const std::string& message);
    bool cleanup_wm(std::string& error);
    bool wait_no_wm(int timeout_ms);

    pid_t spawn_child(const std::vector<std::string>& argv, const std::string& key,
                      const std::string& label, bool is_wm, bool restartable,
                      int restarts = 0);
    void child_exited(pid_t pid, int status);
    void schedule_restart(const Child& child);
    static void on_child_exit(GPid pid, gint status, gpointer data);

    bool wait_for_name(const std::string& name, int timeout_ms);
    bool name_owned(const std::string& name) const;
    std::string bus_name_for_key(const std::string& key) const;

    bool lock_screen(std::string& error);
    bool power_action(const std::string& method, std::string& error);
    void send_notification(const std::string& summary, const std::string& body);
    void request_shutdown();
    void finalize_shutdown();
    void kill_all(int signal_number);
    void pump(int milliseconds);

    static void dbus_method_call(GDBusConnection* connection, const gchar* sender,
                                 const gchar* object_path, const gchar* interface_name,
                                 const gchar* method_name, GVariant* parameters,
                                 GDBusMethodInvocation* invocation, gpointer data);

    Glib::RefPtr<Gtk::Application> app_;
    Glib::RefPtr<Gio::DBus::Connection> bus_;
    Settings settings_;
    std::vector<Child> children_;

    guint dbus_registration_{0};
    pid_t wm_pid_{-1};
    std::string selected_wm_{"xfwm4"};
    bool packaged_wm_{false};
    std::string active_wm_{};
    bool wm_exited_{false};
    int wm_exit_status_{0};
    bool wm_acquired_{false};
    bool startup_phase_{true};
    bool recovering_{false};
    bool shutting_down_{false};
    bool fatal_{false};
    int wm_attempts_{0};
};

} // namespace desktop::session
