#pragma once

#include <giomm/appinfo.h>
#include <giomm/desktopappinfo.h>
#include <glibmm/refptr.h>

#include <string>
#include <vector>

namespace desktop::xdg {

struct AppEntry {
    Glib::RefPtr<Gio::DesktopAppInfo> info;
    std::string id;
    std::string name;
    std::string generic_name;
    std::string comment;
    std::string wm_class;
    std::string icon_name;
    std::vector<std::string> categories;
    std::vector<std::string> keywords;
};

/// Discovers visible applications following the XDG Desktop Entry spec.
std::vector<AppEntry> load_applications();

/// Category identifiers used by the application menu, in display order.
struct Category {
    std::string id;
    std::string label;
    std::vector<std::string> desktop_categories;
};
const std::vector<Category>& categories();
std::string category_label(const std::string& id);

/// Filters by category identifier ("all", "favorites" or a category id).
std::vector<AppEntry> filter(const std::vector<AppEntry>& apps,
                             const std::string& category,
                             const std::vector<std::string>& favorites);

std::vector<AppEntry> search(const std::vector<AppEntry>& apps, const std::string& query);

Glib::RefPtr<Gio::DesktopAppInfo> find_by_id(const std::string& id);

void launch(const AppEntry& entry);
void launch_in_directory(const AppEntry& entry, const std::string& directory);
void launch(const Glib::RefPtr<Gio::AppInfo>& app);
bool launch_uri(const std::string& uri);

/// Copies a desktop entry to the user's Desktop directory with the executable
/// bit set; returns the created path or an empty string on failure.
std::string create_shortcut(const AppEntry& entry);

} // namespace desktop::xdg
