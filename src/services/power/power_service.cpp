#include "power_service.hpp"

#include "desktop/common/log.hpp"

#include <gio/gio.h>
#include <glib.h>

#include <unistd.h>

#include <algorithm>
#include <filesystem>
#include <fstream>

namespace desktop::power {

namespace {

struct ActionContext {
    PowerService* service{nullptr};
    std::string action;
    std::function<void(bool, const std::string&)> done;
};

struct SimpleContext {
    std::function<void(bool, const std::string&)> done;
};

template <typename T>
T cached_number(GDBusProxy* proxy, const char* name, T fallback) {
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return fallback;
    }
    T result = fallback;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_DOUBLE)) {
        result = static_cast<T>(g_variant_get_double(value));
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
        result = static_cast<T>(g_variant_get_uint32(value));
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT32)) {
        result = static_cast<T>(g_variant_get_int32(value));
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT64)) {
        result = static_cast<T>(g_variant_get_uint64(value));
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_INT64)) {
        result = static_cast<T>(g_variant_get_int64(value));
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)) {
        result = static_cast<T>(g_variant_get_boolean(value));
    }
    g_variant_unref(value);
    return result;
}

std::string cached_string(GDBusProxy* proxy, const char* name) {
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return {};
    }
    std::string result;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
        result = g_variant_get_string(value, nullptr);
    }
    g_variant_unref(value);
    return result;
}

const char* result_string(GVariant* result) {
    if (result == nullptr) {
        return "";
    }
    const gchar* text = nullptr;
    g_variant_get(result, "(&s)", &text);
    return text != nullptr ? text : "";
}

void set_property_async(GDBusProxy* proxy, const char* interface, const char* name,
                        GVariant* value, GAsyncReadyCallback callback, gpointer data) {
    GDBusConnection* connection = g_dbus_proxy_get_connection(proxy);
    g_dbus_connection_call(connection, g_dbus_proxy_get_name(proxy),
                           g_dbus_proxy_get_object_path(proxy), "org.freedesktop.DBus.Properties",
                           "Set", g_variant_new("(ssv)", interface, name, value),
                           G_VARIANT_TYPE("()"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, callback,
                           data);
}

void generic_finish(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<SimpleContext> context(static_cast<SimpleContext*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (context->done) {
        context->done(error == nullptr, error != nullptr ? error->message : "");
    }
    if (error != nullptr) {
        g_error_free(error);
    }
}

void action_finish(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<ActionContext> context(static_cast<ActionContext*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        log::warning("Acción de energía '" + context->action + "' falló: " + error->message);
    }
    if (context->done) {
        context->done(error == nullptr, error != nullptr ? error->message : "");
    }
    if (error != nullptr) {
        g_error_free(error);
    }
    if (context->service != nullptr) {
        context->service->refresh();
    }
}

} // namespace

PowerService::PowerService() {
    connect_upower();
    logind_ = create_proxy("org.freedesktop.login1", "/org/freedesktop/login1",
                           "org.freedesktop.login1.Manager");
    connect_profiles();
    read_brightness();
}

PowerService::~PowerService() {
    if (upower_ && upower_handler_ != 0) {
        g_signal_handler_disconnect(upower_->gobj(), upower_handler_);
    }
}

Glib::RefPtr<Gio::DBus::Proxy> PowerService::create_proxy(const std::string& name,
                                                          const std::string& path,
                                                          const std::string& interface) {
    GError* error = nullptr;
    GDBusProxy* proxy = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, name.c_str(), path.c_str(),
        interface.c_str(), nullptr, &error);
    if (error != nullptr) {
        log::warning("Servicio " + name + " no disponible: " + error->message);
        g_error_free(error);
    }
    if (proxy == nullptr) {
        return {};
    }
    Glib::RefPtr<Gio::DBus::Proxy> wrapped = Glib::wrap(proxy, true);
    g_object_unref(proxy);
    return wrapped;
}

void PowerService::connect_upower() {
    upower_ = create_proxy("org.freedesktop.UPower", "/org/freedesktop/UPower/devices/DisplayDevice",
                           "org.freedesktop.UPower.Device");
    if (!upower_) {
        return;
    }
    upower_handler_ = g_signal_connect(upower_->gobj(), "g-properties-changed",
                                       G_CALLBACK(on_properties_changed), this);
    refresh();
}

void PowerService::connect_profiles() {
    profiles_proxy_ = create_proxy("org.freedesktop.UPower.PowerProfiles",
                                   "/org/freedesktop/UPower/PowerProfiles",
                                   "org.freedesktop.UPower.PowerProfiles");
}

void PowerService::on_properties_changed(GDBusProxy*, GVariant*, GStrv, gpointer data) {
    static_cast<PowerService*>(data)->refresh();
}

void PowerService::refresh() {
    if (!upower_) {
        battery_ = BatteryInfo{};
        if (on_changed) {
            on_changed();
        }
        return;
    }
    BatteryInfo info;
    info.present = cached_number<gboolean>(upower_->gobj(), "IsPresent", FALSE) != FALSE;
    info.percentage = static_cast<int>(cached_number<double>(upower_->gobj(), "Percentage", 0.0));
    info.state = static_cast<int>(cached_number<guint32>(upower_->gobj(), "State", 0));
    info.time_to_empty = static_cast<double>(cached_number<gint64>(upower_->gobj(), "TimeToEmpty", 0));
    info.time_to_full = static_cast<double>(cached_number<gint64>(upower_->gobj(), "TimeToFull", 0));
    battery_ = info;
    if (on_changed) {
        on_changed();
    }
}

std::string PowerService::can(const std::string& action) {
    if (!logind_) {
        return "na";
    }
    std::string method;
    if (action == "suspend") {
        method = "CanSuspend";
    } else if (action == "hibernate") {
        method = "CanHibernate";
    } else if (action == "reboot") {
        method = "CanReboot";
    } else if (action == "poweroff") {
        method = "CanPowerOff";
    } else {
        return "na";
    }
    GError* error = nullptr;
    GVariant* result = g_dbus_proxy_call_sync(logind_->gobj(), method.c_str(), nullptr,
                                              G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
        return "na";
    }
    const std::string value = result_string(result);
    if (result != nullptr) {
        g_variant_unref(result);
    }
    return value;
}

void PowerService::call_action(const std::string& method, bool interactive,
                               std::function<void(bool, const std::string&)> done) {
    if (!logind_) {
        if (done) {
            done(false, "systemd-logind no está disponible");
        }
        return;
    }
    auto* context = new ActionContext{this, method, std::move(done)};
    g_dbus_proxy_call(logind_->gobj(), method.c_str(), g_variant_new("(b)", interactive),
                      G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, action_finish, context);
}

void PowerService::request_action(const std::string& action, bool interactive,
                                  std::function<void(bool, const std::string&)> done) {
    if (action == "suspend") {
        call_action("Suspend", interactive, std::move(done));
    } else if (action == "hibernate") {
        call_action("Hibernate", interactive, std::move(done));
    } else if (action == "reboot") {
        call_action("Reboot", interactive, std::move(done));
    } else if (action == "poweroff") {
        call_action("PowerOff", interactive, std::move(done));
    } else if (done) {
        done(false, "Acción no soportada: " + action);
    }
}

std::string PowerService::active_profile() {
    if (!profiles_proxy_) {
        return {};
    }
    return cached_string(profiles_proxy_->gobj(), "ActiveProfile");
}

std::vector<std::string> PowerService::profiles() {
    std::vector<std::string> out;
    if (!profiles_proxy_) {
        return out;
    }
    GVariant* value = g_dbus_proxy_get_cached_property(profiles_proxy_->gobj(), "Profiles");
    if (value == nullptr) {
        return out;
    }
    GVariantIter* iter = nullptr;
    g_variant_get(value, "aa{sv}", &iter);
    GVariant* item = nullptr;
    while ((item = g_variant_iter_next_value(iter)) != nullptr) {
        const gchar* profile = nullptr;
        if (g_variant_lookup(item, "Profile", "&s", &profile) && profile != nullptr) {
            out.emplace_back(profile);
        }
        g_variant_unref(item);
    }
    g_variant_iter_free(iter);
    g_variant_unref(value);
    return out;
}

void PowerService::set_profile(const std::string& profile,
                               std::function<void(bool, const std::string&)> done) {
    if (!profiles_proxy_) {
        if (done) {
            done(false, "power-profiles-daemon no está disponible");
        }
        return;
    }
    auto* context = new SimpleContext{std::move(done)};
    set_property_async(profiles_proxy_->gobj(), "org.freedesktop.UPower.PowerProfiles",
                       "ActiveProfile", g_variant_new_string(profile.c_str()), generic_finish,
                       context);
}

void PowerService::read_brightness() {
    backlight_device_.clear();
    brightness_value_ = 0;
    brightness_max_ = 0;
    std::error_code error;
    const std::filesystem::path base("/sys/class/backlight");
    if (!std::filesystem::is_directory(base, error)) {
        return;
    }
    for (const auto& entry : std::filesystem::directory_iterator(base, error)) {
        const std::filesystem::path max_file = entry.path() / "max_brightness";
        const std::filesystem::path current_file = entry.path() / "brightness";
        if (!std::filesystem::is_regular_file(max_file, error) ||
            !std::filesystem::is_regular_file(current_file, error)) {
            continue;
        }
        std::ifstream max_stream(max_file);
        std::ifstream current_stream(current_file);
        int maximum = 0;
        int current = 0;
        max_stream >> maximum;
        current_stream >> current;
        if (maximum > 0) {
            backlight_device_ = entry.path().filename().string();
            brightness_max_ = maximum;
            brightness_value_ = current;
            return;
        }
    }
}

void PowerService::set_brightness(int value, std::function<void(bool, const std::string&)> done) {
    if (backlight_device_.empty() || !logind_) {
        if (done) {
            done(false, "No hay un dispositivo de brillo compatible");
        }
        return;
    }
    GError* error = nullptr;
    GVariant* session_result = g_dbus_proxy_call_sync(
        logind_->gobj(), "GetSessionByPID", g_variant_new("(u)", static_cast<guint32>(getpid())),
        G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &error);
    if (error != nullptr) {
        const std::string message = error->message;
        g_error_free(error);
        if (done) {
            done(false, message);
        }
        return;
    }
    const gchar* session_path = nullptr;
    g_variant_get(session_result, "(&o)", &session_path);
    auto session = create_proxy("org.freedesktop.login1", session_path,
                                "org.freedesktop.login1.Session");
    g_variant_unref(session_result);
    if (!session) {
        if (done) {
            done(false, "No se pudo abrir la sesión de logind");
        }
        return;
    }
    const int bounded = std::clamp(value, 0, brightness_max_);
    auto* context = new SimpleContext{std::move(done)};
    g_dbus_proxy_call(session->gobj(), "SetBrightness",
                      g_variant_new("(ssu)", "backlight", backlight_device_.c_str(),
                                    static_cast<guint32>(bounded)),
                      G_DBUS_CALL_FLAGS_NONE, 5000, nullptr, generic_finish, context);
    brightness_value_ = bounded;
}

} // namespace desktop::power
