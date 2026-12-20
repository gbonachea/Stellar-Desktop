#include "x11.hpp"

#include <gdk/gdkx.h>
#include <gtkmm/window.h>
#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <gdkmm/screen.h>

#include <X11/Xatom.h>
#include <X11/Xlib.h>
#include <X11/extensions/Xrandr.h>

#include <algorithm>
#include <map>
#include <unordered_map>

namespace desktop::x11 {

namespace {

Display* display() {
    GdkDisplay* gdk_display = gdk_display_get_default();
    return gdk_display != nullptr ? GDK_DISPLAY_XDISPLAY(gdk_display) : nullptr;
}

Window root_window() {
    Display* dpy = display();
    return dpy != nullptr ? DefaultRootWindow(dpy) : 0;
}

Atom atom(const char* name) {
    static std::unordered_map<std::string, Atom> cache;
    const auto found = cache.find(name);
    if (found != cache.end()) {
        return found->second;
    }
    Display* dpy = display();
    if (dpy == nullptr) {
        return None;
    }
    const Atom value = XInternAtom(dpy, name, False);
    cache.emplace(name, value);
    return value;
}

void replace_cardinals(Window window, const char* property, const std::vector<long>& values) {
    Display* dpy = display();
    if (dpy == nullptr || window == 0) {
        return;
    }
    XChangeProperty(dpy, window, atom(property), XA_CARDINAL, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(values.data()),
                    static_cast<int>(values.size()));
}

void replace_atoms(Window window, const char* property, const std::vector<Atom>& values) {
    Display* dpy = display();
    if (dpy == nullptr || window == 0) {
        return;
    }
    XChangeProperty(dpy, window, atom(property), XA_ATOM, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(values.data()),
                    static_cast<int>(values.size()));
}

void replace_window(Window window, const char* property, Window value) {
    Display* dpy = display();
    if (dpy == nullptr || window == 0) {
        return;
    }
    XChangeProperty(dpy, window, atom(property), XA_WINDOW, 32, PropModeReplace,
                    reinterpret_cast<const unsigned char*>(&value), 1);
}

} // namespace

unsigned long xid(Gdk::Window& window) {
    return gdk_x11_window_get_xid(window.gobj());
}

unsigned long xid(Gtk::Widget& widget) {
    Glib::RefPtr<Gdk::Window> window = widget.get_window();
    if (!window) {
        return 0;
    }
    return gdk_x11_window_get_xid(window->gobj());
}

void set_dock_properties(Gdk::Window& window, const geom::Strut& strut) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_atoms(id, "_NET_WM_WINDOW_TYPE", {atom("_NET_WM_WINDOW_TYPE_DOCK")});
    replace_atoms(id, "_NET_WM_STATE",
                  {atom("_NET_WM_STATE_STICKY"), atom("_NET_WM_STATE_SKIP_TASKBAR"),
                   atom("_NET_WM_STATE_SKIP_PAGER")});
    replace_cardinals(id, "_NET_WM_DESKTOP", {0xFFFFFFFFL});
    update_strut(window, strut);
}

void update_strut(Gdk::Window& window, const geom::Strut& strut) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_cardinals(id, "_NET_WM_STRUT", {strut.left, strut.right, strut.top, strut.bottom});
    replace_cardinals(id, "_NET_WM_STRUT_PARTIAL",
                      {strut.left, strut.right, strut.top, strut.bottom,
                       strut.left_start_y, strut.left_end_y, strut.right_start_y,
                       strut.right_end_y, strut.top_start_x, strut.top_end_x,
                       strut.bottom_start_x, strut.bottom_end_x});
}

void set_desktop_properties(Gdk::Window& window) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_atoms(id, "_NET_WM_WINDOW_TYPE", {atom("_NET_WM_WINDOW_TYPE_DESKTOP")});
    replace_atoms(id, "_NET_WM_STATE",
                  {atom("_NET_WM_STATE_STICKY"), atom("_NET_WM_STATE_SKIP_TASKBAR"),
                   atom("_NET_WM_STATE_SKIP_PAGER"), atom("_NET_WM_STATE_BELOW")});
    replace_cardinals(id, "_NET_WM_DESKTOP", {0xFFFFFFFFL});
}

void set_popup_properties(Gdk::Window& window) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_atoms(id, "_NET_WM_WINDOW_TYPE", {atom("_NET_WM_WINDOW_TYPE_POPUP_MENU")});
    replace_atoms(id, "_NET_WM_STATE",
                  {atom("_NET_WM_STATE_SKIP_TASKBAR"), atom("_NET_WM_STATE_SKIP_PAGER")});
    replace_cardinals(id, "_NET_WM_DESKTOP", {0xFFFFFFFFL});
}

void set_skip_hints(Gdk::Window& window) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_atoms(id, "_NET_WM_STATE",
                  {atom("_NET_WM_STATE_SKIP_TASKBAR"), atom("_NET_WM_STATE_SKIP_PAGER")});
}

void set_sticky(Gdk::Window& window) {
    const Window id = xid(window);
    if (id == 0) {
        return;
    }
    replace_cardinals(id, "_NET_WM_DESKTOP", {0xFFFFFFFFL});
    replace_atoms(id, "_NET_WM_STATE", {atom("_NET_WM_STATE_STICKY")});
}

bool wm_running() {
    Display* dpy = display();
    if (dpy == nullptr) {
        return false;
    }
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    const Atom check = atom("_NET_SUPPORTING_WM_CHECK");
    const int status = XGetWindowProperty(dpy, root_window(), check, 0, 1, False, XA_WINDOW, &type,
                                          &format, &count, &remaining, &data);
    if (status != Success || data == nullptr || count == 0) {
        if (data != nullptr) {
            XFree(data);
        }
        return false;
    }
    const Window wm_window = *reinterpret_cast<Window*>(data);
    XFree(data);
    return wm_window != 0;
}

std::string wm_name() {
    Display* dpy = display();
    if (dpy == nullptr) {
        return {};
    }
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, root_window(), atom("_NET_SUPPORTING_WM_CHECK"), 0, 1, False,
                           XA_WINDOW, &type, &format, &count, &remaining, &data) != Success ||
        data == nullptr || count == 0) {
        if (data != nullptr) {
            XFree(data);
        }
        return {};
    }
    const Window wm_window = *reinterpret_cast<Window*>(data);
    XFree(data);

    Atom name_type = None;
    unsigned char* name_data = nullptr;
    if (XGetWindowProperty(dpy, wm_window, atom("_NET_WM_NAME"), 0, 1024, False, atom("UTF8_STRING"),
                           &name_type, &format, &count, &remaining, &name_data) != Success ||
        name_data == nullptr) {
        return {};
    }
    std::string name(reinterpret_cast<char*>(name_data), count);
    XFree(name_data);
    return name;
}

bool supports(const std::string& atom_name) {
    Display* dpy = display();
    if (dpy == nullptr) {
        return false;
    }
    Atom type = None;
    int format = 0;
    unsigned long count = 0;
    unsigned long remaining = 0;
    unsigned char* data = nullptr;
    if (XGetWindowProperty(dpy, root_window(), atom("_NET_SUPPORTED"), 0, 4096, False, XA_ATOM,
                           &type, &format, &count, &remaining, &data) != Success ||
        data == nullptr) {
        return false;
    }
    const Atom* atoms = reinterpret_cast<Atom*>(data);
    const Atom wanted = atom(atom_name.c_str());
    bool found = false;
    for (unsigned long i = 0; i < count; ++i) {
        if (atoms[i] == wanted) {
            found = true;
            break;
        }
    }
    XFree(data);
    return found;
}

bool compositor_active() {
    Display* dpy = display();
    if (dpy == nullptr) {
        return false;
    }
    const int screen = DefaultScreen(dpy);
    char buffer[64];
    g_snprintf(buffer, sizeof(buffer), "_NET_WM_CM_S%d", screen);
    return XGetSelectionOwner(dpy, atom(buffer)) != None;
}

geom::Rect root_geometry() {
    Display* dpy = display();
    if (dpy == nullptr) {
        return {};
    }
    const int screen = DefaultScreen(dpy);
    return geom::Rect{0, 0, DisplayWidth(dpy, screen), DisplayHeight(dpy, screen)};
}

std::vector<geom::Rect> monitor_rects() {
    std::vector<geom::Rect> rects;
    auto display_obj = Gdk::Display::get_default();
    if (!display_obj) {
        return rects;
    }
    const int count = display_obj->get_n_monitors();
    for (int i = 0; i < count; ++i) {
        auto monitor = display_obj->get_monitor(i);
        Gdk::Rectangle geometry;
        monitor->get_geometry(geometry);
        rects.push_back(geom::from_gdk(geometry));
    }
    return rects;
}

geom::Rect monitor_workarea(int index) {
    auto display_obj = Gdk::Display::get_default();
    if (!display_obj) {
        return {};
    }
    if (index < 0 || index >= display_obj->get_n_monitors()) {
        index = primary_monitor_index();
    }
    auto monitor = display_obj->get_monitor(index);
    if (!monitor) {
        return {};
    }
    Gdk::Rectangle workarea;
    monitor->get_workarea(workarea);
    return geom::from_gdk(workarea);
}

int primary_monitor_index() {
    auto display_obj = Gdk::Display::get_default();
    if (!display_obj) {
        return 0;
    }
    auto primary = display_obj->get_primary_monitor();
    if (primary) {
        for (int i = 0; i < display_obj->get_n_monitors(); ++i) {
            if (display_obj->get_monitor(i) == primary) {
                return i;
            }
        }
    }
    return display_obj->get_n_monitors() > 0 ? 0 : -1;
}

std::string monitor_connector_name(int index) {
    Display* dpy = display();
    auto display_obj = Gdk::Display::get_default();
    if (dpy == nullptr || !display_obj) {
        return "MONITOR" + std::to_string(index);
    }
    if (index < 0 || index >= display_obj->get_n_monitors()) {
        index = primary_monitor_index();
    }
    auto monitor = display_obj->get_monitor(index);
    if (!monitor) {
        return "MONITOR" + std::to_string(index);
    }
    Gdk::Rectangle geometry;
    monitor->get_geometry(geometry);

    XRRScreenResources* resources = XRRGetScreenResourcesCurrent(dpy, root_window());
    if (resources == nullptr) {
        return "MONITOR" + std::to_string(index);
    }
    std::string name = "MONITOR" + std::to_string(index);
    for (int i = 0; i < resources->noutput; ++i) {
        XRROutputInfo* output = XRRGetOutputInfo(dpy, resources, resources->outputs[i]);
        if (output == nullptr) {
            continue;
        }
        if (output->crtc != None) {
            XRRCrtcInfo* crtc = XRRGetCrtcInfo(dpy, resources, output->crtc);
            if (crtc != nullptr) {
                if (crtc->x == geometry.get_x() && crtc->y == geometry.get_y() &&
                    static_cast<int>(crtc->width) == geometry.get_width() &&
                    static_cast<int>(crtc->height) == geometry.get_height()) {
                    name = output->name;
                }
                XRRFreeCrtcInfo(crtc);
            }
        }
        XRRFreeOutputInfo(output);
        if (name != "MONITOR" + std::to_string(index)) {
            break;
        }
    }
    XRRFreeScreenResources(resources);
    return name;
}

bool pointer_position(int& x, int& y) {
    Display* dpy = display();
    if (dpy == nullptr) {
        return false;
    }
    Window root = 0;
    Window child = 0;
    int root_x = 0;
    int root_y = 0;
    int win_x = 0;
    int win_y = 0;
    unsigned int mask = 0;
    if (!XQueryPointer(dpy, root_window(), &root, &child, &root_x, &root_y, &win_x, &win_y, &mask)) {
        return false;
    }
    x = root_x;
    y = root_y;
    return true;
}

void set_number_of_desktops(int count) {
    Display* dpy = display();
    if (dpy == nullptr) {
        return;
    }
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = root_window();
    event.xclient.message_type = atom("_NET_NUMBER_OF_DESKTOPS");
    event.xclient.format = 32;
    event.xclient.data.l[0] = count;
    event.xclient.data.l[1] = CurrentTime;
    XSendEvent(dpy, root_window(), False, SubstructureRedirectMask | SubstructureNotifyMask,
               &event);
    XFlush(dpy);
}

void set_desktop_names(const std::vector<std::string>& names) {
    Display* dpy = display();
    if (dpy == nullptr) {
        return;
    }
    std::string payload;
    for (const std::string& name : names) {
        payload += name;
        payload.push_back('\0');
    }
    XChangeProperty(dpy, root_window(), atom("_NET_DESKTOP_NAMES"), atom("UTF8_STRING"), 8,
                    PropModeReplace, reinterpret_cast<const unsigned char*>(payload.data()),
                    static_cast<int>(payload.size()));
    XFlush(dpy);
}

void send_root_message(const std::string& message_type, long value) {
    Display* dpy = display();
    if (dpy == nullptr) {
        return;
    }
    XEvent event{};
    event.xclient.type = ClientMessage;
    event.xclient.window = root_window();
    event.xclient.message_type = atom(message_type.c_str());
    event.xclient.format = 32;
    event.xclient.data.l[0] = value;
    event.xclient.data.l[1] = CurrentTime;
    event.xclient.data.l[2] = 0;
    event.xclient.data.l[3] = 0;
    event.xclient.data.l[4] = 0;
    XSendEvent(dpy, root_window(), False, SubstructureRedirectMask | SubstructureNotifyMask,
               &event);
    XFlush(dpy);
}

} // namespace desktop::x11
