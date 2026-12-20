#pragma once

#include <gdkmm/window.h>
#include <gtkmm/widget.h>

#include "desktop/common/geometry.hpp"

#include <string>
#include <vector>

namespace desktop::x11 {

/// EWMH/ICCCM helpers used by every desktop-owned surface. All operations act
/// on the real X11 window behind a GdkWindow; no private GTK API is used.
void set_dock_properties(Gdk::Window& window, const geom::Strut& strut);
void update_strut(Gdk::Window& window, const geom::Strut& strut);
void set_desktop_properties(Gdk::Window& window);
void set_popup_properties(Gdk::Window& window);
void set_skip_hints(Gdk::Window& window);
void set_sticky(Gdk::Window& window);

unsigned long xid(Gdk::Window& window);
unsigned long xid(Gtk::Widget& widget);

bool wm_running();
std::string wm_name();
bool supports(const std::string& atom_name);
bool compositor_active();

geom::Rect root_geometry();
std::vector<geom::Rect> monitor_rects();
geom::Rect monitor_workarea(int index);
int primary_monitor_index();
std::string monitor_connector_name(int index);

/// Root-window coordinate of the pointer.
bool pointer_position(int& x, int& y);

/// Sends an EWMH client message to the root window (used for desktop changes).
void send_root_message(const std::string& message_type, long value);

void set_number_of_desktops(int count);
void set_desktop_names(const std::vector<std::string>& names);

} // namespace desktop::x11
