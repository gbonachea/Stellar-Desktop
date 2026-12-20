#pragma once

#include "wm_backend.hpp"

#include <libwnck/libwnck.h>

#include <vector>

namespace desktop::wm {

/// EWMH/ICCCM implementation shared by every backend. Window discovery and
/// window operations use libwnck plus the capabilities advertised by the WM.
class X11WindowManagerBackend : public WindowManagerBackend {
public:
    X11WindowManagerBackend();
    ~X11WindowManagerBackend() override;

    bool running() const override;
    Capabilities capabilities() const override;

    std::vector<WindowInfo> windows() override;
    std::optional<WindowInfo> active_window() override;
    bool activate(unsigned long xid) override;
    bool minimize(unsigned long xid) override;
    bool maximize(unsigned long xid) override;
    bool restore(unsigned long xid) override;
    bool close(unsigned long xid) override;

    int workspace_count() override;
    int current_workspace() override;
    bool set_current_workspace(int index) override;
    std::vector<std::string> workspace_names() override;
    bool set_workspace_count(int count) override;
    bool set_workspace_names(const std::vector<std::string>& names) override;

    BackendConfig read_config() override;
    bool apply_config(const BackendConfig& config) override;
    std::vector<std::string> decoration_themes() override;

protected:
    static WindowInfo describe(WnckWindow* window);
    WnckWindow* find(unsigned long xid) const;

    WnckScreen* screen_{nullptr};
    std::vector<gulong> handlers_;
};

} // namespace desktop::wm
