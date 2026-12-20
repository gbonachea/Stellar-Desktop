#pragma once

#include <giomm/dbusconnection.h>
#include <glibmm/refptr.h>
#include <gtkmm/box.h>
#include <gtkmm/listbox.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/stack.h>
#include <gtkmm/window.h>

#include "desktop/common/settings.hpp"

#include <functional>
#include <map>
#include <memory>
#include <string>
#include <vector>

namespace desktop::audio {
class AudioService;
}
namespace desktop::network {
class NetworkService;
}
namespace desktop::bluetooth {
class BluetoothService;
}
namespace desktop::power {
class PowerService;
}
namespace desktop::display {
class DisplayService;
}
namespace desktop::wm {
class WindowManagerBackend;
}

namespace desktop::settings {

struct Page;

/// Native GTK Settings Center: 900x600 window with a 220 px sidebar and one
/// scrollable page per configuration area. Pages read and write the real
/// GSettings schema and query the installed services; options whose backend
/// is missing are shown disabled with an explanation.
class SettingsWindow : public Gtk::Window {
public:
    SettingsWindow();
    ~SettingsWindow() override;

    /// Registers org.desktop.Settings at /org/desktop/Settings so the panel,
    /// dock and desktop can ask for a specific page.
    void export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection);

    void show_page(const std::string& page);

private:
    void build_layout();
    void build_pages();
    void add_page(const std::string& id, std::function<Page()> build);
    void select_page(const std::string& id);
    void refresh_page(const std::string& id);
    void reset_group(const std::string& prefix, const std::string& title);

    Gtk::Box root_{Gtk::ORIENTATION_HORIZONTAL};
    Gtk::Box sidebar_box_{Gtk::ORIENTATION_VERTICAL, 0};
    Gtk::ListBox sidebar_;
    Gtk::Stack stack_;
    Gtk::ScrolledWindow scroll_;
    Settings settings_;
    std::map<std::string, std::function<Page()>> page_builders_;
    std::map<std::string, std::function<void()>> refreshers_;
    std::string current_page_{"general"};
    Glib::RefPtr<Gio::DBus::Connection> bus_;
    guint registration_{0};

    std::unique_ptr<audio::AudioService> audio_;
    std::unique_ptr<network::NetworkService> network_;
    std::unique_ptr<bluetooth::BluetoothService> bluetooth_;
    std::unique_ptr<power::PowerService> power_;
    std::unique_ptr<display::DisplayService> display_;
    std::shared_ptr<wm::WindowManagerBackend> wm_backend_;
};

} // namespace desktop::settings
