#pragma once

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/image.h>
#include <gtkmm/menu.h>
#include <gtkmm/separator.h>
#include <gtkmm/window.h>
#include <sigc++/connection.h>

#include "desktop/common/settings.hpp"
#include "desktop/common/ui.hpp"
#include "launcher/launcher.hpp"
#include "wm/wm_backend.hpp"

#include <memory>
#include <string>
#include <vector>

namespace desktop::dock {

/// Bottom dock: launcher, file manager, Settings Center, appearance, running
/// windows and trash. Window state comes from libwnck through the WM backend.
class DockWindow : public Gtk::Window {
public:
    DockWindow();
    ~DockWindow() override;

    void export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection);
    void toggle_launcher();
    void open_settings_page(const std::string& page);

private:
    struct Slot {
        std::string id;
        Gtk::Button* button{nullptr};
    };

    void build_surface();
    void rebuild_items();
    void apply_geometry();
    int effective_icon_size() const;
    geom::Rect dock_bounds() const;
    void update_strut();
    void refresh_trash_icon();
    void refresh_window_state();
    void update_visibility();
    void place();

    void activate_slot(const std::string& id, bool new_window);
    void toggle_window(unsigned long xid);
    void show_slot_menu(const std::string& id, const GdkEvent* event);
    void open_launcher();
    void select_window(const std::vector<wm::WindowInfo>& windows, const GdkEvent* event);
    void empty_trash();
    void trash_uris(const std::vector<std::string>& uris);
    void request_settings(const std::string& page);

    bool window_matches(const wm::WindowInfo& window, const std::string& id) const;
    std::vector<wm::WindowInfo> windows_for(const std::string& id) const;
    std::optional<wm::WindowInfo> active_window() const;
    bool fullscreen_window() const;
    bool window_overlaps_dock() const;

    void reveal(bool animate);
    void conceal(bool animate);
    bool pointer_near_dock() const;
    bool pointer_on_dock() const;
    bool on_enter(GdkEventCrossing* event);
    bool on_leave(GdkEventCrossing* event);
    bool on_button_press(GdkEventButton* event);

    Settings settings_;
    std::shared_ptr<wm::WindowManagerBackend> wm_;
    std::unique_ptr<launcher::LauncherWindow> launcher_;

    Gtk::Box base_{Gtk::ORIENTATION_VERTICAL, 0};
    Gtk::Box surface_{Gtk::ORIENTATION_HORIZONTAL, 0};
    Gtk::Box items_{Gtk::ORIENTATION_HORIZONTAL, 0};
    Gtk::Box side_spacer_{Gtk::ORIENTATION_VERTICAL, 0};
    Gtk::Separator separator_;
    Gtk::Button trash_button_;
    Gtk::Image* trash_image_{nullptr};
    std::vector<wm::WindowInfo> displayed_windows_;
    std::vector<std::pair<Gtk::Box*, std::vector<unsigned long>>> indicators_;

    sigc::connection hide_connection_;
    sigc::connection slide_connection_;
    sigc::connection trash_connection_;
    sigc::connection windows_connection_;
    int slide_step_{0};
    int slide_from_{0};
    int slide_to_{0};
    bool revealed_{true};
    bool autohide_{false};
    bool overlapped_{false};
    bool destroyed_{false};
};

} // namespace desktop::dock
