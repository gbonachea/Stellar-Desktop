#pragma once

#include "common/x11_backend.hpp"

#include <xfconf/xfconf.h>

namespace desktop::wm {

class XfwmBackend : public X11WindowManagerBackend {
public:
    XfwmBackend();
    ~XfwmBackend() override;

    std::string id() const override { return "xfwm4"; }
    std::string name() const override { return "Xfwm4"; }
    std::string version() const override;
    Capabilities capabilities() const override;

    BackendConfig read_config() override;
    bool apply_config(const BackendConfig& config) override;
    std::vector<std::string> decoration_themes() override;

private:
    XfconfChannel* channel();
    bool has_property(const char* property);

    XfconfChannel* channel_{nullptr};
    bool channel_failed_{false};
};

} // namespace desktop::wm
