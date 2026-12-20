#pragma once

#include <gdkmm/pixbuf.h>
#include <glibmm/refptr.h>
#include <gtkmm/box.h>
#include <gtkmm/label.h>
#include <gtkmm/window.h>

#include "desktop/common/settings.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

namespace desktop::notifications {

/// A single stackable notification surface, anchored below the top panel.
class NotificationToast : public Gtk::Window {
public:
    NotificationToast(guint id, const std::string& app_name, const std::string& icon_name,
                      const std::string& summary, const std::string& body,
                      const std::vector<std::pair<std::string, std::string>>& actions,
                      int timeout_ms);
    ~NotificationToast() override;

    void update(const std::string& summary, const std::string& body,
                const std::vector<std::pair<std::string, std::string>>& actions,
                int timeout_ms, int grouped);
    guint id() const { return id_; }
    int preferred_height() const;

    void dismiss();

    std::function<void(guint reason)> on_close;
    std::function<void(const std::string& action)> on_action;

private:
    void arm_timer(int timeout_ms);

    guint id_{0};
    int timeout_ms_{0};
    sigc::connection timer_;
    Gtk::Box content_{Gtk::ORIENTATION_VERTICAL, 6};
    Gtk::Box header_{Gtk::ORIENTATION_HORIZONTAL, 8};
    Gtk::Box text_{Gtk::ORIENTATION_VERTICAL, 2};
    Gtk::Box actions_{Gtk::ORIENTATION_HORIZONTAL, 6};
    Gtk::Label* title_{nullptr};
    Gtk::Label* body_{nullptr};
    Gtk::Label* app_{nullptr};
    Gtk::Label* badge_{nullptr};
    Gtk::Widget* icon_{nullptr};
};

/// Implements org.freedesktop.Notifications and org.desktop.Notifications on
/// the session bus, keeping an in-memory history for the current session.
class NotificationService {
public:
    NotificationService() = default;
    ~NotificationService();

    /// Acquires org.freedesktop.Notifications and registers the objects.
    /// Returns false when another notification server already owns the name.
    bool start();

    void close_notification(guint id, guint reason);
    void invoke_action(guint id, const std::string& action_key);

private:
    struct HistoryEntry {
        guint id{0};
        std::string app;
        std::string summary;
        std::string body;
        std::string timestamp;
    };

    guint notify(guint replaces_id, const std::string& app, const std::string& icon,
                 const std::string& summary, const std::string& body,
                 const std::vector<std::pair<std::string, std::string>>& actions, int timeout);
    void register_objects();
    void show_toast(guint id, const std::string& app, const std::string& icon,
                    const std::string& summary, const std::string& body,
                    const std::vector<std::pair<std::string, std::string>>& actions,
                    int timeout);
    void relayout();
    void remove_toast(const std::string& app);
    void emit_closed(guint id, guint reason);
    void emit_action(guint id, const std::string& key);
    void append_history(const HistoryEntry& entry);
    void apply_settings();

    static void method_call(GDBusConnection* connection, const gchar* sender,
                            const gchar* object_path, const gchar* interface_name,
                            const gchar* method_name, GVariant* parameters,
                            GDBusMethodInvocation* invocation, gpointer data);

    Settings settings_;
    GDBusConnection* connection_{nullptr};
    guint registration_{0};
    guint history_registration_{0};
    guint next_id_{1};
    std::vector<HistoryEntry> history_;
    std::map<std::string, std::unique_ptr<NotificationToast>> toasts_;
    std::map<std::string, std::vector<guint>> grouped_;
    sigc::connection settings_connection_;
};

} // namespace desktop::notifications
