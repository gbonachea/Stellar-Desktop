#include "xfwm_backend.hpp"

#include "wm_backend.hpp"

#include <glibmm/miscutils.h>
#include <glibmm/fileutils.h>

#include <algorithm>
#include <filesystem>
#include <set>

namespace desktop::wm {

namespace {

std::string take_string(gchar* value) {
    if (value == nullptr) {
        return {};
    }
    std::string out(value);
    g_free(value);
    return out;
}

} // namespace

XfwmBackend::XfwmBackend() = default;

XfwmBackend::~XfwmBackend() {
    if (channel_ != nullptr) {
        g_object_unref(channel_);
    }
}

std::string XfwmBackend::version() const {
    return installed_version("xfwm4");
}

XfconfChannel* XfwmBackend::channel() {
    if (channel_ != nullptr || channel_failed_) {
        return channel_;
    }
    if (!xfconf_init(nullptr)) {
        channel_failed_ = true;
        return nullptr;
    }
    channel_ = xfconf_channel_new("xfwm4");
    if (channel_ == nullptr) {
        channel_failed_ = true;
    }
    return channel_;
}

bool XfwmBackend::has_property(const char* property) {
    XfconfChannel* xfconf = channel();
    if (xfconf == nullptr) {
        return false;
    }
    return xfconf_channel_has_property(xfconf, property) != FALSE;
}

Capabilities XfwmBackend::capabilities() const {
    auto* self = const_cast<XfwmBackend*>(this);
    Capabilities caps = X11WindowManagerBackend::capabilities();
    if (self->channel() != nullptr) {
        caps.decoration_config = self->has_property("/general/theme");
        caps.effects_config = self->has_property("/general/use_compositing");
        caps.config_write = caps.decoration_config || caps.effects_config;
    }
    caps.compositing = caps.compositing && self->has_property("/general/use_compositing");
    return caps;
}

BackendConfig XfwmBackend::read_config() {
    BackendConfig config;
    if (channel() == nullptr) {
        config.detail = "El canal Xfconf no está disponible";
        return config;
    }
    if (has_property("/general/theme")) {
        config.can_theme = true;
        config.theme = take_string(xfconf_channel_get_string(channel(), "/general/theme", ""));
    }
    if (has_property("/general/title_font")) {
        config.can_title_font = true;
        config.title_font =
            take_string(xfconf_channel_get_string(channel(), "/general/title_font", ""));
    }
    if (has_property("/general/button_layout")) {
        config.can_buttons = true;
        config.button_layout =
            take_string(xfconf_channel_get_string(channel(), "/general/button_layout", ""));
    }
    if (has_property("/general/click_to_focus")) {
        config.can_focus = true;
        config.click_to_focus =
            xfconf_channel_get_bool(channel(), "/general/click_to_focus", TRUE) != FALSE;
    }
    if (has_property("/general/use_compositing")) {
        config.can_compositing = true;
        config.compositing =
            xfconf_channel_get_bool(channel(), "/general/use_compositing", TRUE) != FALSE;
    }
    if (has_property("/general/show_frame_shadow")) {
        config.can_shadows = true;
        config.shadows =
            xfconf_channel_get_bool(channel(), "/general/show_frame_shadow", TRUE) != FALSE;
    }
    config.writable = config.can_theme || config.can_buttons || config.can_compositing;
    config.detail = "Ajustes verificados en el canal Xfconf «xfwm4»";
    return config;
}

bool XfwmBackend::apply_config(const BackendConfig& config) {
    if (channel() == nullptr) {
        return false;
    }
    bool ok = true;
    if (config.can_theme && has_property("/general/theme")) {
        ok = xfconf_channel_set_string(channel(), "/general/theme", config.theme.c_str()) != FALSE && ok;
    }
    if (config.can_title_font && has_property("/general/title_font")) {
        ok = xfconf_channel_set_string(channel(), "/general/title_font",
                                       config.title_font.c_str()) != FALSE &&
             ok;
    }
    if (config.can_buttons && has_property("/general/button_layout")) {
        ok = xfconf_channel_set_string(channel(), "/general/button_layout",
                                       config.button_layout.c_str()) != FALSE &&
             ok;
    }
    if (config.can_focus && has_property("/general/click_to_focus")) {
        ok = xfconf_channel_set_bool(channel(), "/general/click_to_focus",
                                     config.click_to_focus ? TRUE : FALSE) != FALSE &&
             ok;
    }
    if (config.can_compositing && has_property("/general/use_compositing")) {
        ok = xfconf_channel_set_bool(channel(), "/general/use_compositing",
                                     config.compositing ? TRUE : FALSE) != FALSE &&
             ok;
    }
    if (config.can_shadows && has_property("/general/show_frame_shadow")) {
        ok = xfconf_channel_set_bool(channel(), "/general/show_frame_shadow",
                                     config.shadows ? TRUE : FALSE) != FALSE &&
             ok;
    }
    return ok;
}

std::vector<std::string> XfwmBackend::decoration_themes() {
    std::set<std::string> names;
    std::vector<std::string> roots = {"/usr/share/themes"};
    roots.push_back(Glib::build_filename(Glib::get_home_dir(), ".themes"));
    roots.push_back(Glib::build_filename(Glib::get_home_dir(), ".local/share/themes"));
    for (const std::string& root : roots) {
        if (!Glib::file_test(root, Glib::FILE_TEST_IS_DIR)) {
            continue;
        }
        std::error_code error;
        for (const auto& entry : std::filesystem::directory_iterator(root, error)) {
            if (!entry.is_directory()) {
                continue;
            }
            const std::string xfwm_dir = Glib::build_filename(entry.path().string(), "xfwm4");
            if (Glib::file_test(xfwm_dir, Glib::FILE_TEST_IS_DIR)) {
                names.insert(entry.path().filename().string());
            }
        }
    }
    return std::vector<std::string>(names.begin(), names.end());
}

} // namespace desktop::wm
