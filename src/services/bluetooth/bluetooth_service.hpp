#pragma once

#include <giomm/dbusconnection.h>
#include <giomm/dbusproxy.h>
#include <glibmm/refptr.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace desktop::bluetooth {

struct AdapterInfo {
    std::string path;
    std::string name;
    std::string address;
    bool powered{false};
    bool discoverable{false};
    bool discovering{false};
};

struct DeviceInfo {
    std::string path;
    std::string adapter_path;
    std::string name;
    std::string address;
    std::string icon;
    int rssi{0};
    bool paired{false};
    bool connected{false};
    bool trusted{false};
};

/// BlueZ client. Pairing uses the documented org.bluez.Agent1 interface; the
/// desktop exposes confirm/pin callbacks so the Settings page can display the
/// real confirmation dialogs required by the pairing agent.
class BluetoothService {
public:
    BluetoothService();
    ~BluetoothService();

    bool available() const { return static_cast<bool>(manager_); }
    std::string last_error() const { return last_error_; }

    std::function<void()> on_changed;
    std::function<bool(const std::string& device_path, const std::string& passkey)>
        confirm_request;
    std::function<std::string(const std::string& device_path)> pin_request;

    void refresh();

    const std::vector<AdapterInfo>& adapters() const { return adapters_; }
    const std::vector<DeviceInfo>& devices() const { return devices_; }

    bool powered() const;
    bool discovering() const;
    void set_powered(bool powered, std::function<void(bool, std::string)> done = {});
    void set_discovery(bool enabled, std::function<void(bool, std::string)> done = {});
    void pair(const DeviceInfo& device, std::function<void(bool, std::string)> done = {});
    void connect_device(const DeviceInfo& device,
                        std::function<void(bool, std::string)> done = {});
    void disconnect_device(const DeviceInfo& device,
                           std::function<void(bool, std::string)> done = {});
    void remove(const DeviceInfo& device, std::function<void(bool, std::string)> done = {});

private:
    void register_agent();
    Glib::RefPtr<Gio::DBus::Proxy> device_proxy(const std::string& path) const;
    Glib::RefPtr<Gio::DBus::Proxy> adapter_proxy(const std::string& path) const;
    void call_device(const DeviceInfo& device, const char* method, const std::string& label,
                     std::function<void(bool, std::string)> done);

    static void on_manager_signal(GDBusProxy*, gchar*, gchar*, GVariant*, gpointer data);
    static void on_managed_objects(GObject* source, GAsyncResult* result, gpointer data);
    static void on_call_finished(GObject* source, GAsyncResult* result, gpointer data);
    static void on_agent_method(GDBusConnection*, const gchar*, const gchar*, const gchar*,
                                const gchar*, GVariant*, GDBusMethodInvocation*, gpointer data);

    Glib::RefPtr<Gio::DBus::Proxy> manager_;
    std::vector<AdapterInfo> adapters_;
    std::vector<DeviceInfo> devices_;
    std::string last_error_;
    std::shared_ptr<bool> alive_;
    guint agent_registration_{0};
    std::string agent_path_;
};

} // namespace desktop::bluetooth
