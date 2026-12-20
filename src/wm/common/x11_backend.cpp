#include "x11_backend.hpp"

#include "../../platform/x11/x11.hpp"

#include <gdk/gdkx.h>

#include <algorithm>

namespace desktop::wm {

namespace {

void on_stacking_changed(WnckScreen*, gpointer data) {
    static_cast<X11WindowManagerBackend*>(data)->signal_windows_changed()();
}

void on_window_event(WnckScreen*, WnckWindow*, gpointer data) {
    auto* backend = static_cast<X11WindowManagerBackend*>(data);
    backend->signal_windows_changed()();
}

void on_active_changed(WnckScreen*, WnckWindow*, gpointer data) {
    auto* backend = static_cast<X11WindowManagerBackend*>(data);
    backend->signal_active_changed()();
    backend->signal_windows_changed()();
}

void on_workspace_changed(WnckScreen*, WnckWorkspace*, gpointer data) {
    auto* backend = static_cast<X11WindowManagerBackend*>(data);
    backend->signal_workspaces_changed()();
}

} // namespace

X11WindowManagerBackend::X11WindowManagerBackend() {
    wnck_set_client_type(WNCK_CLIENT_TYPE_PAGER);
    screen_ = wnck_screen_get_default();
    if (screen_ == nullptr) {
        return;
    }
    handlers_.push_back(g_signal_connect(screen_, "window-opened", G_CALLBACK(on_window_event), this));
    handlers_.push_back(g_signal_connect(screen_, "window-closed", G_CALLBACK(on_window_event), this));
    handlers_.push_back(g_signal_connect(screen_, "window-stacking-changed",
                                         G_CALLBACK(on_stacking_changed), this));
    handlers_.push_back(g_signal_connect(screen_, "active-window-changed",
                                         G_CALLBACK(on_active_changed), this));
    handlers_.push_back(g_signal_connect(screen_, "active-workspace-changed",
                                         G_CALLBACK(on_workspace_changed), this));
    handlers_.push_back(g_signal_connect(screen_, "workspace-created",
                                         G_CALLBACK(on_workspace_changed), this));
    handlers_.push_back(g_signal_connect(screen_, "workspace-destroyed",
                                         G_CALLBACK(on_workspace_changed), this));
    wnck_screen_force_update(screen_);
}

X11WindowManagerBackend::~X11WindowManagerBackend() {
    if (screen_ != nullptr) {
        for (gulong handler : handlers_) {
            g_signal_handler_disconnect(screen_, handler);
        }
    }
}

bool X11WindowManagerBackend::running() const {
    return x11::wm_running();
}

Capabilities X11WindowManagerBackend::capabilities() const {
    Capabilities caps;
    caps.ewmh = x11::supports("_NET_SUPPORTED") && !x11::wm_name().empty();
    caps.virtual_desktops = x11::supports("_NET_NUMBER_OF_DESKTOPS") &&
                            x11::supports("_NET_CURRENT_DESKTOP");
    caps.window_states = x11::supports("_NET_WM_STATE") &&
                         x11::supports("_NET_WM_STATE_MAXIMIZED_VERT") &&
                         x11::supports("_NET_WM_STATE_MAXIMIZED_HORZ");
    caps.compositing = x11::compositor_active();
    return caps;
}

WnckWindow* X11WindowManagerBackend::find(unsigned long xid) const {
    return wnck_window_get(static_cast<gulong>(xid));
}

WindowInfo X11WindowManagerBackend::describe(WnckWindow* window) {
    WindowInfo info;
    if (window == nullptr) {
        return info;
    }
    info.xid = wnck_window_get_xid(window);
    const char* name = wnck_window_get_name(window);
    info.title = name != nullptr ? name : "";
    const char* wm_class = wnck_window_get_class_group_name(window);
    info.wm_class = wm_class != nullptr ? wm_class : "";
    const char* instance = wnck_window_get_class_instance_name(window);
    info.wm_instance = instance != nullptr ? instance : "";
    info.pid = wnck_window_get_pid(window);
    WnckWorkspace* workspace = wnck_window_get_workspace(window);
    info.workspace = workspace != nullptr ? wnck_workspace_get_number(workspace) : -1;
    info.minimized = wnck_window_is_minimized(window) != FALSE;
    info.maximized = wnck_window_is_maximized(window) != FALSE;
    info.active = wnck_window_is_active(window) != FALSE;
    info.fullscreen = wnck_window_is_fullscreen(window) != FALSE;
    info.skip_tasklist = wnck_window_is_skip_tasklist(window) != FALSE;
    int x = 0;
    int y = 0;
    int width = 0;
    int height = 0;
    wnck_window_get_geometry(window, &x, &y, &width, &height);
    info.geometry = geom::Rect{x, y, width, height};
    GdkPixbuf* icon = wnck_window_get_icon(window);
    if (icon != nullptr) {
        info.icon = Glib::wrap(icon, true);
    }
    return info;
}

std::vector<WindowInfo> X11WindowManagerBackend::windows() {
    std::vector<WindowInfo> out;
    if (screen_ == nullptr) {
        return out;
    }
    for (GList* item = wnck_screen_get_windows(screen_); item != nullptr; item = item->next) {
        auto* window = WNCK_WINDOW(item->data);
        const WnckWindowType type = wnck_window_get_window_type(window);
        if (type == WNCK_WINDOW_DESKTOP || type == WNCK_WINDOW_DOCK ||
            wnck_window_is_skip_tasklist(window) != FALSE) {
            continue;
        }
        out.push_back(describe(window));
    }
    return out;
}

std::optional<WindowInfo> X11WindowManagerBackend::active_window() {
    if (screen_ == nullptr) {
        return std::nullopt;
    }
    WnckWindow* window = wnck_screen_get_active_window(screen_);
    if (window == nullptr) {
        return std::nullopt;
    }
    return describe(window);
}

bool X11WindowManagerBackend::activate(unsigned long xid) {
    WnckWindow* window = find(xid);
    if (window == nullptr) {
        return false;
    }
    guint32 timestamp = gtk_get_current_event_time();
    if (timestamp == GDK_CURRENT_TIME) {
        timestamp = gdk_x11_get_server_time(gdk_get_default_root_window());
    }
    if (wnck_window_is_minimized(window) != FALSE) {
        wnck_window_unminimize(window, timestamp);
    }
    wnck_window_activate(window, timestamp);
    return true;
}

bool X11WindowManagerBackend::minimize(unsigned long xid) {
    WnckWindow* window = find(xid);
    if (window == nullptr) {
        return false;
    }
    wnck_window_minimize(window);
    return true;
}

bool X11WindowManagerBackend::maximize(unsigned long xid) {
    WnckWindow* window = find(xid);
    if (window == nullptr) {
        return false;
    }
    wnck_window_maximize(window);
    return true;
}

bool X11WindowManagerBackend::restore(unsigned long xid) {
    WnckWindow* window = find(xid);
    if (window == nullptr) {
        return false;
    }
    if (wnck_window_is_maximized(window) != FALSE) {
        wnck_window_unmaximize(window);
    }
    if (wnck_window_is_minimized(window) != FALSE) {
        wnck_window_unminimize(window, 0);
    }
    return true;
}

bool X11WindowManagerBackend::close(unsigned long xid) {
    WnckWindow* window = find(xid);
    if (window == nullptr) {
        return false;
    }
    wnck_window_close(window, 0);
    return true;
}

int X11WindowManagerBackend::workspace_count() {
    if (screen_ == nullptr) {
        return 0;
    }
    return wnck_screen_get_workspace_count(screen_);
}

int X11WindowManagerBackend::current_workspace() {
    if (screen_ == nullptr) {
        return 0;
    }
    WnckWorkspace* workspace = wnck_screen_get_active_workspace(screen_);
    return workspace != nullptr ? wnck_workspace_get_number(workspace) : 0;
}

bool X11WindowManagerBackend::set_current_workspace(int index) {
    if (screen_ == nullptr || index < 0 || index >= workspace_count()) {
        return false;
    }
    WnckWorkspace* workspace = wnck_screen_get_workspace(screen_, index);
    if (workspace == nullptr) {
        return false;
    }
    wnck_workspace_activate(workspace, 0);
    return true;
}

std::vector<std::string> X11WindowManagerBackend::workspace_names() {
    std::vector<std::string> names;
    if (screen_ == nullptr) {
        return names;
    }
    const int count = wnck_screen_get_workspace_count(screen_);
    for (int i = 0; i < count; ++i) {
        WnckWorkspace* workspace = wnck_screen_get_workspace(screen_, i);
        const char* name = workspace != nullptr ? wnck_workspace_get_name(workspace) : nullptr;
        names.emplace_back(name != nullptr ? name : "");
    }
    return names;
}

bool X11WindowManagerBackend::set_workspace_count(int count) {
    if (count < 1) {
        return false;
    }
    x11::set_number_of_desktops(count);
    return true;
}

bool X11WindowManagerBackend::set_workspace_names(const std::vector<std::string>& names) {
    x11::set_desktop_names(names);
    return true;
}

BackendConfig X11WindowManagerBackend::read_config() {
    BackendConfig config;
    config.compositing = x11::compositor_active();
    config.detail = "Configuración no expuesta por este gestor de ventanas";
    return config;
}

bool X11WindowManagerBackend::apply_config(const BackendConfig&) {
    return false;
}

std::vector<std::string> X11WindowManagerBackend::decoration_themes() {
    return {};
}

} // namespace desktop::wm
