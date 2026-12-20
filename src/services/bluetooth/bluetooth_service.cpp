#include "bluetooth_service.hpp"

#include "desktop/common/log.hpp"

#include <gio/gio.h>
#include <glib.h>

#include <algorithm>

namespace desktop::bluetooth {

namespace {

constexpr const char* kBlueZ = "org.bluez";
constexpr const char* kAgentPath = "/org/desktop/BluetoothAgent";

std::string string_property(GVariant* properties, const char* name) {
    if (properties == nullptr) {
        return {};
    }
    GVariant* value = g_variant_lookup_value(properties, name, G_VARIANT_TYPE_STRING);
    if (value == nullptr) {
        return {};
    }
    std::string out = g_variant_get_string(value, nullptr);
    g_variant_unref(value);
    return out;
}

bool bool_property(GVariant* properties, const char* name, bool fallback = false) {
    if (properties == nullptr) {
        return fallback;
    }
    GVariant* value = g_variant_lookup_value(properties, name, G_VARIANT_TYPE_BOOLEAN);
    if (value == nullptr) {
        return fallback;
    }
    const bool out = g_variant_get_boolean(value) != FALSE;
    g_variant_unref(value);
    return out;
}

int int_property(GVariant* properties, const char* name, int fallback = 0) {
    if (properties == nullptr) {
        return fallback;
    }
    GVariant* value = g_variant_lookup_value(properties, name, G_VARIANT_TYPE_INT16);
    if (value == nullptr) {
        return fallback;
    }
    const int out = g_variant_get_int16(value);
    g_variant_unref(value);
    return out;
}

struct CallData {
    BluetoothService* self{nullptr};
    std::shared_ptr<bool> alive;
    std::function<void(bool, std::string)> done;
    std::string label;
};

void free_call_data(gpointer data) { delete static_cast<CallData*>(data); }

struct RefreshData {
    BluetoothService* self{nullptr};
    std::shared_ptr<bool> alive;
};

const char* kAgentIntrospection =
    "<node>"
    "  <interface name='org.bluez.Agent1'>"
    "    <method name='Release'/>"
    "    <method name='RequestPinCode'><arg type='o' direction='in'/><arg type='s' direction='out'/></method>"
    "    <method name='DisplayPinCode'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "    <method name='RequestPasskey'><arg type='o' direction='in'/><arg type='u' direction='out'/></method>"
    "    <method name='DisplayPasskey'><arg type='o' direction='in'/><arg type='u' direction='in'/><arg type='q' direction='in'/></method>"
    "    <method name='RequestConfirmation'><arg type='o' direction='in'/><arg type='u' direction='in'/></method>"
    "    <method name='RequestAuthorization'><arg type='o' direction='in'/></method>"
    "    <method name='AuthorizeService'><arg type='o' direction='in'/><arg type='s' direction='in'/></method>"
    "    <method name='Cancel'/>"
    "  </interface>"
    "</node>";

} // namespace

BluetoothService::BluetoothService() : alive_(std::make_shared<bool>(true)) {
    GError* error = nullptr;
    GDBusProxy* raw = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, kBlueZ, "/",
        "org.freedesktop.DBus.ObjectManager", nullptr, &error);
    if (error != nullptr) {
        last_error_ = error->message;
        g_error_free(error);
    }
    if (raw == nullptr) {
        last_error_ = "BlueZ no está disponible";
        log::warning(last_error_);
        return;
    }
    manager_ = Glib::wrap(raw, true);
    g_object_unref(raw);
    g_signal_connect(manager_->gobj(), "g-signal", G_CALLBACK(&BluetoothService::on_manager_signal),
                     this);
    register_agent();
    refresh();
}

BluetoothService::~BluetoothService() {
    *alive_ = false;
    if (agent_registration_ != 0) {
        GError* error = nullptr;
        GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
        if (connection != nullptr) {
            g_dbus_connection_unregister_object(connection, agent_registration_);
            g_object_unref(connection);
        }
        if (error != nullptr) {
            g_error_free(error);
        }
    }
}

void BluetoothService::register_agent() {
    GError* error = nullptr;
    GDBusConnection* connection = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    if (connection == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        return;
    }
    GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kAgentIntrospection, &error);
    if (node == nullptr || node->interfaces == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        if (node != nullptr) {
            g_dbus_node_info_unref(node);
        }
        g_object_unref(connection);
        return;
    }
    static const GDBusInterfaceVTable vtable = {
        &BluetoothService::on_agent_method, nullptr, nullptr, {nullptr}};
    agent_registration_ = g_dbus_connection_register_object(
        connection, kAgentPath, node->interfaces[0], &vtable, this, nullptr, &error);
    g_dbus_node_info_unref(node);
    if (agent_registration_ == 0) {
        if (error != nullptr) {
            log::warning("No se pudo registrar el agente Bluetooth: " +
                         std::string(error->message));
            g_error_free(error);
        }
        g_object_unref(connection);
        return;
    }
    agent_path_ = kAgentPath;
    GVariant* reply = g_dbus_connection_call_sync(
        connection, kBlueZ, "/org/bluez", "org.bluez.AgentManager1", "RegisterAgent",
        g_variant_new("(os)", kAgentPath, "KeyboardDisplay"), nullptr, G_DBUS_CALL_FLAGS_NONE,
        5000, nullptr, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        log::warning("BlueZ rechazó el agente de emparejamiento: " + std::string(error->message));
        g_error_free(error);
    }
    g_object_unref(connection);
}

void BluetoothService::on_agent_method(GDBusConnection*, const gchar*,
                                       const gchar* object_path, const gchar* interface_name,
                                       const gchar* method_name, GVariant* parameters,
                                       GDBusMethodInvocation* invocation, gpointer data) {
    auto* self = static_cast<BluetoothService*>(data);
    const std::string path = object_path != nullptr ? object_path : "";
    const std::string interface = interface_name != nullptr ? interface_name : "";
    const std::string method = method_name != nullptr ? method_name : "";
    if (interface != "org.bluez.Agent1") {
        g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                              "Interfaz no soportada");
        return;
    }
    if (method == "Release" || method == "Cancel" || method == "DisplayPinCode" ||
        method == "DisplayPasskey") {
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    if (method == "RequestPinCode") {
        std::string pin;
        if (self->pin_request) {
            pin = self->pin_request(path);
        }
        if (pin.empty()) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "Emparejamiento cancelado");
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(s)", pin.c_str()));
        return;
    }
    if (method == "RequestPasskey") {
        std::string pin;
        if (self->pin_request) {
            pin = self->pin_request(path);
        }
        if (pin.empty()) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "Emparejamiento cancelado");
            return;
        }
        guint32 passkey = 0;
        try {
            passkey = static_cast<guint32>(std::stoul(pin));
        } catch (const std::exception&) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "PIN no numérico");
            return;
        }
        g_dbus_method_invocation_return_value(invocation, g_variant_new("(u)", passkey));
        return;
    }
    if (method == "RequestConfirmation") {
        const gchar* device = nullptr;
        guint32 passkey = 0;
        g_variant_get(parameters, "(&ou)", &device, &passkey);
        const bool accepted =
            self->confirm_request
                ? self->confirm_request(path, std::to_string(passkey))
                : false;
        if (!accepted) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "Confirmación rechazada");
            return;
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    if (method == "RequestAuthorization" || method == "AuthorizeService") {
        const bool accepted =
            self->confirm_request ? self->confirm_request(path, "") : false;
        if (!accepted) {
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_FAILED,
                                                  "Autorización rechazada");
            return;
        }
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Método no soportado");
    (void)self;
}

void BluetoothService::refresh() {
    if (!manager_) {
        return;
    }
    g_dbus_proxy_call(manager_->gobj(), "GetManagedObjects", nullptr, G_DBUS_CALL_FLAGS_NONE,
                      5000, nullptr, &BluetoothService::on_managed_objects,
                      new RefreshData{this, alive_});
}

void BluetoothService::on_managed_objects(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<RefreshData> context(static_cast<RefreshData*>(data));
    if (!*context->alive) {
        return;
    }
    GError* error = nullptr;
    GVariant* reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
    if (error != nullptr) {
        context->self->last_error_ = error->message;
        g_error_free(error);
        return;
    }
    BluetoothService* self = context->self;
    self->adapters_.clear();
    self->devices_.clear();
    GVariant* objects = nullptr;
    g_variant_get(reply, "(@a{oa{sa{sv}}})", &objects);
    GVariantIter* object_iter = nullptr;
    g_variant_get(objects, "a{oa{sa{sv}}}", &object_iter);
    const gchar* path = nullptr;
    GVariant* interfaces = nullptr;
    while (g_variant_iter_next(object_iter, "{o@a{sa{sv}}}", &path, &interfaces)) {
        GVariantIter* interface_iter = nullptr;
        g_variant_get(interfaces, "a{sa{sv}}", &interface_iter);
        const gchar* interface = nullptr;
        GVariant* properties = nullptr;
        while (g_variant_iter_next(interface_iter, "{s@a{sv}}", &interface, &properties)) {
            const std::string name = interface != nullptr ? interface : "";
            if (name == "org.bluez.Adapter1") {
                AdapterInfo adapter;
                adapter.path = path != nullptr ? path : "";
                adapter.name = string_property(properties, "Name");
                if (adapter.name.empty()) {
                    adapter.name = string_property(properties, "Alias");
                }
                adapter.address = string_property(properties, "Address");
                adapter.powered = bool_property(properties, "Powered");
                adapter.discoverable = bool_property(properties, "Discoverable");
                adapter.discovering = bool_property(properties, "Discovering");
                self->adapters_.push_back(adapter);
            } else if (name == "org.bluez.Device1") {
                DeviceInfo device;
                device.path = path != nullptr ? path : "";
                device.name = string_property(properties, "Alias");
                if (device.name.empty()) {
                    device.name = string_property(properties, "Name");
                }
                if (device.name.empty()) {
                    device.name = string_property(properties, "Address");
                }
                device.address = string_property(properties, "Address");
                device.icon = string_property(properties, "Icon");
                device.adapter_path = string_property(properties, "Adapter");
                device.rssi = int_property(properties, "RSSI");
                device.paired = bool_property(properties, "Paired");
                device.connected = bool_property(properties, "Connected");
                device.trusted = bool_property(properties, "Trusted");
                self->devices_.push_back(device);
            }
            if (properties != nullptr) {
                g_variant_unref(properties);
            }
        }
        g_variant_iter_free(interface_iter);
        if (interfaces != nullptr) {
            g_variant_unref(interfaces);
        }
    }
    g_variant_iter_free(object_iter);
    g_variant_unref(objects);
    g_variant_unref(reply);
    std::sort(self->devices_.begin(), self->devices_.end(),
              [](const DeviceInfo& a, const DeviceInfo& b) {
                  if (a.connected != b.connected) {
                      return a.connected;
                  }
                  if (a.paired != b.paired) {
                      return a.paired;
                  }
                  return a.name < b.name;
              });
    if (self->on_changed) {
        self->on_changed();
    }
}

bool BluetoothService::powered() const {
    return !adapters_.empty() && adapters_.front().powered;
}

bool BluetoothService::discovering() const {
    return !adapters_.empty() && adapters_.front().discovering;
}

Glib::RefPtr<Gio::DBus::Proxy> BluetoothService::adapter_proxy(const std::string& path) const {
    if (path.empty()) {
        return {};
    }
    GError* error = nullptr;
    GDBusProxy* raw = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, kBlueZ, path.c_str(),
        "org.bluez.Adapter1", nullptr, &error);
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

Glib::RefPtr<Gio::DBus::Proxy> BluetoothService::device_proxy(const std::string& path) const {
    if (path.empty()) {
        return {};
    }
    GError* error = nullptr;
    GDBusProxy* raw = g_dbus_proxy_new_for_bus_sync(
        G_BUS_TYPE_SYSTEM, G_DBUS_PROXY_FLAGS_NONE, nullptr, kBlueZ, path.c_str(),
        "org.bluez.Device1", nullptr, &error);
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

void BluetoothService::set_powered(bool powered, std::function<void(bool, std::string)> done) {
    if (adapters_.empty()) {
        if (done) {
            done(false, "No hay adaptador Bluetooth");
        }
        return;
    }
    auto proxy = adapter_proxy(adapters_.front().path);
    if (!proxy) {
        if (done) {
            done(false, "El adaptador no responde");
        }
        return;
    }
    GDBusConnection* connection = g_dbus_proxy_get_connection(proxy->gobj());
    g_dbus_connection_call(
        connection, kBlueZ, adapters_.front().path.c_str(), "org.freedesktop.DBus.Properties",
        "Set", g_variant_new("(ssv)", "org.bluez.Adapter1", "Powered",
                             g_variant_new_boolean(powered)),
        G_VARIANT_TYPE("()"), G_DBUS_CALL_FLAGS_NONE, 10000, nullptr,
        &BluetoothService::on_call_finished,
        new CallData{this, alive_, std::move(done), "Establecer alimentación"});
}

void BluetoothService::set_discovery(bool enabled, std::function<void(bool, std::string)> done) {
    if (adapters_.empty()) {
        if (done) {
            done(false, "No hay adaptador Bluetooth");
        }
        return;
    }
    auto proxy = adapter_proxy(adapters_.front().path);
    if (!proxy) {
        if (done) {
            done(false, "El adaptador no responde");
        }
        return;
    }
    g_dbus_proxy_call(proxy->gobj(), enabled ? "StartDiscovery" : "StopDiscovery", nullptr,
                      G_DBUS_CALL_FLAGS_NONE, 20000, nullptr,
                      &BluetoothService::on_call_finished,
                      new CallData{this, alive_, std::move(done), "Descubrimiento"});
}

void BluetoothService::call_device(const DeviceInfo& device, const char* method,
                                   const std::string& label,
                                   std::function<void(bool, std::string)> done) {
    auto proxy = device_proxy(device.path);
    if (!proxy) {
        if (done) {
            done(false, "El dispositivo no responde");
        }
        return;
    }
    g_dbus_proxy_call(proxy->gobj(), method, nullptr, G_DBUS_CALL_FLAGS_NONE, 60000, nullptr,
                      &BluetoothService::on_call_finished,
                      new CallData{this, alive_, std::move(done), label});
}

void BluetoothService::pair(const DeviceInfo& device,
                            std::function<void(bool, std::string)> done) {
    call_device(device, "Pair", "Emparejar", std::move(done));
}

void BluetoothService::connect_device(const DeviceInfo& device,
                                      std::function<void(bool, std::string)> done) {
    call_device(device, "Connect", "Conectar", std::move(done));
}

void BluetoothService::disconnect_device(const DeviceInfo& device,
                                         std::function<void(bool, std::string)> done) {
    call_device(device, "Disconnect", "Desconectar", std::move(done));
}

void BluetoothService::remove(const DeviceInfo& device,
                              std::function<void(bool, std::string)> done) {
    const std::string adapter = device.adapter_path.empty() && !adapters_.empty()
                                    ? adapters_.front().path
                                    : device.adapter_path;
    auto proxy = adapter_proxy(adapter);
    if (!proxy) {
        if (done) {
            done(false, "Adaptador no disponible");
        }
        return;
    }
    g_dbus_proxy_call(proxy->gobj(), "RemoveDevice", g_variant_new("(o)", device.path.c_str()),
                      G_DBUS_CALL_FLAGS_NONE, 10000, nullptr,
                      &BluetoothService::on_call_finished,
                      new CallData{this, alive_, std::move(done), "Eliminar emparejamiento"});
}

void BluetoothService::on_call_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<CallData> context(static_cast<CallData*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_proxy_call_finish(G_DBUS_PROXY(source), result, &error);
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
            log::warning("BlueZ: " + context->label + " falló: " + message);
        }
        context->self->refresh();
    }
    if (context->done) {
        context->done(ok, message);
    }
}

void BluetoothService::on_manager_signal(GDBusProxy*, gchar*, gchar* signal, GVariant*,
                                         gpointer data) {
    if (signal == nullptr) {
        return;
    }
    const std::string name(signal);
    if (name == "InterfacesAdded" || name == "InterfacesRemoved" ||
        name == "PropertiesChanged") {
        static_cast<BluetoothService*>(data)->refresh();
    }
}

} // namespace desktop::bluetooth
