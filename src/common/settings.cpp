#include "desktop/common/settings.hpp"

#include <glibmm/variant.h>

#include <algorithm>

namespace desktop {

namespace {
constexpr const char* kSchemaId = "org.desktop.shell";
}

Settings::Settings()
    : settings_(Gio::Settings::create(kSchemaId)) {
}

std::string Settings::str(const char* key) const {
    return settings_->get_string(key);
}

int Settings::integer(const char* key) const {
    return settings_->get_int(key);
}

double Settings::number(const char* key) const {
    return settings_->get_double(key);
}

bool Settings::boolean(const char* key) const {
    return settings_->get_boolean(key);
}

std::vector<std::string> Settings::strv(const char* key) const {
    std::vector<std::string> out;
    for (const auto& value : settings_->get_string_array(key)) {
        out.push_back(value);
    }
    return out;
}

std::vector<std::string> Settings::keys() const {
    std::vector<std::string> out;
    for (const auto& key : settings_->list_keys()) {
        out.push_back(key);
    }
    return out;
}

void Settings::set_str(const char* key, const std::string& value) {
    settings_->set_string(key, value);
}

void Settings::set_int(const char* key, int value) {
    settings_->set_int(key, value);
}

void Settings::set_double(const char* key, double value) {
    settings_->set_double(key, value);
}

void Settings::set_bool(const char* key, bool value) {
    settings_->set_boolean(key, value);
}

void Settings::set_strv(const char* key, const std::vector<std::string>& value) {
    std::vector<Glib::ustring> converted;
    converted.reserve(value.size());
    for (const auto& item : value) {
        converted.emplace_back(item);
    }
    settings_->set_string_array(key, converted);
}

void Settings::reset(const char* key) {
    settings_->reset(key);
}

Glib::SignalProxy<void, const Glib::ustring&> Settings::signal_changed() {
    return settings_->signal_changed();
}

} // namespace desktop
