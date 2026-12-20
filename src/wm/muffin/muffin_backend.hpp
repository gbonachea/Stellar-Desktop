#pragma once

#include "common/x11_backend.hpp"

#include <giomm/settings.h>

namespace desktop::wm {

/// Muffin is a Mutter derivative; only settings exposed by the installed
/// GSettings schemas are exposed. Cinnamon Shell features are never assumed.
class MuffinBackend : public X11WindowManagerBackend {
public:
    std::string id() const override { return "muffin"; }
    std::string name() const override { return "Muffin"; }
    std::string version() const override;
    Capabilities capabilities() const override;

    BackendConfig read_config() override;
    bool apply_config(const BackendConfig& config) override;
    std::vector<std::string> decoration_themes() override;

private:
    static bool schema_has_key(const char* schema_id, const char* key);
    static Glib::RefPtr<Gio::Settings> preferences();
};

} // namespace desktop::wm
