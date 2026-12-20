#include "desktop/common/xdg.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"

#include <giomm/file.h>
#include <gio/gdesktopappinfo.h>
#include <glib.h>
#include <glibmm/convert.h>
#include <glibmm/miscutils.h>

#include <algorithm>
#include <map>
#include <set>

namespace desktop::xdg {

namespace {

std::string relative_id(const std::string& base, const std::string& path) {
    std::string relative = path;
    if (relative.rfind(base + "/", 0) == 0) {
        relative = relative.substr(base.size() + 1);
    }
    std::replace(relative.begin(), relative.end(), '/', '-');
    if (relative.size() > 8 && relative.compare(relative.size() - 8, 8, ".desktop") == 0) {
        relative = relative.substr(0, relative.size() - 8);
    }
    return relative;
}

std::vector<std::string> split_semicolons(const char* value) {
    std::vector<std::string> out;
    if (value == nullptr) {
        return out;
    }
    std::string text(value);
    std::size_t start = 0;
    while (start <= text.size()) {
        const std::size_t end = text.find(';', start);
        const std::string item = text.substr(start, end == std::string::npos ? std::string::npos
                                                                             : end - start);
        if (!item.empty()) {
            out.push_back(item);
        }
        if (end == std::string::npos) {
            break;
        }
        start = end + 1;
    }
    return out;
}

std::vector<std::string> string_vector(const gchar* const* values) {
    std::vector<std::string> out;
    if (values == nullptr) {
        return out;
    }
    for (const gchar* const* item = values; *item != nullptr; ++item) {
        out.emplace_back(*item);
    }
    return out;
}

void collect_from_dir(const std::string& directory, const std::string& id_base,
                      std::map<std::string, AppEntry>& out) {
    GFile* raw_dir = g_file_new_for_path(directory.c_str());
    GFileEnumerator* enumerator = g_file_enumerate_children(
        raw_dir, "standard::name,standard::type", G_FILE_QUERY_INFO_NONE, nullptr, nullptr);
    if (enumerator == nullptr) {
        g_object_unref(raw_dir);
        return;
    }

    while (true) {
        GFileInfo* info = g_file_enumerator_next_file(enumerator, nullptr, nullptr);
        if (info == nullptr) {
            break;
        }
        const std::string name = g_file_info_get_name(info);
        const GFileType type = g_file_info_get_file_type(info);
        g_object_unref(info);

        const std::string path = Glib::build_filename(directory, name);
        if (type == G_FILE_TYPE_DIRECTORY) {
            collect_from_dir(path, id_base, out);
            continue;
        }
        if (name.size() < 9 || name.compare(name.size() - 8, 8, ".desktop") != 0) {
            continue;
        }

        const std::string id = relative_id(id_base, path);
        if (out.count(id) != 0) {
            continue;
        }
        Glib::RefPtr<Gio::DesktopAppInfo> app = Gio::DesktopAppInfo::create_from_filename(path);
        if (!app) {
            continue;
        }
        if (!app->should_show()) {
            continue;
        }

        AppEntry entry;
        entry.info = app;
        entry.id = id;
        entry.name = app->get_name();
        entry.generic_name = app->get_generic_name();
        entry.comment = app->get_description();
        entry.wm_class = app->get_startup_wm_class();
        const Glib::RefPtr<Gio::Icon> icon = app->get_icon();
        if (icon) {
            entry.icon_name = icon->to_string();
        }
        entry.categories = split_semicolons(g_desktop_app_info_get_categories(app->gobj()));
        entry.keywords = string_vector(g_desktop_app_info_get_keywords(app->gobj()));
        out.emplace(id, std::move(entry));
    }

    g_object_unref(enumerator);
    g_object_unref(raw_dir);
}

} // namespace

std::vector<AppEntry> load_applications() {
    std::map<std::string, AppEntry> found;
    std::vector<std::string> roots;
    roots.push_back(Glib::build_filename(Glib::get_user_data_dir(), "applications"));
    for (const std::string& data_dir : Glib::get_system_data_dirs()) {
        roots.push_back(Glib::build_filename(data_dir, "applications"));
    }
    for (const std::string& root : roots) {
        collect_from_dir(root, root, found);
    }

    std::vector<AppEntry> apps;
    apps.reserve(found.size());
    for (auto& [id, entry] : found) {
        if (!entry.name.empty()) {
            apps.push_back(entry);
        }
    }
    std::sort(apps.begin(), apps.end(), [](const AppEntry& a, const AppEntry& b) {
        return g_utf8_collate(a.name.c_str(), b.name.c_str()) < 0;
    });
    return apps;
}

const std::vector<Category>& categories() {
    static const std::vector<Category> list = {
        {"all", "Todas", {}},
        {"favorites", "Favoritos", {}},
        {"utility", "Accesorios", {"Utility"}},
        {"network", "Internet", {"Network"}},
        {"audio-video", "Multimedia", {"AudioVideo"}},
        {"office", "Oficina", {"Office"}},
        {"graphics", "Gráficos", {"Graphics"}},
        {"development", "Desarrollo", {"Development"}},
        {"education", "Educación", {"Education"}},
        {"game", "Juegos", {"Game"}},
        {"science", "Ciencia", {"Science"}},
        {"system", "Sistema", {"System"}},
        {"settings", "Configuración", {"Settings"}},
    };
    return list;
}

std::string category_label(const std::string& id) {
    for (const auto& category : categories()) {
        if (category.id == id) {
            return category.label;
        }
    }
    return "Todas";
}

std::vector<AppEntry> filter(const std::vector<AppEntry>& apps,
                             const std::string& category,
                             const std::vector<std::string>& favorites) {
    if (category == "all") {
        return apps;
    }
    if (category == "favorites") {
        std::vector<AppEntry> out;
        for (const auto& app : apps) {
            if (std::find(favorites.begin(), favorites.end(), app.id) != favorites.end()) {
                out.push_back(app);
            }
        }
        return out;
    }
    const Category* selected = nullptr;
    for (const auto& candidate : categories()) {
        if (candidate.id == category) {
            selected = &candidate;
            break;
        }
    }
    if (selected == nullptr) {
        return apps;
    }
    std::vector<AppEntry> out;
    for (const auto& app : apps) {
        for (const std::string& app_category : app.categories) {
            if (std::find(selected->desktop_categories.begin(), selected->desktop_categories.end(),
                          app_category) != selected->desktop_categories.end()) {
                out.push_back(app);
                break;
            }
        }
    }
    return out;
}

std::vector<AppEntry> search(const std::vector<AppEntry>& apps, const std::string& query) {
    const Glib::ustring needle = Glib::ustring(query).lowercase();
    if (needle.empty()) {
        return apps;
    }
    std::vector<AppEntry> out;
    for (const auto& app : apps) {
        Glib::ustring haystack = Glib::ustring(app.name) + " " + app.generic_name + " " +
                                 app.comment + " " + app.id;
        for (const auto& keyword : app.keywords) {
            haystack += " " + keyword;
        }
        for (const auto& category : app.categories) {
            haystack += " " + category;
        }
        if (haystack.lowercase().find(needle) != Glib::ustring::npos) {
            out.push_back(app);
        }
    }
    return out;
}

Glib::RefPtr<Gio::DesktopAppInfo> find_by_id(const std::string& id) {
    for (const auto& app : load_applications()) {
        if (app.id == id) {
            return app.info;
        }
    }
    return {};
}

void launch(const AppEntry& entry) {
    launch(entry.info);
}

void launch_in_directory(const AppEntry& entry, const std::string& directory) {
    if (!entry.info) {
        return;
    }
    const std::string commandline = entry.info->get_commandline();
    std::vector<std::string> argv;
    gchar** parsed = nullptr;
    gint parsed_count = 0;
    GError* parse_error = nullptr;
    if (!g_shell_parse_argv(commandline.c_str(), &parsed_count, &parsed, &parse_error)) {
        log::error("Orden Exec inválida para " + entry.name + ": " +
                   std::string(parse_error != nullptr ? parse_error->message : "error desconocido"));
        if (parse_error != nullptr) {
            g_error_free(parse_error);
        }
        return;
    }
    for (gint i = 0; i < parsed_count; ++i) {
        argv.emplace_back(parsed[i]);
    }
    g_strfreev(parsed);
    std::vector<std::string> cleaned;
    for (const std::string& argument : argv) {
        if (argument == "%f" || argument == "%F" || argument == "%u" || argument == "%U" ||
            argument == "%i" || argument == "%c" || argument == "%k") {
            continue;
        }
        cleaned.push_back(argument);
    }
    if (cleaned.empty()) {
        launch(entry);
        return;
    }
    std::vector<char*> raw;
    raw.reserve(cleaned.size() + 1);
    for (std::string& argument : cleaned) {
        raw.push_back(argument.data());
    }
    raw.push_back(nullptr);
    GError* error = nullptr;
    const gboolean spawned =
        g_spawn_async(directory.c_str(), raw.data(), nullptr,
                      static_cast<GSpawnFlags>(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL |
                                               G_SPAWN_STDERR_TO_DEV_NULL),
                      nullptr, nullptr, nullptr, &error);
    if (!spawned) {
        log::error("No se pudo abrir la terminal: " +
                   std::string(error != nullptr ? error->message : "error desconocido"));
        if (error != nullptr) {
            g_error_free(error);
        }
    }
}

void launch(const Glib::RefPtr<Gio::AppInfo>& app) {
    if (!app) {
        log::warning("Intento de lanzar una aplicación nula");
        return;
    }
    try {
        app->launch(std::vector<Glib::RefPtr<Gio::File>>{});
    } catch (const Glib::Error& error) {
        log::error("No se pudo lanzar " + app->get_name() + ": " + error.what());
    }
}

bool launch_uri(const std::string& uri) {
    try {
        Gio::AppInfo::launch_default_for_uri(uri);
        return true;
    } catch (const Glib::Error& error) {
        log::error("No se pudo abrir " + uri + ": " + error.what());
        return false;
    }
}

std::string create_shortcut(const AppEntry& entry) {
    if (!entry.info) {
        return {};
    }
    const std::string source = entry.info->get_filename();
    if (source.empty()) {
        return {};
    }
    const std::string desktop_dir = paths::user_desktop_dir();
    std::string target = Glib::build_filename(desktop_dir, entry.id + ".desktop");
    try {
        Gio::File::create_for_path(desktop_dir)->make_directory_with_parents();
    } catch (const Glib::Error&) {
    }
    try {
        Gio::File::create_for_path(source)->copy(Gio::File::create_for_path(target),
                                                 Gio::FILE_COPY_OVERWRITE);
        Gio::File::create_for_path(target)->set_attribute_uint32("unix::mode", 0755,
                                                                 Gio::FILE_QUERY_INFO_NONE);
        return target;
    } catch (const Glib::Error& error) {
        log::error("No se pudo crear el acceso directo: " + std::string(error.what()));
        return {};
    }
}

} // namespace desktop::xdg
