#pragma once

#include <gdkmm/pixbuf.h>
#include <glibmm/refptr.h>
#include <sigc++/signal.h>

#include "desktop/common/geometry.hpp"

#include <memory>
#include <optional>
#include <string>
#include <vector>

namespace desktop::wm {

struct Capabilities {
    bool ewmh{false};
    bool virtual_desktops{false};
    bool window_states{false};
    bool decoration_config{false};
    bool effects_config{false};
    bool compositing{false};
    bool config_write{false};
};

struct WindowInfo {
    unsigned long xid{0};
    std::string title;
    std::string wm_class;
    std::string wm_instance;
    int pid{0};
    int workspace{-1};
    bool minimized{false};
    bool maximized{false};
    bool active{false};
    bool fullscreen{false};
    bool skip_tasklist{false};
    geom::Rect geometry;
    Glib::RefPtr<Gdk::Pixbuf> icon;
};

/// Generic, backend-agnostic view of the verified configuration options.
struct BackendConfig {
    bool can_theme{false};
    bool can_title_font{false};
    bool can_buttons{false};
    bool can_focus{false};
    bool can_compositing{false};
    bool can_shadows{false};
    bool writable{false};
    std::string theme;
    std::string title_font;
    std::string button_layout;
    bool click_to_focus{true};
    bool compositing{false};
    bool shadows{false};
    std::string detail;
};

struct WindowManagerInfo {
    std::string id;
    std::string name;
    std::string binary;
    std::string version;
    bool installed{false};
    bool running{false};
    std::string compatibility{"unavailable"};
    std::string detail;
};

class WindowManagerBackend {
public:
    virtual ~WindowManagerBackend() = default;

    virtual std::string id() const = 0;
    virtual std::string name() const = 0;
    virtual std::string version() const = 0;
    virtual bool running() const = 0;
    virtual Capabilities capabilities() const = 0;

    virtual std::vector<WindowInfo> windows() = 0;
    virtual std::optional<WindowInfo> active_window() = 0;
    virtual bool activate(unsigned long xid) = 0;
    virtual bool minimize(unsigned long xid) = 0;
    virtual bool maximize(unsigned long xid) = 0;
    virtual bool restore(unsigned long xid) = 0;
    virtual bool close(unsigned long xid) = 0;

    virtual int workspace_count() = 0;
    virtual int current_workspace() = 0;
    virtual bool set_current_workspace(int index) = 0;
    virtual std::vector<std::string> workspace_names() = 0;
    virtual bool set_workspace_count(int count) = 0;
    virtual bool set_workspace_names(const std::vector<std::string>& names) = 0;

    virtual BackendConfig read_config() = 0;
    virtual bool apply_config(const BackendConfig& config) = 0;
    virtual std::vector<std::string> decoration_themes() = 0;

    sigc::signal<void()>& signal_windows_changed() { return windows_changed_; }
    sigc::signal<void()>& signal_active_changed() { return active_changed_; }
    sigc::signal<void()>& signal_workspaces_changed() { return workspaces_changed_; }

protected:
    sigc::signal<void()> windows_changed_;
    sigc::signal<void()> active_changed_;
    sigc::signal<void()> workspaces_changed_;
};

std::shared_ptr<WindowManagerBackend> create_backend(const std::string& id);
std::vector<WindowManagerInfo> detect_backends();
WindowManagerInfo detect_backend(const std::string& id);
bool backend_installed(const std::string& id);
std::string installed_version(const std::string& binary);

} // namespace desktop::wm
