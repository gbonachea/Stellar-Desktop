#include "notifications.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"
#include "platform/x11/x11.hpp"

#include <gdkmm/screen.h>
#include <gio/gio.h>
#include <giomm/icon.h>
#include <glibmm/main.h>
#include <gtk/gtk.h>
#include <gtkmm/button.h>
#include <gtkmm/icontheme.h>
#include <gtkmm/separatormenuitem.h>

#include <algorithm>
#include <cstdio>
#include <ctime>

namespace desktop::notifications {

namespace {

constexpr const char* kServerName = "Stellar Desktop";
constexpr const char* kServerVersion = "0.1.0";
constexpr const char* kSpecVersion = "1.2";
constexpr int kToastWidth = 340;

constexpr const char* kNotificationsXml =
    "<node>"
    "  <interface name='org.freedesktop.Notifications'>"
    "    <method name='Notify'>"
    "      <arg type='s' direction='in'/>"
    "      <arg type='u' direction='in'/>"
    "      <arg type='s' direction='in'/>"
    "      <arg type='s' direction='in'/>"
    "      <arg type='s' direction='in'/>"
    "      <arg type='as' direction='in'/>"
    "      <arg type='a{sv}' direction='in'/>"
    "      <arg type='i' direction='in'/>"
    "      <arg type='u' direction='out'/>"
    "    </method>"
    "    <method name='CloseNotification'>"
    "      <arg type='u' direction='in'/>"
    "    </method>"
    "    <method name='GetCapabilities'>"
    "      <arg type='as' direction='out'/>"
    "    </method>"
    "    <method name='GetServerInformation'>"
    "      <arg type='s' direction='out'/>"
    "      <arg type='s' direction='out'/>"
    "      <arg type='s' direction='out'/>"
    "      <arg type='s' direction='out'/>"
    "    </method>"
    "    <signal name='NotificationClosed'>"
    "      <arg type='u'/>"
    "      <arg type='u'/>"
    "    </signal>"
    "    <signal name='ActionInvoked'>"
    "      <arg type='u'/>"
    "      <arg type='s'/>"
    "    </signal>"
    "  </interface>"
    "</node>";

constexpr const char* kHistoryXml =
    "<node>"
    "  <interface name='org.desktop.Notifications'>"
    "    <method name='GetHistory'>"
    "      <arg type='a(ssss)' direction='out'/>"
    "    </method>"
    "    <method name='ClearHistory'/>"
    "    <method name='RemoveEntry'>"
    "      <arg type='u' direction='in'/>"
    "    </method>"
    "  </interface>"
    "</node>";

std::string timestamp_now() {
    GDateTime* now = g_date_time_new_now_local();
    if (now == nullptr) {
        return {};
    }
    char* text = g_date_time_format(now, "%H:%M");
    std::string result = text != nullptr ? text : "";
    g_free(text);
    g_date_time_unref(now);
    return result;
}

std::map<std::string, std::string> settings_dict(const Settings& settings, const char* key) {
    std::map<std::string, std::string> result;
    Glib::VariantBase value;
    settings.gio()->get_value(key, value);
    if (!value) {
        return result;
    }
    GVariantIter* iterator = g_variant_iter_new(value.gobj());
    const char* name = nullptr;
    const char* entry = nullptr;
    while (g_variant_iter_next(iterator, "{&s&s}", &name, &entry)) {
        if (name != nullptr && entry != nullptr) {
            result[name] = entry;
        }
    }
    g_variant_iter_free(iterator);
    return result;
}

void clear_box(Gtk::Box& box) {
    for (Gtk::Widget* child : box.get_children()) {
        box.remove(*child);
    }
}

Glib::RefPtr<Gdk::Pixbuf> notification_icon(const std::string& icon_name, int size,
                                            const Palette& palette) {
    if (!icon_name.empty()) {
        auto theme = Gtk::IconTheme::get_default();
        if (theme) {
            GError* error = nullptr;
            GtkIconInfo* info = gtk_icon_theme_lookup_icon(theme->gobj(), icon_name.c_str(), size,
                                                           GTK_ICON_LOOKUP_FORCE_SIZE);
            if (info != nullptr) {
                GdkPixbuf* raw = gtk_icon_info_load_icon(info, &error);
                g_object_unref(info);
                if (error != nullptr) {
                    g_error_free(error);
                }
                if (raw != nullptr) {
                    Glib::RefPtr<Gdk::Pixbuf> pixbuf = Glib::wrap(raw, true);
                    g_object_unref(raw);
                    return pixbuf;
                }
            }
        }
    }
    return Icons::symbolic("bell", size, palette.icon);
}

} // namespace

NotificationToast::NotificationToast(
    guint id, const std::string& app_name, const std::string& icon_name,
    const std::string& summary, const std::string& body,
    const std::vector<std::pair<std::string, std::string>>& actions, int timeout_ms)
    : id_(id), timeout_ms_(timeout_ms) {
    set_title("Notificación");
    set_decorated(false);
    set_resizable(false);
    set_type_hint(Gdk::WINDOW_TYPE_HINT_NOTIFICATION);
    set_skip_taskbar_hint(true);
    set_skip_pager_hint(true);
    set_keep_above(true);
    set_accept_focus(false);
    set_default_size(kToastWidth, -1);
    if (auto screen = get_screen()) {
        auto visual = screen->get_rgba_visual();
        if (visual) {
            gtk_widget_set_visual(GTK_WIDGET(gobj()), visual->gobj());
        }
    }
    ui::add_class(*this, "notification-card");
    ui::round_popup_window(*this, 12);

    const Palette& palette = Theme::current();
    content_.set_margin_top(12);
    content_.set_margin_bottom(12);
    content_.set_margin_start(14);
    content_.set_margin_end(14);
    content_.set_spacing(8);

    header_.set_valign(Gtk::ALIGN_START);
    auto* icon = ui::pixbuf_image(notification_icon(icon_name, 28, palette));
    icon->set_valign(Gtk::ALIGN_START);
    header_.pack_start(*icon, Gtk::PACK_SHRINK);

    text_.set_hexpand(true);
    title_ = ui::label(summary, "notification-title");
    title_->set_line_wrap(true);
    title_->set_max_width_chars(32);
    text_.pack_start(*title_, Gtk::PACK_SHRINK);

    badge_ = ui::label("", "notification-badge");
    badge_->set_no_show_all(true);
    badge_->set_valign(Gtk::ALIGN_START);
    text_.pack_start(*badge_, Gtk::PACK_SHRINK);

    header_.pack_start(text_, Gtk::PACK_EXPAND_WIDGET);

    auto* close = ui::icon_button("close", 14, palette.icon, "Cerrar notificación");
    close->signal_clicked().connect([this]() {
        if (on_close) {
            on_close(2);
        }
    });
    header_.pack_end(*close, Gtk::PACK_SHRINK);
    content_.pack_start(header_, Gtk::PACK_SHRINK);

    body_ = ui::label(body, "notification-body");
    body_->set_line_wrap(true);
    body_->set_max_width_chars(42);
    body_->set_visible(!body.empty());
    content_.pack_start(*body_, Gtk::PACK_SHRINK);

    app_ = ui::label(app_name, "notification-app");
    app_->set_ellipsize(Pango::ELLIPSIZE_END);
    content_.pack_start(*app_, Gtk::PACK_SHRINK);

    actions_.set_halign(Gtk::ALIGN_END);
    actions_.set_spacing(6);
    content_.pack_start(actions_, Gtk::PACK_SHRINK);

    add(content_);
    show_all();
    update(summary, body, actions, timeout_ms, 1);
}

NotificationToast::~NotificationToast() {
    if (timer_.connected()) {
        timer_.disconnect();
    }
}

void NotificationToast::update(const std::string& summary, const std::string& body,
                               const std::vector<std::pair<std::string, std::string>>& actions,
                               int timeout_ms, int grouped) {
    timeout_ms_ = timeout_ms;
    if (title_ != nullptr) {
        title_->set_text(summary);
        title_->set_visible(!summary.empty());
    }
    if (body_ != nullptr) {
        body_->set_text(body);
        body_->set_visible(!body.empty());
    }
    if (badge_ != nullptr) {
        if (grouped > 1) {
            badge_->set_text("+" + std::to_string(grouped - 1));
            badge_->set_visible(true);
        } else {
            badge_->set_visible(false);
        }
    }
    clear_box(actions_);
    for (const auto& [key, label] : actions) {
        auto* button = Gtk::manage(new Gtk::Button(label.empty() ? key : label));
        button->set_relief(Gtk::RELIEF_NONE);
        ui::add_class(*button, "secondary-button");
        button->signal_clicked().connect([this, key]() {
            if (on_action) {
                on_action(key);
            }
        });
        actions_.pack_start(*button, Gtk::PACK_SHRINK);
    }
    if (!actions.empty()) {
        actions_.show_all();
    } else {
        actions_.hide();
    }
    int minimum_height = 0;
    int natural_height = 0;
    get_preferred_height(minimum_height, natural_height);
    resize(kToastWidth, std::max(natural_height, 60));
    arm_timer(timeout_ms);
}

void NotificationToast::arm_timer(int timeout_ms) {
    if (timer_.connected()) {
        timer_.disconnect();
    }
    if (timeout_ms <= 0) {
        return;
    }
    timer_ = Glib::signal_timeout().connect(
        [this]() {
            if (on_close) {
                on_close(1);
            }
            return false;
        },
        timeout_ms);
}

void NotificationToast::dismiss() {
    if (timer_.connected()) {
        timer_.disconnect();
    }
    hide();
}

int NotificationToast::preferred_height() const {
    int minimum = 0;
    int natural = 0;
    get_preferred_height(minimum, natural);
    return std::max(natural, 60);
}

NotificationService::~NotificationService() {
    if (settings_connection_.connected()) {
        settings_connection_.disconnect();
    }
    for (auto& [app, toast] : toasts_) {
        if (toast) {
            toast->dismiss();
        }
    }
    if (connection_ != nullptr) {
        if (registration_ != 0) {
            g_dbus_connection_unregister_object(connection_, registration_);
        }
        if (history_registration_ != 0) {
            g_dbus_connection_unregister_object(connection_, history_registration_);
        }
        g_object_unref(connection_);
    }
}

bool NotificationService::start() {
    GError* error = nullptr;
    connection_ = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (connection_ == nullptr) {
        log::warning("No se pudo conectar al bus de sesión: " +
                     std::string(error != nullptr ? error->message : "error desconocido"));
        if (error != nullptr) {
            g_error_free(error);
        }
        return false;
    }
    GVariant* reply = g_dbus_connection_call_sync(
        connection_, "org.freedesktop.DBus", "/org/freedesktop/DBus", "org.freedesktop.DBus",
        "RequestName",
        g_variant_new("(su)", "org.freedesktop.Notifications",
                      static_cast<guint32>(G_BUS_NAME_OWNER_FLAGS_DO_NOT_QUEUE)),
        G_VARIANT_TYPE("(u)"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, &error);
    guint32 result = 0;
    if (reply != nullptr) {
        g_variant_get(reply, "(u)", &result);
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        log::warning("No se pudo solicitar org.freedesktop.Notifications: " +
                     std::string(error->message));
        g_error_free(error);
        return false;
    }
    if (result != 1 && result != 4) {
        log::warning("Otro servidor de notificaciones ya está activo; esta instancia no lo "
                     "sustituirá.");
        return false;
    }
    register_objects();
    settings_connection_ = settings_.signal_changed().connect(
        [this](const Glib::ustring& key) {
            if (key == "notifications-enabled" || key == "notifications-dnd") {
                apply_settings();
            }
        });
    log::info("Servidor de notificaciones activo");
    return true;
}

void NotificationService::register_objects() {
    GError* error = nullptr;
    GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kNotificationsXml, &error);
    if (node == nullptr || node->interfaces == nullptr || node->interfaces[0] == nullptr) {
        log::error("XML de notificaciones inválido");
        if (error != nullptr) {
            g_error_free(error);
        }
        if (node != nullptr) {
            g_dbus_node_info_unref(node);
        }
        return;
    }
    static const GDBusInterfaceVTable vtable = {&NotificationService::method_call, nullptr, nullptr,
                                                {nullptr}};
    registration_ = g_dbus_connection_register_object(
        connection_, "/org/freedesktop/Notifications", node->interfaces[0], &vtable, this, nullptr,
        &error);
    if (error != nullptr) {
        log::error("No se pudo registrar org.freedesktop.Notifications: " +
                   std::string(error->message));
        g_error_free(error);
    }
    g_dbus_node_info_unref(node);

    GDBusNodeInfo* history_node = g_dbus_node_info_new_for_xml(kHistoryXml, &error);
    if (history_node == nullptr || history_node->interfaces == nullptr ||
        history_node->interfaces[0] == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        if (history_node != nullptr) {
            g_dbus_node_info_unref(history_node);
        }
        return;
    }
    history_registration_ = g_dbus_connection_register_object(
        connection_, "/org/desktop/Notifications", history_node->interfaces[0], &vtable, this,
        nullptr, &error);
    if (error != nullptr) {
        log::error("No se pudo registrar org.desktop.Notifications: " +
                   std::string(error->message));
        g_error_free(error);
    }
    g_dbus_node_info_unref(history_node);
}

void NotificationService::apply_settings() {
    if (settings_.boolean("notifications-enabled") && !settings_.boolean("notifications-dnd")) {
        return;
    }
    std::vector<std::string> apps;
    for (const auto& [app, toast] : toasts_) {
        apps.push_back(app);
    }
    for (const std::string& app : apps) {
        const auto grouped = grouped_.find(app);
        std::vector<guint> ids = grouped != grouped_.end() ? grouped->second : std::vector<guint>();
        if (ids.empty()) {
            continue;
        }
        close_notification(ids.front(), 3);
    }
}

guint NotificationService::notify(
    guint replaces_id, const std::string& app, const std::string& icon,
    const std::string& summary, const std::string& body,
    const std::vector<std::pair<std::string, std::string>>& actions, int timeout) {
    const auto preferences = settings_dict(settings_, "notifications-per-app");
    const auto preference = preferences.find(app);
    if (preference != preferences.end() && preference->second == "disabled") {
        return 0;
    }
    const bool silent = preference != preferences.end() && preference->second == "silent";
    const bool enabled = settings_.boolean("notifications-enabled");
    const bool dnd = settings_.boolean("notifications-dnd");

    guint id = replaces_id;
    if (id == 0) {
        id = next_id_++;
        if (next_id_ == 0) {
            next_id_ = 1;
        }
    } else {
        close_notification(replaces_id, 3);
    }

    HistoryEntry entry{id, app, summary, body, timestamp_now()};
    bool replaced = false;
    if (replaces_id != 0) {
        for (auto& existing : history_) {
            if (existing.id == replaces_id) {
                existing = entry;
                replaced = true;
                break;
            }
        }
    }
    if (!replaced) {
        append_history(entry);
    }

    if (enabled && !dnd && !silent) {
        int duration = timeout;
        if (duration < 0) {
            duration = settings_.integer("notifications-duration");
        }
        show_toast(id, app, icon, summary, body, actions, duration);
    }
    return id;
}

void NotificationService::append_history(const HistoryEntry& entry) {
    history_.insert(history_.begin(), entry);
    const std::size_t limit = static_cast<std::size_t>(
        std::max(10, settings_.integer("notifications-history-size")));
    if (history_.size() > limit) {
        history_.resize(limit);
    }
}

void NotificationService::show_toast(
    guint id, const std::string& app, const std::string& icon, const std::string& summary,
    const std::string& body,
    const std::vector<std::pair<std::string, std::string>>& actions, int timeout) {
    const auto existing = toasts_.find(app);
    if (existing != toasts_.end() && existing->second) {
        grouped_[app].push_back(id);
        existing->second->update(summary, body, actions, timeout,
                                 static_cast<int>(grouped_[app].size()));
        relayout();
        return;
    }
    auto toast = std::make_unique<NotificationToast>(id, app, icon, summary, body, actions, timeout);
    toast->on_close = [this, id](guint reason) { close_notification(id, reason); };
    toast->on_action = [this, id](const std::string& key) { invoke_action(id, key); };
    grouped_[app] = {id};
    toasts_[app] = std::move(toast);
    toasts_[app]->show_all();
    relayout();
}

void NotificationService::relayout() {
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    if (monitor.empty()) {
        return;
    }
    const int panel_height = settings_.integer("panel-height");
    int y = monitor.y + panel_height + 12;
    const int x = monitor.right() - kToastWidth - 16;
    for (auto& [app, toast] : toasts_) {
        if (!toast) {
            continue;
        }
        toast->move(x, y);
        y += toast->preferred_height() + 8;
    }
}

void NotificationService::remove_toast(const std::string& app) {
    auto found = toasts_.find(app);
    if (found == toasts_.end()) {
        return;
    }
    auto* toast = found->second.get();
    toasts_.erase(found);
    if (toast != nullptr) {
        toast->hide();
    }
    grouped_.erase(app);
    relayout();
}

void NotificationService::close_notification(guint id, guint reason) {
    std::string target;
    std::vector<guint> ids{id};
    for (const auto& [app, toast] : toasts_) {
        const auto group = grouped_.find(app);
        if (group == grouped_.end()) {
            continue;
        }
        if (std::find(group->second.begin(), group->second.end(), id) != group->second.end()) {
            target = app;
            ids = group->second;
            break;
        }
    }
    if (target.empty()) {
        emit_closed(id, reason);
        return;
    }
    for (guint closed : ids) {
        emit_closed(closed, reason);
    }
    auto found = toasts_.find(target);
    if (found != toasts_.end()) {
        std::unique_ptr<NotificationToast> owned = std::move(found->second);
        toasts_.erase(found);
        owned->dismiss();
        auto holder = std::shared_ptr<NotificationToast>(std::move(owned));
        Glib::signal_idle().connect_once([holder]() { holder->hide(); });
    }
    grouped_.erase(target);
    relayout();
}

void NotificationService::invoke_action(guint id, const std::string& action_key) {
    emit_action(id, action_key);
    close_notification(id, 2);
}

void NotificationService::emit_closed(guint id, guint reason) {
    if (connection_ == nullptr) {
        return;
    }
    GError* error = nullptr;
    g_dbus_connection_emit_signal(connection_, nullptr, "/org/freedesktop/Notifications",
                                  "org.freedesktop.Notifications", "NotificationClosed",
                                  g_variant_new("(uu)", id, reason), &error);
    if (error != nullptr) {
        g_error_free(error);
    }
}

void NotificationService::emit_action(guint id, const std::string& key) {
    if (connection_ == nullptr) {
        return;
    }
    GError* error = nullptr;
    g_dbus_connection_emit_signal(connection_, nullptr, "/org/freedesktop/Notifications",
                                  "org.freedesktop.Notifications", "ActionInvoked",
                                  g_variant_new("(us)", id, key.c_str()), &error);
    if (error != nullptr) {
        g_error_free(error);
    }
}

void NotificationService::method_call(GDBusConnection*, const gchar*, const gchar*,
                                      const gchar* interface_name, const gchar* method_name,
                                      GVariant* parameters, GDBusMethodInvocation* invocation,
                                      gpointer data) {
    auto* service = static_cast<NotificationService*>(data);
    const std::string interface = interface_name != nullptr ? interface_name : "";
    const std::string method = method_name != nullptr ? method_name : "";
    if (interface == "org.freedesktop.Notifications") {
        if (method == "GetCapabilities") {
            const gchar* capabilities[] = {"actions", "body", "body-markup", "icon-static",
                                           "persistence", nullptr};
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(^as)", capabilities));
            return;
        }
        if (method == "GetServerInformation") {
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(ssss)", kServerName, kServerName, kServerVersion,
                                          kSpecVersion));
            return;
        }
        if (method == "CloseNotification") {
            guint id = 0;
            g_variant_get(parameters, "(u)", &id);
            service->close_notification(id, 3);
            g_dbus_method_invocation_return_value(invocation, nullptr);
            return;
        }
        if (method == "Notify") {
            const gchar* app = "";
            guint replaces = 0;
            const gchar* icon = "";
            const gchar* summary = "";
            const gchar* body = "";
            gchar** raw_actions = nullptr;
            GVariant* hints = nullptr;
            gint timeout = -1;
            g_variant_get(parameters, "(&su&s&s&s^as@a{sv}i)", &app, &replaces, &icon,
                          &summary, &body, &raw_actions, &hints, &timeout);
            std::vector<std::pair<std::string, std::string>> actions;
            if (raw_actions != nullptr) {
                for (gsize i = 0; raw_actions[i] != nullptr && raw_actions[i + 1] != nullptr;
                     i += 2) {
                    actions.emplace_back(raw_actions[i], raw_actions[i + 1]);
                }
                g_strfreev(raw_actions);
            }
            if (hints != nullptr) {
                g_variant_unref(hints);
            }
            const guint id = service->notify(
                replaces, app != nullptr ? app : "", icon != nullptr ? icon : "",
                summary != nullptr ? summary : "", body != nullptr ? body : "", actions, timeout);
            g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", id));
            return;
        }
    } else if (interface == "org.desktop.Notifications") {
        if (method == "GetHistory") {
            GVariantBuilder builder;
            g_variant_builder_init(&builder, G_VARIANT_TYPE("a(ssss)"));
            for (const auto& entry : service->history_) {
                g_variant_builder_add(&builder, "(ssss)", entry.app.c_str(),
                                      entry.summary.c_str(), entry.body.c_str(),
                                      entry.timestamp.c_str());
            }
            g_dbus_method_invocation_return_value(
                invocation, g_variant_new("(a(ssss))", &builder));
            return;
        }
        if (method == "ClearHistory") {
            service->history_.clear();
            g_dbus_method_invocation_return_value(invocation, nullptr);
            return;
        }
        if (method == "RemoveEntry") {
            guint id = 0;
            g_variant_get(parameters, "(u)", &id);
            service->history_.erase(
                std::remove_if(service->history_.begin(), service->history_.end(),
                               [id](const HistoryEntry& entry) { return entry.id == id; }),
                service->history_.end());
            g_dbus_method_invocation_return_value(invocation, nullptr);
            return;
        }
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Método no soportado");
}

} // namespace desktop::notifications
