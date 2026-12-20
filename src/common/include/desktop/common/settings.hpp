#pragma once

#include <giomm/settings.h>
#include <glibmm/refptr.h>
#include <glibmm/ustring.h>
#include <glibmm/signalproxy.h>

#include <string>
#include <vector>

namespace desktop {

/// Thin typed wrapper around the org.desktop.shell GSettings schema.
class Settings {
public:
    Settings();

    Glib::RefPtr<Gio::Settings> gio() const { return settings_; }

    std::string str(const char* key) const;
    int integer(const char* key) const;
    double number(const char* key) const;
    bool boolean(const char* key) const;
    std::vector<std::string> strv(const char* key) const;
    std::vector<std::string> keys() const;

    void set_str(const char* key, const std::string& value);
    void set_int(const char* key, int value);
    void set_double(const char* key, double value);
    void set_bool(const char* key, bool value);
    void set_strv(const char* key, const std::vector<std::string>& value);
    void reset(const char* key);

    Glib::SignalProxy<void, const Glib::ustring&> signal_changed();

private:
    Glib::RefPtr<Gio::Settings> settings_;
};

} // namespace desktop
