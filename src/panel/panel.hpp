#pragma once

#include <giomm/dbusconnection.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/calendar.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/menu.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/scale.h>
#include <gtkmm/separator.h>
#include <gtkmm/switch.h>
#include <gtkmm/window.h>
#include <sigc++/connection.h>

#include "desktop/common/settings.hpp"
#include "desktop/common/ui.hpp"
#include "launcher/launcher.hpp"
#include "services/audio/audio_service.hpp"
#include "services/network/network_service.hpp"
#include "services/power/power_service.hpp"
#include "wm/wm_backend.hpp"

#include <memory>
#include <string>

namespace desktop::panel {

class PanelPopup : public Gtk::Window {
public:
    PanelPopup(Gtk::Window& panel, Gtk::Button& anchor, const std::string& title);
    void set_content(Gtk::Widget& content);
    void popup();

private:
    Gtk::Window& panel_;
    Gtk::Button& anchor_;
    Gtk::ScrolledWindow scroll_;
    GdkSeat* grabbed_seat_{nullptr};
};

class PanelWindow : public Gtk::Window {
public:
    PanelWindow();
    ~PanelWindow() override;

    void export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection);

    void toggle_launcher();
    void adjust_volume(double delta);
    void toggle_mute();
    bool launcher_visible() const;

private:
    void build_layout();
    void place_on_monitor();
    bool on_map_event(GdkEventAny* event);
    bool on_configure_event(GdkEventConfigure* event);
    void refresh_clock();
    void refresh_logo();
    void refresh_indicators();
    void refresh_battery();
    void update_strut();

    void show_logo_menu(const GdkEvent* event, bool secondary);
    void open_accounts();
    void show_power_menu(const GdkEvent* event);
    void show_calendar();
    void show_notifications();
    void show_network();
    void show_volume();
    void show_battery();

    void build_network_popover();
    void build_volume_popover();
    void build_battery_popover();
    void build_calendar_popover();
    void build_notifications_popover();
    void refresh_network_popover();
    void refresh_volume_popover();
    void refresh_battery_popover();
    void refresh_calendar_popover();

    void connect_network(const network::WifiNetwork& network);
    void prompt_password(const network::WifiNetwork& network);
    void run_command_dialog();
    void show_about();
    void choose_logo();
    void open_settings(const std::string& page);
    void power_action(const std::string& action);
    void confirm_power(const std::string& action);
    void countdown_action(const std::string& title, const std::string& message,
                          const std::string& method);
    void call_session(const std::string& method,
                      std::function<void(bool, std::string)> done);
    void request_system_action(const std::string& action);

    Settings settings_;
    audio::AudioService audio_;
    network::NetworkService network_;
    power::PowerService power_;
    std::shared_ptr<wm::WindowManagerBackend> wm_;
    std::unique_ptr<launcher::LauncherWindow> launcher_;
    Glib::RefPtr<Gio::DBus::Connection> connection_;

    Gtk::Box root_{Gtk::ORIENTATION_HORIZONTAL, 0};
    Gtk::Box left_{Gtk::ORIENTATION_HORIZONTAL, 12};
    Gtk::Box right_{Gtk::ORIENTATION_HORIZONTAL, 18};
    Gtk::Button logo_button_;
    Gtk::Separator sep_left_;
    Gtk::Button time_button_;
    Gtk::Label time_label_;
    Gtk::Button notifications_button_;
    Gtk::Button wifi_button_;
    Gtk::Image* wifi_image_{nullptr};
    Gtk::Button volume_button_;
    Gtk::Image* volume_image_{nullptr};
    Gtk::Button battery_button_;
    Gtk::Image* battery_image_{nullptr};
    Gtk::Separator sep_right_;
    Gtk::Button power_button_;

    std::unique_ptr<PanelPopup> network_popover_;
    Gtk::Box* network_content_{nullptr};
    Gtk::Switch* wifi_switch_{nullptr};
    Gtk::Label* network_status_{nullptr};
    Gtk::Box* network_list_{nullptr};
    Gtk::Box* saved_list_{nullptr};

    std::unique_ptr<PanelPopup> volume_popover_;
    Gtk::Box* volume_content_{nullptr};
    Gtk::Scale* output_slider_{nullptr};
    Gtk::Button* output_mute_{nullptr};
    Gtk::Box* output_devices_{nullptr};
    Gtk::Scale* input_slider_{nullptr};
    Gtk::Button* input_mute_{nullptr};
    Gtk::Box* input_devices_{nullptr};
    Gtk::Box* streams_box_{nullptr};

    std::unique_ptr<PanelPopup> battery_popover_;
    Gtk::Box* battery_content_{nullptr};

    std::unique_ptr<PanelPopup> calendar_popover_;
    std::unique_ptr<PanelPopup> notifications_popover_;
    Gtk::Calendar* calendar_{nullptr};
    Gtk::Box* history_box_{nullptr};

    sigc::connection minute_connection_;
    bool updating_{false};
};

} // namespace desktop::panel
