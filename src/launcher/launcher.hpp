#pragma once

#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/entry.h>
#include <gtkmm/flowbox.h>
#include <gtkmm/label.h>
#include <gtkmm/radiobutton.h>
#include <gtkmm/scrolledwindow.h>
#include <gtkmm/window.h>
#include <sigc++/connection.h>
#include <sigc++/signal.h>

#include "desktop/common/settings.hpp"
#include "desktop/common/xdg.hpp"

#include <string>
#include <vector>

namespace desktop::launcher {

/// Application menu shared by the panel logo and the dock launcher. It is a
/// single GTK window per process and closes on Escape, focus loss or a click
/// outside its own popup menus.
class LauncherWindow : public Gtk::Window {
public:
    LauncherWindow();
    ~LauncherWindow() override;

    void open_menu(int dock_height, const std::string& edge = "bottom", int monitor = -1);
    void close_menu();
    bool is_open() const;

    sigc::signal<void()>& signal_closed() { return closed_; }

private:
    void build();
    void load_categories();
    void apply_filter();
    void select_category(const std::string& category);
    void activate(const xdg::AppEntry& entry);
    void show_context_menu(const xdg::AppEntry& entry, const GdkEvent* event);
    void toggle_favorite(const std::string& id);
    void toggle_pinned(const std::string& id);
    void show_info(const xdg::AppEntry& entry);
    void fade_in();
    void fade_out();
    void grab_pointer();
    void release_pointer();
    bool on_key_press(GdkEventKey* event);
    bool on_focus_out(GdkEventFocus* event);

    Settings settings_;
    std::vector<xdg::AppEntry> apps_;
    std::string category_{"all"};
    Gtk::Box root_{Gtk::ORIENTATION_VERTICAL, 10};
    Gtk::Entry search_;
    Gtk::Box category_box_{Gtk::ORIENTATION_VERTICAL, 2};
    Gtk::ScrolledWindow scroll_;
    Gtk::FlowBox grid_;
    Gtk::Label empty_label_;
    sigc::connection fade_connection_;
    sigc::signal<void()> closed_;
    int fade_step_{0};
    bool closing_{false};
    bool menu_open_{false};
    GdkSeat* grabbed_seat_{nullptr};
};

} // namespace desktop::launcher
