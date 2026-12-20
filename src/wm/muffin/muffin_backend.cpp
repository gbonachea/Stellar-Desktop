#include "muffin_backend.hpp"

#include "../../platform/x11/x11.hpp"

#include <glib.h>

namespace desktop::wm {

namespace {
constexpr const char* kPreferencesSchema = "org.cinnamon.desktop.wm.preferences";
}

std::string MuffinBackend::version() const {
    return installed_version("muffin");
}

bool MuffinBackend::schema_has_key(const char* schema_id, const char* key) {
    GSettingsSchemaSource* source = g_settings_schema_source_get_default();
    if (source == nullptr) {
        return false;
    }
    GSettingsSchema* schema = g_settings_schema_source_lookup(source, schema_id, TRUE);
    if (schema == nullptr) {
        return false;
    }
    const bool found = g_settings_schema_has_key(schema, key) != FALSE;
    g_settings_schema_unref(schema);
    return found;
}

Glib::RefPtr<Gio::Settings> MuffinBackend::preferences() {
    GSettingsSchemaSource* source = g_settings_schema_source_get_default();
    if (source == nullptr) {
        return {};
    }
    GSettingsSchema* schema = g_settings_schema_source_lookup(source, kPreferencesSchema, TRUE);
    if (schema == nullptr) {
        return {};
    }
    g_settings_schema_unref(schema);
    try {
        return Gio::Settings::create(kPreferencesSchema);
    } catch (const Glib::Error&) {
        return {};
    }
}

Capabilities MuffinBackend::capabilities() const {
    Capabilities caps = X11WindowManagerBackend::capabilities();
    const bool buttons = schema_has_key(kPreferencesSchema, "button-layout");
    const bool title_font = schema_has_key(kPreferencesSchema, "titlebar-font");
    caps.decoration_config = buttons || title_font;
    caps.effects_config = false;
    caps.config_write = caps.decoration_config;
    return caps;
}

BackendConfig MuffinBackend::read_config() {
    BackendConfig config;
    auto settings = preferences();
    if (!settings) {
        config.detail = "El esquema org.cinnamon.desktop.wm.preferences no está instalado";
        return config;
    }
    if (schema_has_key(kPreferencesSchema, "button-layout")) {
        config.can_buttons = true;
        config.button_layout = settings->get_string("button-layout");
    }
    if (schema_has_key(kPreferencesSchema, "titlebar-font")) {
        config.can_title_font = true;
        config.title_font = settings->get_string("titlebar-font");
    }
    config.can_compositing = true;
    config.compositing = x11::compositor_active();
    config.writable = config.can_buttons || config.can_title_font;
    config.detail = "Muffin integra su propio compositor; el tema de decoraciones no se "
                    "modifica desde este escritorio";
    return config;
}

bool MuffinBackend::apply_config(const BackendConfig& config) {
    auto settings = preferences();
    if (!settings) {
        return false;
    }
    bool ok = true;
    if (config.can_buttons && schema_has_key(kPreferencesSchema, "button-layout")) {
        settings->set_string("button-layout", config.button_layout);
        ok = true;
    }
    if (config.can_title_font && schema_has_key(kPreferencesSchema, "titlebar-font")) {
        settings->set_string("titlebar-font", config.title_font);
        ok = true;
    }
    g_settings_sync();
    return ok;
}

std::vector<std::string> MuffinBackend::decoration_themes() {
    return {};
}

} // namespace desktop::wm
