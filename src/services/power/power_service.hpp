#pragma once

#include <giomm/dbusproxy.h>
#include <glibmm/refptr.h>

#include <functional>
#include <string>
#include <vector>

namespace desktop::power {

struct BatteryInfo {
    bool present{false};
    int percentage{0};
    int state{0};
    double time_to_empty{0.0};
    double time_to_full{0.0};
};

class PowerService {
public:
    PowerService();
    ~PowerService();

    std::function<void()> on_changed;
    void refresh();

    const BatteryInfo& battery() const { return battery_; }

    std::string can(const std::string& action);
    void request_action(const std::string& action, bool interactive,
                        std::function<void(bool, const std::string&)> done);

    bool profiles_available() const { return static_cast<bool>(profiles_proxy_); }
    std::string active_profile();
    std::vector<std::string> profiles();
    void set_profile(const std::string& profile,
                     std::function<void(bool, const std::string&)> done);

    bool brightness_available() const { return !backlight_device_.empty(); }
    std::string brightness_device() const { return backlight_device_; }
    int brightness() const { return brightness_value_; }
    int brightness_max() const { return brightness_max_; }
    void set_brightness(int value, std::function<void(bool, const std::string&)> done);

private:
    static void on_properties_changed(GDBusProxy* proxy, GVariant* changed, GStrv invalidated,
                                      gpointer data);
    void connect_upower();
    void connect_profiles();
    void read_brightness();
    Glib::RefPtr<Gio::DBus::Proxy> create_proxy(const std::string& name, const std::string& path,
                                                const std::string& interface);
    void call_action(const std::string& method, bool interactive,
                     std::function<void(bool, const std::string&)> done);

    Glib::RefPtr<Gio::DBus::Proxy> upower_;
    Glib::RefPtr<Gio::DBus::Proxy> logind_;
    Glib::RefPtr<Gio::DBus::Proxy> profiles_proxy_;
    BatteryInfo battery_;
    std::string backlight_device_;
    int brightness_value_{0};
    int brightness_max_{0};
    gulong upower_handler_{0};
};

} // namespace desktop::power
