#pragma once

#include <gdkmm/pixbuf.h>
#include <gtkmm/box.h>
#include <gtkmm/button.h>
#include <gtkmm/image.h>
#include <gtkmm/label.h>
#include <gtkmm/menu.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/separator.h>
#include <gtkmm/widget.h>
#include <gtkmm/window.h>

#include "desktop/common/geometry.hpp"

#include <functional>
#include <string>
#include <vector>

namespace desktop::ui {

Gtk::Image* symbolic(const std::string& name, int size, const std::string& color,
                     const std::string& css_class = "popup-icon");
Gtk::Image* pixbuf_image(const Glib::RefPtr<Gdk::Pixbuf>& pixbuf);
Gtk::Button* icon_button(const std::string& name, int size, const std::string& color,
                         const std::string& tooltip);
Gtk::Button* text_button(const std::string& text, const std::string& css_class);
Gtk::Label* label(const std::string& text, const std::string& css_class = "",
                  Gtk::Align align = Gtk::ALIGN_START);
Gtk::Separator* separator(Gtk::Orientation orientation, const std::string& css_class);
Gtk::MenuItem* menu_item(const std::string& text, bool enabled = true);
Gtk::MenuItem* menu_icon_item(const std::string& icon, const std::string& text,
                              const std::string& color, bool enabled = true);
Gtk::Menu* menu();
void round_popup_window(Gtk::Widget& widget, int radius);
void clear_menu(Gtk::Menu& menu);

/// Root-window rectangle of the requested monitor.
geom::Rect monitor_rect(int index);
geom::Rect monitor_workarea_rect(int index);

/// Chooses the monitor containing a point, falling back to the primary monitor.
int monitor_at(int x, int y);

/// Popup window configured as an undecorated, always-on-top, taskbar-skipping
/// surface. The caller keeps ownership.
void configure_popup(Gtk::Window& window, int width, int height);
void position_above_dock(Gtk::Window& window, int width, int height, int dock_height);
void position_below_anchor(Gtk::Window& window, Gtk::Widget& anchor, int width, int height);
void position_centered(Gtk::Window& window, int width, int height);

/// Adds/removes a GTK style class; safe for unrealized widgets.
void add_class(Gtk::Widget& widget, const std::string& css_class);
void remove_class(Gtk::Widget& widget, const std::string& css_class);

/// Card container used by the Settings Center and popups.
Gtk::Box* card(const std::string& orientation = "vertical", int spacing = 8);

/// Confirmation dialog whose destructive action is explicit.
void confirm(Gtk::Window* parent, const std::string& title, const std::string& message,
             const std::string& accept, std::function<void()> on_accept,
             const std::string& css_accept = "danger-button");

/// Cancelable countdown dialog. The action is executed when the countdown reaches
/// zero or when the user presses the accept button; pressing Cancelar (or closing
/// the dialog) stops it without executing anything.
void countdown(Gtk::Window* parent, const std::string& title, const std::string& message,
               int seconds, const std::string& accept, std::function<void()> on_finish);

/// Transient message dialog.
void alert(Gtk::Window* parent, const std::string& title, const std::string& message);

/// Runs a command asynchronously without a shell, reporting the exit status.
void spawn(const std::vector<std::string>& argv, std::function<void(bool, std::string)> done = {});

std::string human_bytes(double bytes);

} // namespace desktop::ui
