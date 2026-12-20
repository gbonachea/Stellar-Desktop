#pragma once

#include <giomm/dbusproxy.h>
#include <glibmm/refptr.h>

#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace desktop::network {

struct WifiNetwork {
    std::string ssid;
    int strength{0};
    bool secured{false};
    std::string security;
    std::string ap_path;
    std::string device_path;
    bool active{false};
};

struct SavedConnection {
    std::string id;
    std::string uuid;
    std::string type;
    bool active{false};
    std::string ip4;
};

struct IpInfo {
    std::string address;
    std::string gateway;
};

/// NetworkManager client using the documented D-Bus API. All mutating calls
/// are asynchronous; refresh requests are coalesced through an idle callback.
class NetworkService {
public:
    NetworkService();
    ~NetworkService();

    NetworkService(const NetworkService&) = delete;
    NetworkService& operator=(const NetworkService&) = delete;

    bool available() const { return static_cast<bool>(manager_); }
    std::string last_error() const { return last_error_; }

    std::function<void()> on_changed;

    void refresh();

    bool networking_enabled() const;
    bool wifi_enabled() const;
    bool wifi_hardware_enabled() const;
    bool wifi_device_present() const { return !wireless_path_.empty(); }
    bool wired_connected() const;
    IpInfo ip_info() const;

    const std::vector<WifiNetwork>& networks() const { return networks_; }
    std::vector<SavedConnection> saved_connections() const;

    void set_wifi_enabled(bool enabled, std::function<void(bool, std::string)> done = {});
    void request_scan();
    void connect_to(const WifiNetwork& network, const std::string& psk,
                    std::function<void(bool, std::string)> done = {});
    void disconnect_active(std::function<void(bool, std::string)> done = {});
    void forget(const std::string& uuid, std::function<void(bool, std::string)> done = {});

private:
    void initialize();
    void read_devices();
    void refresh_access_points();
    void notify();
    void schedule_refresh();
    void set_manager_property(const char* name, GVariant* value,
                              std::function<void(bool, std::string)> done);
    std::string active_connection_uuid() const;
    Glib::RefPtr<Gio::DBus::Proxy> proxy_for(const std::string& path,
                                             const std::string& interface) const;

    static void on_proxy_signal(GDBusProxy* proxy, gchar* sender, gchar* signal,
                                GVariant* parameters, gpointer data);
    static void on_properties_changed(GDBusProxy* proxy, GVariant* changed,
                                      GStrv invalidated, gpointer data);
    static gboolean on_idle(gpointer data);
    static void on_access_points(GObject* source, GAsyncResult* result, gpointer data);
    static void on_call_finished(GObject* source, GAsyncResult* result, gpointer data);

    Glib::RefPtr<Gio::DBus::Proxy> manager_;
    Glib::RefPtr<Gio::DBus::Proxy> settings_;
    Glib::RefPtr<Gio::DBus::Proxy> wireless_;
    std::vector<Glib::RefPtr<Gio::DBus::Proxy>> devices_;
    std::string wireless_path_;
    std::string wired_path_;
    std::vector<std::string> device_paths_;
    std::vector<WifiNetwork> networks_;
    std::string last_error_;
    std::shared_ptr<bool> alive_;
    guint idle_source_{0};
    int pending_ap_requests_{0};
};

} // namespace desktop::network
