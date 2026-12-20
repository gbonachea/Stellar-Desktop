#include "network_service.hpp"

#include "desktop/common/log.hpp"

#include <gio/gio.h>
#include <glib.h>

#include <algorithm>
#include <map>
#include <set>

namespace desktop::network {

namespace {

constexpr const char* kManager = "org.freedesktop.NetworkManager";
constexpr const char* kManagerPath = "/org/freedesktop/NetworkManager";
constexpr const char* kSettingsPath = "/org/freedesktop/NetworkManager/Settings";

std::string cached_string(GDBusProxy* proxy, const char* name) {
    if (proxy == nullptr) {
        return {};
    }
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return {};
    }
    std::string out;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_STRING)) {
        out = g_variant_get_string(value, nullptr);
    } else if (g_variant_is_of_type(value, G_VARIANT_TYPE_OBJECT_PATH)) {
        out = g_variant_get_string(value, nullptr);
    }
    g_variant_unref(value);
    return out;
}

bool cached_bool(GDBusProxy* proxy, const char* name, bool fallback) {
    if (proxy == nullptr) {
        return fallback;
    }
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return fallback;
    }
    const bool out = g_variant_is_of_type(value, G_VARIANT_TYPE_BOOLEAN)
                         ? g_variant_get_boolean(value) != FALSE
                         : fallback;
    g_variant_unref(value);
    return out;
}

guint32 cached_uint(GDBusProxy* proxy, const char* name, guint32 fallback) {
    if (proxy == nullptr) {
        return fallback;
    }
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return fallback;
    }
    guint32 out = fallback;
    if (g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
        out = g_variant_get_uint32(value);
    }
    g_variant_unref(value);
    return out;
}

std::vector<std::string> cached_paths(GDBusProxy* proxy, const char* name) {
    std::vector<std::string> out;
    if (proxy == nullptr) {
        return out;
    }
    GVariant* value = g_dbus_proxy_get_cached_property(proxy, name);
    if (value == nullptr) {
        return out;
    }
    GVariantIter* iter = nullptr;
    g_variant_get(value, "ao", &iter);
    const gchar* path = nullptr;
    while (g_variant_iter_next(iter, "&o", &path)) {
        if (path != nullptr) {
            out.emplace_back(path);
        }
    }
    g_variant_iter_free(iter);
    g_variant_unref(value);
    return out;
}

std::string ssid_from_variant(GVariant* value) {
    if (value == nullptr || !g_variant_is_of_type(value, G_VARIANT_TYPE_BYTESTRING)) {
        return {};
    }
    gsize length = 0;
    const auto* data = static_cast<const guint8*>(g_variant_get_fixed_array(value, &length, 1));
    if (data == nullptr) {
        return {};
    }
    return std::string(reinterpret_cast<const char*>(data), length);
}

std::string security_label(guint32 wpa, guint32 rsn, bool privacy) {
    constexpr guint32 kPsk = 0x100;
    constexpr guint32 k8021x = 0x200;
    constexpr guint32 kSae = 0x400;
    constexpr guint32 kOwe = 0x800;
    std::string label;
    if ((rsn & kSae) != 0) {
        label = "WPA3";
    } else if ((rsn & kPsk) != 0 || (wpa & kPsk) != 0) {
        label = "WPA2";
    } else if ((rsn & k8021x) != 0 || (wpa & k8021x) != 0) {
        label = "WPA2 Enterprise";
    } else if ((rsn & kOwe) != 0) {
        label = "OWE";
    } else if ((rsn & ~kPsk & ~k8021x & ~kSae & ~kOwe) != 0 || wpa != 0 || privacy) {
        label = "WPA";
    } else {
        label = "Abierta";
    }
    return label;
}

struct CallData {
    NetworkService* self{nullptr};
    std::shared_ptr<bool> alive;
    std::function<void(bool, std::string)> done;
    std::string action;
};

struct ApData {
    NetworkService* self{nullptr};
    std::shared_ptr<bool> alive;
    std::vector<std::string> paths;
    std::vector<std::string> device_paths;
};

} // namespace

NetworkService::NetworkService() : alive_(std::make_shared<bool>(true)) {
    initialize();
}

NetworkService::~NetworkService() {
    *alive_ = false;
    if (idle_source_ != 0) {
        g_source_remove(idle_source_);
        idle_source_ = 0;
    }
    if (manager_) {
        g_signal_handlers_disconnect_by_data(manager_->gobj(), this);
    }
    for (const auto& device : devices_) {
        g_signal_handlers_disconnect_by_data(device->gobj(), this);
    }
    if (wireless_) {
        g_signal_handlers_disconnect_by_data(wireless_->gobj(), this);
    }
}

Glib::RefPtr<Gio::DBus::Proxy> NetworkService::proxy_for(const std::string& path,
                                                         const std::string& interface) const {
    GError* error = nullptr;
    GDBusProxy* raw = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM,
        static_cast<GDBusProxyFlags>(G_DBUS_PROXY_FLAGS_NONE), nullptr, kManager, path.c_str(),
        interface.c_str(), nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    if (raw == nullptr) {
        return {};
    }
    Glib::RefPtr<Gio::DBus::Proxy> proxy = Glib::wrap(raw, true);
    g_object_unref(raw);
    return proxy;
}

void NetworkService::initialize() {
    GError* error = nullptr;
    GDBusProxy* raw = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, kManager, kManagerPath,
        "org.freedesktop.NetworkManager", nullptr, &error);
    if (error != nullptr) {
        last_error_ = error->message;
        g_error_free(error);
    }
    if (raw == nullptr) {
        last_error_ = "NetworkManager no está disponible";
        log::warning(last_error_);
        return;
    }
    manager_ = Glib::wrap(raw, true);
    g_object_unref(raw);

    settings_ = proxy_for(kSettingsPath, "org.freedesktop.NetworkManager.Settings");

    g_signal_connect(manager_->gobj(), "g-properties-changed",
                     G_CALLBACK(&NetworkService::on_properties_changed), this);
    g_signal_connect(manager_->gobj(), "g-signal", G_CALLBACK(&NetworkService::on_proxy_signal),
                     this);
    read_devices();
    refresh_access_points();
}

void NetworkService::read_devices() {
    if (!manager_) {
        return;
    }
    const std::vector<std::string> paths = cached_paths(manager_->gobj(), "Devices");
    if (paths == device_paths_ && !devices_.empty()) {
        return;
    }
    device_paths_ = paths;
    devices_.clear();
    wireless_.reset();
    wireless_path_.clear();
    wired_path_.clear();
    for (const std::string& path : paths) {
        auto device = proxy_for(path, "org.freedesktop.NetworkManager.Device");
        if (!device) {
            continue;
        }
        const guint32 type = cached_uint(device->gobj(), "DeviceType", 0);
        g_signal_connect(device->gobj(), "g-properties-changed",
                         G_CALLBACK(&NetworkService::on_properties_changed), this);
        if (type == 2) {
            wireless_path_ = path;
            wireless_ = proxy_for(path, "org.freedesktop.NetworkManager.Device.Wireless");
            if (wireless_) {
                g_signal_connect(wireless_->gobj(), "g-signal",
                                 G_CALLBACK(&NetworkService::on_proxy_signal), this);
                g_signal_connect(wireless_->gobj(), "g-properties-changed",
                                 G_CALLBACK(&NetworkService::on_properties_changed), this);
            }
        } else if (type == 1 && wired_path_.empty()) {
            wired_path_ = path;
        }
        devices_.push_back(device);
    }
}

bool NetworkService::networking_enabled() const {
    return cached_bool(manager_ ? manager_->gobj() : nullptr, "NetworkingEnabled", false);
}

bool NetworkService::wifi_enabled() const {
    return cached_bool(manager_ ? manager_->gobj() : nullptr, "WirelessEnabled", false);
}

bool NetworkService::wifi_hardware_enabled() const {
    return cached_bool(manager_ ? manager_->gobj() : nullptr, "WirelessHardwareEnabled", false);
}

bool NetworkService::wired_connected() const {
    for (const auto& device : devices_) {
        const guint32 type = cached_uint(device->gobj(), "DeviceType", 0);
        const guint32 state = cached_uint(device->gobj(), "State", 0);
        if (type == 1 && state == 100) {
            return true;
        }
    }
    return false;
}

IpInfo NetworkService::ip_info() const {
    IpInfo info;
    for (const auto& device : devices_) {
        const guint32 type = cached_uint(device->gobj(), "DeviceType", 0);
        const guint32 state = cached_uint(device->gobj(), "State", 0);
        if (state != 100) {
            continue;
        }
        if (type != 1 && type != 2) {
            continue;
        }
        const std::string path = cached_string(device->gobj(), "Ip4Config");
        if (path.empty() || path == "/") {
            continue;
        }
        auto config = proxy_for(path, "org.freedesktop.NetworkManager.IP4Config");
        if (!config) {
            continue;
        }
        info.gateway = cached_string(config->gobj(), "Gateway");
        GVariant* data = g_dbus_proxy_get_cached_property(config->gobj(), "AddressData");
        if (data != nullptr) {
            GVariantIter* iter = nullptr;
            g_variant_get(data, "aa{sv}", &iter);
            GVariant* item = nullptr;
            while ((item = g_variant_iter_next_value(iter)) != nullptr) {
                const gchar* address = nullptr;
                guint32 prefix = 0;
                if (g_variant_lookup(item, "address", "&s", &address) &&
                    g_variant_lookup(item, "prefix", "u", &prefix) && address != nullptr) {
                    if (info.address.empty()) {
                        info.address = std::string(address) + "/" + std::to_string(prefix);
                    }
                }
                g_variant_unref(item);
            }
            g_variant_iter_free(iter);
            g_variant_unref(data);
        }
        if (!info.address.empty()) {
            break;
        }
    }
    return info;
}

void NetworkService::refresh() {
    if (!manager_) {
        return;
    }
    read_devices();
    refresh_access_points();
}

void NetworkService::refresh_access_points() {
    if (!wireless_) {
        networks_.clear();
        notify();
        return;
    }
    ++pending_ap_requests_;
    auto* data = new ApData{this, alive_, {}, {}};
    data->device_paths.push_back(wireless_path_);
    g_dbus_proxy_call(wireless_->gobj(), "GetAccessPoints", nullptr, G_DBUS_CALL_FLAGS_NONE, 5000,
                      nullptr, &NetworkService::on_access_points, data);
}

void NetworkService::on_access_points(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<ApData> context(static_cast<ApData*>(data));
    if (!*context->alive) {
        return;
    }
    GError* error = nullptr;
    GVariant* reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
    if (error != nullptr) {
        context->self->last_error_ = error->message;
        g_error_free(error);
        context->self->pending_ap_requests_ = std::max(0, context->self->pending_ap_requests_ - 1);
        return;
    }
    std::vector<std::string> paths;
    GVariantIter* iter = nullptr;
    g_variant_get(reply, "(ao)", &iter);
    const gchar* path = nullptr;
    while (g_variant_iter_next(iter, "&o", &path)) {
        if (path != nullptr) {
            paths.emplace_back(path);
        }
    }
    g_variant_iter_free(iter);
    g_variant_unref(reply);

    NetworkService* self = context->self;
    auto active_ap = cached_string(self->wireless_ ? self->wireless_->gobj() : nullptr,
                                   "ActiveAccessPoint");
    std::map<std::string, WifiNetwork> strongest;
    for (const std::string& ap_path : paths) {
        auto ap = self->proxy_for(ap_path, "org.freedesktop.NetworkManager.AccessPoint");
        if (!ap) {
            continue;
        }
        GVariant* ssid_value =
            g_dbus_proxy_get_cached_property(ap->gobj(), "Ssid");
        WifiNetwork network;
        network.ssid = ssid_from_variant(ssid_value);
        if (ssid_value != nullptr) {
            g_variant_unref(ssid_value);
        }
        if (network.ssid.empty()) {
            continue;
        }
        network.strength = static_cast<int>(cached_uint(ap->gobj(), "Strength", 0));
        network.ap_path = ap_path;
        network.device_path = self->wireless_path_;
        const guint32 flags = cached_uint(ap->gobj(), "Flags", 0);
        const guint32 wpa = cached_uint(ap->gobj(), "WpaFlags", 0);
        const guint32 rsn = cached_uint(ap->gobj(), "RsnFlags", 0);
        network.secured = (wpa != 0 || rsn != 0 || (flags & 0x1) != 0);
        network.security = security_label(wpa, rsn, (flags & 0x1) != 0);
        network.active = !active_ap.empty() && active_ap == ap_path;
        auto found = strongest.find(network.ssid);
        if (found == strongest.end() || found->second.strength < network.strength ||
            network.active) {
            strongest[network.ssid] = network;
        }
    }
    self->networks_.clear();
    for (auto& entry : strongest) {
        self->networks_.push_back(entry.second);
    }
    std::sort(self->networks_.begin(), self->networks_.end(),
              [](const WifiNetwork& a, const WifiNetwork& b) {
                  if (a.active != b.active) {
                      return a.active;
                  }
                  return a.strength > b.strength;
              });
    self->pending_ap_requests_ = std::max(0, self->pending_ap_requests_ - 1);
    self->notify();
}

std::string NetworkService::active_connection_uuid() const {
    if (!manager_) {
        return {};
    }
    for (const std::string& path : cached_paths(manager_->gobj(), "ActiveConnections")) {
        auto active = proxy_for(path, "org.freedesktop.NetworkManager.Connection.Active");
        if (active) {
            const std::string uuid = cached_string(active->gobj(), "Uuid");
            if (!uuid.empty()) {
                return uuid;
            }
        }
    }
    return {};
}

std::vector<SavedConnection> NetworkService::saved_connections() const {
    std::vector<SavedConnection> out;
    if (!settings_) {
        return out;
    }
    const std::string active_uuid = active_connection_uuid();
    for (const std::string& path : cached_paths(settings_->gobj(), "Connections")) {
        auto connection = proxy_for(path, "org.freedesktop.NetworkManager.Settings.Connection");
        if (!connection) {
            continue;
        }
        SavedConnection saved;
        saved.id = cached_string(connection->gobj(), "Id");
        saved.uuid = cached_string(connection->gobj(), "Uuid");
        saved.type = cached_string(connection->gobj(), "Type");
        saved.active = !saved.uuid.empty() && saved.uuid == active_uuid;
        out.push_back(saved);
    }
    std::sort(out.begin(), out.end(), [](const SavedConnection& a, const SavedConnection& b) {
        return a.id < b.id;
    });
    return out;
}

void NetworkService::set_wifi_enabled(bool enabled, std::function<void(bool, std::string)> done) {
    set_manager_property("WirelessEnabled", g_variant_new_boolean(enabled), std::move(done));
}

void NetworkService::set_manager_property(const char* name, GVariant* value,
                                          std::function<void(bool, std::string)> done) {
    if (!manager_) {
        if (done) {
            done(false, "NetworkManager no está disponible");
        }
        if (value != nullptr) {
            g_variant_unref(g_variant_ref_sink(value));
        }
        return;
    }
    GDBusConnection* connection = g_dbus_proxy_get_connection(manager_->gobj());
    auto* context = new CallData{this, alive_, std::move(done), name};
    g_dbus_connection_call(
        connection, kManager, kManagerPath, "org.freedesktop.DBus.Properties", "Set",
        g_variant_new("(ssv)", "org.freedesktop.NetworkManager", name, value),
        G_VARIANT_TYPE("()"), G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
        &NetworkService::on_call_finished, context);
}

void NetworkService::request_scan() {
    if (!wireless_) {
        return;
    }
    g_dbus_proxy_call(wireless_->gobj(), "RequestScan", g_variant_new("(a{sv})", nullptr),
                      G_DBUS_CALL_FLAGS_NONE, 15000, nullptr,
                      &NetworkService::on_call_finished,
                      new CallData{this, alive_, {}, "RequestScan"});
}

void NetworkService::connect_to(const WifiNetwork& network, const std::string& psk,
                                std::function<void(bool, std::string)> done) {
    if (!manager_ || network.ap_path.empty()) {
        if (done) {
            done(false, "Red no disponible");
        }
        return;
    }

    GVariantBuilder settings;
    g_variant_builder_init(&settings, G_VARIANT_TYPE("a{sa{sv}}"));

    if (network.secured && !psk.empty()) {
        GVariantBuilder connection;
        g_variant_builder_init(&connection, G_VARIANT_TYPE("a{sv}"));
        gchar* random_uuid = g_uuid_string_random();
        const std::string uuid(random_uuid);
        g_free(random_uuid);
        g_variant_builder_add(&connection, "{sv}", "id", g_variant_new_string(network.ssid.c_str()));
        g_variant_builder_add(&connection, "{sv}", "uuid", g_variant_new_string(uuid.c_str()));
        g_variant_builder_add(&connection, "{sv}", "type",
                              g_variant_new_string("802-11-wireless"));
        g_variant_builder_add(&settings, "{s@a{sv}}", "connection",
                              g_variant_builder_end(&connection));
    }

    GVariantBuilder wireless;
    g_variant_builder_init(&wireless, G_VARIANT_TYPE("a{sv}"));
    g_variant_builder_add(
        &wireless, "{sv}", "ssid",
        g_variant_new_fixed_array(G_VARIANT_TYPE_BYTE, network.ssid.data(),
                                  network.ssid.size(), 1));
    g_variant_builder_add(&wireless, "{sv}", "mode", g_variant_new_string("infrastructure"));
    if (network.secured && !psk.empty()) {
        g_variant_builder_add(&wireless, "{sv}", "security",
                              g_variant_new_string("802-11-wireless-security"));
    }
    g_variant_builder_add(&settings, "{s@a{sv}}", "802-11-wireless",
                          g_variant_builder_end(&wireless));

    if (network.secured && !psk.empty()) {
        GVariantBuilder security;
        g_variant_builder_init(&security, G_VARIANT_TYPE("a{sv}"));
        g_variant_builder_add(&security, "{sv}", "key-mgmt",
                              g_variant_new_string(network.security == "WPA3" ? "sae" : "wpa-psk"));
        g_variant_builder_add(&security, "{sv}", "psk", g_variant_new_string(psk.c_str()));
        g_variant_builder_add(&settings, "{s@a{sv}}", "802-11-wireless-security",
                              g_variant_builder_end(&security));
    }

    g_dbus_proxy_call(
        manager_->gobj(), "AddAndActivateConnection",
        g_variant_new("(@a{sa{sv}}oo)", g_variant_builder_end(&settings),
                      network.device_path.c_str(), network.ap_path.c_str()),
        G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, &NetworkService::on_call_finished,
        new CallData{this, alive_, std::move(done), "Conectar a " + network.ssid});
}

void NetworkService::disconnect_active(std::function<void(bool, std::string)> done) {
    if (!wireless_) {
        if (done) {
            done(false, "No hay un dispositivo Wi-Fi activo");
        }
        return;
    }
    g_dbus_proxy_call(wireless_->gobj(), "org.freedesktop.NetworkManager.Device.Disconnect",
                      nullptr, G_DBUS_CALL_FLAGS_NONE, 10000,
                      nullptr, &NetworkService::on_call_finished,
                      new CallData{this, alive_, std::move(done), "Desconectar"});
}

void NetworkService::forget(const std::string& uuid, std::function<void(bool, std::string)> done) {
    if (!settings_ || uuid.empty()) {
        if (done) {
            done(false, "Conexión no válida");
        }
        return;
    }
    for (const std::string& path : cached_paths(settings_->gobj(), "Connections")) {
        auto connection = proxy_for(path, "org.freedesktop.NetworkManager.Settings.Connection");
        if (!connection) {
            continue;
        }
        if (cached_string(connection->gobj(), "Uuid") != uuid) {
            continue;
        }
        g_dbus_proxy_call(connection->gobj(), "Delete", nullptr, G_DBUS_CALL_FLAGS_NONE, 10000,
                          nullptr, &NetworkService::on_call_finished,
                          new CallData{this, alive_, std::move(done), "Olvidar conexión"});
        return;
    }
    if (done) {
        done(false, "La conexión ya no existe");
    }
}

void NetworkService::on_call_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<CallData> context(static_cast<CallData*>(data));
    GError* error = nullptr;
    GVariant* reply = G_IS_DBUS_CONNECTION(source)
        ? g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error)
        : g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    const bool ok = error == nullptr;
    std::string message = error != nullptr ? error->message : "";
    if (error != nullptr) {
        g_error_free(error);
    }
    if (*context->alive) {
        if (!ok) {
            context->self->last_error_ = message;
            log::warning("NetworkManager: " + context->action + " falló: " + message);
        }
        context->self->schedule_refresh();
    }
    if (context->done) {
        context->done(ok, message);
    }
}

void NetworkService::on_properties_changed(GDBusProxy*, GVariant*, GStrv, gpointer data) {
    static_cast<NetworkService*>(data)->schedule_refresh();
}

void NetworkService::on_proxy_signal(GDBusProxy*, gchar*, gchar* signal, GVariant*, gpointer data) {
    if (signal != nullptr) {
        const std::string name(signal);
        if (name == "AccessPointAdded" || name == "AccessPointRemoved" ||
            name == "PropertiesChanged") {
            static_cast<NetworkService*>(data)->schedule_refresh();
        }
    }
}

void NetworkService::schedule_refresh() {
    if (idle_source_ != 0) {
        return;
    }
    idle_source_ = g_idle_add(&NetworkService::on_idle, this);
}

gboolean NetworkService::on_idle(gpointer data) {
    auto* self = static_cast<NetworkService*>(data);
    self->idle_source_ = 0;
    if (*self->alive_) {
        self->refresh();
    }
    return G_SOURCE_REMOVE;
}

void NetworkService::notify() {
    if (on_changed) {
        on_changed();
    }
}

} // namespace desktop::network
