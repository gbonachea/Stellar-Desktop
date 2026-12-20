#include "settings.hpp"

#include "settings_common.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"
#include "desktop/common/xdg.hpp"
#include "platform/x11/x11.hpp"
#include "services/audio/audio_service.hpp"
#include "services/bluetooth/bluetooth_service.hpp"
#include "services/display/display_service.hpp"
#include "services/network/network_service.hpp"
#include "services/power/power_service.hpp"
#include "wm/wm_backend.hpp"

#include <gdkmm/display.h>
#include <gdkmm/pixbuf.h>
#include <giomm/file.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <functional>
#include <glibmm/miscutils.h>
#include <gtkmm/listboxrow.h>
#include <gtkmm/recentinfo.h>
#include <gtkmm/recentmanager.h>
#include <pango/pango.h>

#include <algorithm>
#include <cstdio>
#include <fstream>
#include <set>
#include <sstream>

#ifndef DESKTOP_VERSION
#define DESKTOP_VERSION "0.1.0"
#endif

namespace desktop::settings {

namespace {

constexpr const char* kSettingsXml =
    "<node>"
    "  <interface name='org.desktop.Settings'>"
    "    <method name='Activate'>"
    "      <arg type='s' direction='in'/>"
    "    </method>"
    "  </interface>"
    "</node>";

const char* sidebar_title(const std::string& id) {
    static const std::map<std::string, const char*> titles = {
        {"general", "General"},
        {"appearance", "Apariencia"},
        {"wallpaper", "Fondo de pantalla"},
        {"desktop", "Escritorio"},
        {"panel", "Panel"},
        {"dock", "Dock"},
        {"wm", "Gestor de ventanas"},
        {"display", "Pantalla"},
        {"sound", "Sonido"},
        {"network", "Red"},
        {"bluetooth", "Bluetooth"},
        {"power", "Energía"},
        {"input", "Teclado y ratón"},
        {"applications", "Aplicaciones predeterminadas"},
        {"workspaces", "Escritorios virtuales"},
        {"notifications", "Notificaciones"},
        {"datetime", "Fecha y hora"},
        {"about", "Acerca de"},
    };
    const auto found = titles.find(id);
    return found != titles.end() ? found->second : id.c_str();
}

const char* sidebar_icon(const std::string& id) {
    static const std::map<std::string, const char*> icons = {
        {"general", "settings"},      {"appearance", "appearance"},
        {"wallpaper", "display"},      {"desktop", "workspaces"},
        {"panel", "defaults"},         {"dock", "launcher"},
        {"wm", "computer"},            {"display", "display"},
        {"sound", "volume-high"},      {"network", "wifi-high"},
        {"bluetooth", "bluetooth"},    {"power", "power"},
        {"input", "keyboard"},         {"applications", "apps"},
        {"workspaces", "workspaces"},  {"notifications", "bell"},
        {"datetime", "clock"},         {"about", "info"},
    };
    const auto found = icons.find(id);
    return found != icons.end() ? found->second : "settings";
}

void show_settings_method(GDBusConnection*, const gchar*, const gchar* object_path,
                          const gchar* interface_name, const gchar* method_name,
                          GVariant* parameters, GDBusMethodInvocation* invocation,
                          gpointer data) {
    auto* window = static_cast<SettingsWindow*>(data);
    if (g_strcmp0(object_path, "/org/desktop/Settings") == 0 &&
        g_strcmp0(interface_name, "org.desktop.Settings") == 0 &&
        g_strcmp0(method_name, "Activate") == 0) {
        const gchar* page = nullptr;
        g_variant_get(parameters, "(&s)", &page);
        window->show_page(page != nullptr && *page != '\0' ? page : "general");
        window->present();
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Método no soportado");
}

std::string os_pretty_name() {
    std::ifstream stream("/etc/os-release");
    std::string line;
    while (std::getline(stream, line)) {
        if (line.rfind("PRETTY_NAME=", 0) == 0) {
            std::string value = line.substr(12);
            if (!value.empty() && value.front() == '"') {
                value.erase(value.begin());
            }
            if (!value.empty() && value.back() == '"') {
                value.pop_back();
            }
            return value;
        }
    }
    return "Distribución desconocida";
}

std::string localized_special(const std::string& id) {
    if (id == "launcher") return "Menú de aplicaciones";
    if (id == "files") return "Gestor de archivos";
    if (id == "settings") return "Centro de configuración";
    if (id == "appearance") return "Apariencia";
    const auto app = xdg::find_by_id(id);
    if (app) {
        return app->get_name();
    }
    return id;
}

std::vector<std::pair<std::string, std::string>> locale_options() {
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back("", "Sistema (predeterminado)");
    std::set<std::string> seen;
    for (const std::string& code : detail::command_lines({"locale", "-a"})) {
        if (code == "C" || code == "POSIX" || code.find('@') != std::string::npos) {
            continue;
        }
        if (seen.insert(code).second) {
            options.emplace_back(code, code);
        }
    }
    return options;
}

std::string icon_theme_name(const std::string& theme_path) {
    std::ifstream stream(theme_path + "/index.theme");
    std::string line;
    bool in_section = false;
    while (std::getline(stream, line)) {
        if (!line.empty() && line.front() == '[') {
            in_section = line == "[Icon Theme]";
            continue;
        }
        if (in_section && line.rfind("Name=", 0) == 0) {
            return line.substr(5);
        }
    }
    return {};
}

std::vector<std::pair<std::string, std::string>> icon_theme_options() {
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back("Serene", "Serene (incluido)");
    options.emplace_back("", "Usar el tema del sistema");
    std::vector<std::string> roots;
    const char* data_dirs = g_getenv("XDG_DATA_DIRS");
    std::string dirs = data_dirs != nullptr ? data_dirs : "/usr/local/share:/usr/share";
    std::istringstream stream(dirs);
    std::string entry;
    while (std::getline(stream, entry, ':')) {
        if (!entry.empty()) {
            roots.push_back(entry + "/icons");
        }
    }
    roots.push_back(Glib::build_filename(Glib::get_user_data_dir(), "icons"));
    roots.push_back(Glib::build_filename(Glib::get_home_dir(), ".icons"));
    std::set<std::string> seen{"Serene"};
    for (const std::string& root : roots) {
        if (!Glib::file_test(root, Glib::FILE_TEST_IS_DIR)) {
            continue;
        }
        try {
            for (const auto& child : Glib::Dir(root)) {
                const std::string path = Glib::build_filename(root, child);
                if (!Glib::file_test(path + "/index.theme", Glib::FILE_TEST_EXISTS)) {
                    continue;
                }
                if (!seen.insert(child).second) {
                    continue;
                }
                std::string label = icon_theme_name(path);
                if (label.empty()) {
                    label = child;
                }
                options.emplace_back(child, child + " — " + label);
            }
        } catch (const Glib::Error&) {
        }
    }
    return options;
}

std::vector<std::pair<std::string, std::string>> available_timezones() {
    std::vector<std::pair<std::string, std::string>> options;
    options.emplace_back("", "Sistema (zona automática)");
    std::ifstream stream("/usr/share/zoneinfo/zone.tab");
    std::string line;
    while (std::getline(stream, line)) {
        if (line.empty() || line.front() == '#') {
            continue;
        }
        std::istringstream fields(line);
        std::string country;
        std::string coordinates;
        std::string zone;
        fields >> country >> coordinates >> zone;
        if (!zone.empty()) {
            options.emplace_back(zone, zone);
        }
    }
    return options;
}

std::string timezone_now() {
    GDateTime* now = g_date_time_new_now_local();
    if (now == nullptr) {
        return {};
    }
    GTimeZone* zone = g_date_time_get_timezone(now);
    std::string identifier = zone != nullptr ? g_time_zone_get_identifier(zone) : "";
    g_date_time_unref(now);
    return identifier;
}

struct TimedateContext {
    std::function<void(bool, std::string)> done;
};

void timedate_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<TimedateContext> context(static_cast<TimedateContext*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    std::string message;
    if (error != nullptr) {
        message = error->message;
        g_error_free(error);
    }
    if (context->done) {
        context->done(message.empty(), message);
    }
}

void timedate_call(const std::string& method, GVariant* parameters,
                   std::function<void(bool, std::string)> done) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error);
    if (bus == nullptr) {
        if (done) {
            done(false, error != nullptr ? error->message : "Bus del sistema no disponible");
        }
        if (error != nullptr) {
            g_error_free(error);
        }
        return;
    }
    g_dbus_connection_call(bus, "org.freedesktop.timedate1", "/org/freedesktop/timedate1",
                           "org.freedesktop.timedate1", method.c_str(), parameters, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, 10000, nullptr, &timedate_finished,
                           new TimedateContext{std::move(done)});
    g_object_unref(bus);
}

} // namespace

SettingsWindow::SettingsWindow()
    : Gtk::Window(Gtk::WINDOW_TOPLEVEL) {
    set_title("Centro de configuración");
    set_default_size(900, 600);
    set_size_request(720, 480);
    ui::add_class(*this, "settings-window");
    build_layout();
    build_pages();
    root_.show_all();
    signal_delete_event().connect(
        [this](GdkEventAny*) {
            hide();
            return true;
        });
}

SettingsWindow::~SettingsWindow() {
    if (bus_ && registration_ != 0) {
        g_dbus_connection_unregister_object(bus_->gobj(), registration_);
    }
}

void SettingsWindow::build_layout() {
    add(root_);
    root_.set_hexpand(true);
    root_.set_vexpand(true);

    sidebar_box_.set_size_request(220, -1);
    ui::add_class(sidebar_box_, "settings-sidebar");

    auto* heading = ui::label("Configuración", "settings-title");
    heading->set_margin_top(20);
    heading->set_margin_bottom(10);
    heading->set_margin_start(16);
    heading->set_margin_end(16);
    sidebar_box_.pack_start(*heading, Gtk::PACK_SHRINK);

    sidebar_.set_selection_mode(Gtk::SELECTION_SINGLE);
    sidebar_.set_activate_on_single_click(true);
    sidebar_.set_margin_start(8);
    sidebar_.set_margin_end(8);
    auto* sidebar_scroll = Gtk::manage(new Gtk::ScrolledWindow());
    sidebar_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    sidebar_scroll->add(sidebar_);
    sidebar_box_.pack_start(*sidebar_scroll, Gtk::PACK_EXPAND_WIDGET);

    root_.pack_start(sidebar_box_, Gtk::PACK_SHRINK);
    stack_.set_hexpand(true);
    stack_.set_vexpand(true);
    stack_.set_transition_type(Gtk::STACK_TRANSITION_TYPE_NONE);
    root_.pack_start(stack_, Gtk::PACK_EXPAND_WIDGET);

    sidebar_.signal_row_selected().connect([this](Gtk::ListBoxRow* row) {
        if (row == nullptr || row->get_name() == current_page_) {
            return;
        }
        show_page(row->get_name());
    });
}

void SettingsWindow::add_page(const std::string& id, std::function<Page()> build) {
    page_builders_.emplace(id, std::move(build));
    auto* row = Gtk::manage(new Gtk::ListBoxRow());
    row->set_name(id);
    auto* content = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
    content->set_margin_top(2);
    content->set_margin_bottom(2);
    content->pack_start(*ui::symbolic(sidebar_icon(id), 18, Theme::current().icon), Gtk::PACK_SHRINK);
    content->pack_start(*ui::label(sidebar_title(id)), Gtk::PACK_EXPAND_WIDGET);
    row->add(*content);
    row->show_all();
    sidebar_.append(*row);
}

void SettingsWindow::select_page(const std::string& id) {
    for (Gtk::Widget* child : sidebar_.get_children()) {
        auto* row = dynamic_cast<Gtk::ListBoxRow*>(child);
        if (row != nullptr && row->get_name() == id) {
            sidebar_.select_row(*row);
            return;
        }
    }
}

void SettingsWindow::show_page(const std::string& id) {
    const std::string resolved = page_builders_.contains(id) ? id : "general";
    if (!stack_.get_child_by_name(resolved)) {
        auto page = page_builders_.at(resolved)();
        auto* scroller = Gtk::manage(new Gtk::ScrolledWindow());
        scroller->set_name(resolved);
        scroller->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
        scroller->set_hexpand(true);
        scroller->set_vexpand(true);
        ui::add_class(*scroller, "settings-page");
        page.widget->set_hexpand(true);
        scroller->add(*page.widget);
        stack_.add(*scroller, resolved);
        scroller->show_all();
        if (page.refresh) {
            refreshers_[resolved] = std::move(page.refresh);
        }
    }
    current_page_ = resolved;
    stack_.set_visible_child(resolved);
    refresh_page(resolved);
    select_page(resolved);
}

void SettingsWindow::refresh_page(const std::string& id) {
    const auto found = refreshers_.find(id);
    if (found != refreshers_.end() && found->second) {
        found->second();
    }
}

void SettingsWindow::reset_group(const std::string& prefix, const std::string& title) {
    ui::confirm(this, title,
                "Se restaurarán los valores predeterminados de este grupo de preferencias.",
                "Restaurar",
                [this, prefix]() {
                    for (const std::string& key : settings_.keys()) {
                        if (prefix.empty() || key.rfind(prefix, 0) == 0) {
                            settings_.reset(key.c_str());
                        }
                    }
                    refresh_page(current_page_);
                });
}

void SettingsWindow::export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection) {
    if (!connection || bus_) {
        return;
    }
    bus_ = connection;
    static GDBusNodeInfo* node = []() {
        GError* error = nullptr;
        GDBusNodeInfo* info = g_dbus_node_info_new_for_xml(kSettingsXml, &error);
        if (error != nullptr) {
            log::error("XML D-Bus del Centro de Configuración inválido: " +
                       std::string(error->message));
            g_error_free(error);
        }
        return info;
    }();
    if (node == nullptr || node->interfaces == nullptr || node->interfaces[0] == nullptr) {
        return;
    }
    static const GDBusInterfaceVTable vtable = {&show_settings_method, nullptr, nullptr, {nullptr}};
    GError* error = nullptr;
    registration_ =
        g_dbus_connection_register_object(bus_->gobj(), "/org/desktop/Settings",
                                          node->interfaces[0], &vtable, this, nullptr, &error);
    if (error != nullptr) {
        log::error("No se pudo registrar org.desktop.Settings: " + std::string(error->message));
        g_error_free(error);
    }
}

void SettingsWindow::build_pages() {
    add_page("general", [this] { return build_general_page(this, settings_); });
    add_page("appearance", [this] { return build_appearance_page(this, settings_); });
    add_page("wallpaper", [this] { return build_wallpaper_page(this, settings_); });
    add_page("desktop", [this] { return build_desktop_page(this, settings_); });
    add_page("panel", [this] { return build_panel_page(this, settings_); });
    add_page("dock", [this] { return build_dock_page(this, settings_); });
    add_page("wm", [this] { return build_wm_page(this, settings_); });
    add_page("display", [this] {
        display_ = std::make_unique<display::DisplayService>();
        return build_display_page(this, settings_, *display_);
    });
    add_page("sound", [this] {
        audio_ = std::make_unique<audio::AudioService>();
        return build_sound_page(this, settings_, *audio_);
    });
    add_page("network", [this] {
        network_ = std::make_unique<network::NetworkService>();
        return build_network_page(this, settings_, *network_);
    });
    add_page("bluetooth", [this] {
        bluetooth_ = std::make_unique<bluetooth::BluetoothService>();
        return build_bluetooth_page(this, settings_, *bluetooth_);
    });
    add_page("power", [this] {
        power_ = std::make_unique<power::PowerService>();
        return build_power_page(this, settings_, *power_);
    });
    add_page("input", [this] { return build_input_page(this, settings_); });
    add_page("applications", [this] { return build_applications_page(this, settings_); });
    add_page("workspaces", [this] { return build_workspaces_page(this, settings_); });
    add_page("notifications", [this] { return build_notifications_page(this, settings_); });
    add_page("datetime", [this] { return build_datetime_page(this, settings_); });
    add_page("about", [this] { return build_about_page(this, settings_); });
}

Page build_general_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("General", "Idioma, inicio de sesión y valores del escritorio.");
    auto* language = detail::section(page, "Idioma");
    auto locales = locale_options();
    auto* combo = Gtk::manage(new Gtk::ComboBoxText());
    for (const auto& [id, label] : locales) {
        combo->append(id, label);
    }
    if (!combo->set_active_id(settings.str("language")) && !settings.str("language").empty()) {
        combo->append(settings.str("language"), settings.str("language"));
        combo->set_active_id(settings.str("language"));
    }
    detail::add_row(language, "Idioma del escritorio",
                    "Se aplica al entorno al iniciar la próxima sesión gráfica.",
                    combo);
    combo->signal_changed().connect([&settings, combo]() {
        const std::string id = combo->get_active_id();
        settings.set_str("language", id);
    });

    auto* startup = detail::section(page, "Inicio de sesión");
    detail::bind_bool(startup, settings, "session-autostart", "Ejecutar aplicaciones de inicio",
                      "Respetar los archivos .desktop de autostart XDG.");
    auto* behavior = detail::section(page, "Comportamiento de apertura");
    detail::add_row(behavior, "Instancia única",
                    "El Centro de Configuración reutiliza la ventana abierta y muestra la página "
                    "solicitada por el panel, el dock o el escritorio.",
                    nullptr);
    detail::add_row(behavior, "Atajos y ventanas",
                    "Las decoraciones, el enfoque y los atajos de ventanas se configuran en la "
                    "página del gestor de ventanas.",
                    nullptr);

    auto* restore = detail::section(page, "Restaurar preferencias");
    auto* button = Gtk::manage(ui::text_button("Restaurar todos los valores", "secondary-button"));
    detail::add_row(restore, "Valores de Stellar Desktop",
                    "Elimina las personalizaciones y vuelve a los valores predeterminados.",
                    button);
    button->signal_clicked().connect([parent, &settings]() {
        ui::confirm(parent, "Restaurar preferencias",
                    "Se restaurarán todas las preferencias del escritorio, incluidos tema, panel, "
                    "dock, fondo y notificaciones.",
                    "Restaurar", [&settings]() {
                        for (const std::string& key : settings.keys()) {
                            settings.reset(key.c_str());
                        }
                    });
    });
    return {page, {}};
}

Page build_appearance_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Apariencia",
                                   "Tema propio del escritorio, color de acento e iconografía.");
    auto* theme = detail::section(page, "Tema");
    detail::bind_combo(theme, settings, "theme", "Variante", "Tema oscuro o claro del escritorio.",
                       {{"dark", "Oscuro"}, {"light", "Claro"}});
    detail::bind_color(theme, settings, "accent-color", "Color de acento",
                       "Se aplica a los controles y superficies propias del escritorio.");

    auto* icons = detail::section(page, "Iconos y tipografía");
    detail::bind_combo(icons, settings, "icon-theme", "Tema de iconos",
                       "Iconos del panel, dock, escritorio y aplicaciones de Stellar.",
                       icon_theme_options());
    detail::bind_font(icons, settings, "Tipografía",
                      "Familia y tamaño usados por panel, dock y aplicaciones propias.");

    auto* effects = detail::section(page, "Efectos");
    detail::bind_bool(effects, settings, "animations", "Animaciones",
                      "Transiciones de las superficies propias del escritorio.");
    detail::bind_bool(effects, settings, "transparency", "Transparencias",
                      "Usar fondos translúcidos cuando haya un compositor activo.");

    auto* note = detail::section(page, "Aplicaciones GTK externas");
    detail::add_wide(*note, *detail::note(
                                "La apariencia propia del escritorio no modifica los temas GTK de "
                                "otras aplicaciones. Esas preferencias se gestionan con las "
                                "herramientas del sistema o de cada aplicación."));
    (void)parent;
    return {page, {}};
}

Page build_wallpaper_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Fondo de pantalla",
                                   "Vista previa, modo de escalado y fondo por monitor.");

    auto* preview_card = detail::section(page, "Vista previa");
    auto* preview = Gtk::manage(new Gtk::Image());
    preview->set_size_request(320, 180);
    preview->set_halign(Gtk::ALIGN_START);
    detail::add_wide(*preview_card, *preview);

    auto update_preview = [preview, &settings]() {
        const std::string mode = settings.str("wallpaper-mode");
        std::string path = settings.str("wallpaper-path");
        if (path.empty()) {
            path = paths::default_wallpaper();
        }
        Glib::RefPtr<Gdk::Pixbuf> pixbuf;
        if (mode == "solid") {
            pixbuf = Gdk::Pixbuf::create(Gdk::COLORSPACE_RGB, false, 8, 320, 180);
            GdkRGBA color{0.16, 0.17, 0.25, 1.0};
            gdk_rgba_parse(&color, settings.str("wallpaper-color").c_str());
            const guint32 pixel = (static_cast<guint32>(color.red * 255) << 24) |
                                  (static_cast<guint32>(color.green * 255) << 16) |
                                  (static_cast<guint32>(color.blue * 255) << 8) | 0xFF;
            pixbuf->fill(pixel);
        } else if (Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
            try {
                auto loaded = Gdk::Pixbuf::create_from_file(path);
                const double scale = std::max(320.0 / loaded->get_width(),
                                              180.0 / loaded->get_height());
                const int width = std::max(1, static_cast<int>(loaded->get_width() * scale));
                const int height = std::max(1, static_cast<int>(loaded->get_height() * scale));
                auto scaled = loaded->scale_simple(width, height, Gdk::INTERP_BILINEAR);
                const int offset_x = std::max(0, (width - 320) / 2);
                const int offset_y = std::max(0, (height - 180) / 2);
                pixbuf = Gdk::Pixbuf::create_subpixbuf(scaled, offset_x, offset_y, 320, 180);
            } catch (const Glib::Error&) {
            }
        }
        if (pixbuf) {
            preview->set(pixbuf);
        } else {
            preview->clear();
        }
    };

    auto* image_card = detail::section(page, "Imagen");
    auto* choose = Gtk::manage(ui::text_button("Seleccionar imagen…", "secondary-button"));
    detail::add_row(image_card, "Archivo de fondo",
                    "Formatos compatibles con GdkPixbuf (PNG, JPEG, WebP, SVG).", choose);
    choose->signal_clicked().connect([parent, &settings, update_preview]() {
        detail::choose_image(parent, "Seleccionar fondo", [&settings, update_preview](const std::string& path) {
            settings.set_str("wallpaper-path", path);
            update_preview();
        });
    });

    auto* recent_combo = Gtk::manage(new Gtk::ComboBoxText());
    recent_combo->append("", "Elegir de imágenes recientes…");
    if (auto manager = Gtk::RecentManager::get_default()) {
        int added = 0;
        for (const auto& info : manager->get_items()) {
            if (!info || added >= 12) {
                break;
            }
            const std::string mime = info->get_mime_type();
            if (mime.rfind("image/", 0) != 0) {
                continue;
            }
            try {
                auto file = Gio::File::create_for_uri(info->get_uri());
                const std::string path = file->get_path();
                if (path.empty() || !Glib::file_test(path, Glib::FILE_TEST_EXISTS)) {
                    continue;
                }
                recent_combo->append(path, info->get_display_name());
                ++added;
            } catch (const Glib::Error&) {
            }
        }
    }
    recent_combo->set_active_id("");
    detail::add_row(image_card, "Imágenes recientes",
                    "Selecciona una imagen usada recientemente en el sistema.", recent_combo);
    recent_combo->signal_changed().connect([&settings, recent_combo, update_preview]() {
        const std::string path = recent_combo->get_active_id();
        if (!path.empty()) {
            settings.set_str("wallpaper-path", path);
            update_preview();
        }
    });

    auto* modes = detail::section(page, "Ajuste");
    auto* mode_combo =
        detail::bind_combo(modes, settings, "wallpaper-mode", "Modo de escalado",
                           "Rellenar, ajustar, centrar, mosaico o color sólido.",
                           {{"zoom", "Rellenar"}, {"fit", "Ajustar"}, {"center", "Centrar"},
                            {"tile", "Mosaico"}, {"solid", "Color sólido"}});
    mode_combo->signal_changed().connect(update_preview);
    auto* color = detail::bind_color(modes, settings, "wallpaper-color", "Color sólido",
                                     "Color usado por el modo sólido y de respaldo.");
    color->signal_color_set().connect(update_preview);

    auto* monitors = detail::section(page, "Fondo por monitor");
    auto display = Gdk::Display::get_default();
    if (!display) {
        detail::add_wide(*monitors, *detail::note("No hay una pantalla X11 disponible."));
    } else {
        const int count = std::max(1, display->get_n_monitors());
        for (int index = 0; index < count; ++index) {
            const std::string connector = x11::monitor_connector_name(index);
            auto map = detail::settings_dict(settings, "wallpaper-per-monitor");
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            auto* path_label = ui::label(
                map.count(connector) ? map[connector] : "Usar el fondo global", "dim-label");
            path_label->set_ellipsize(Pango::ELLIPSIZE_MIDDLE);
            path_label->set_size_request(180, -1);
            row->pack_start(*path_label, Gtk::PACK_EXPAND_WIDGET);
            auto* pick = Gtk::manage(ui::text_button("Seleccionar", "secondary-button"));
            auto* clear = Gtk::manage(ui::text_button("Quitar", "secondary-button"));
            row->pack_start(*pick, Gtk::PACK_SHRINK);
            row->pack_start(*clear, Gtk::PACK_SHRINK);
            detail::add_row(monitors,
                            "Monitor " + std::to_string(index + 1) +
                                (connector.empty() ? "" : " (" + connector + ")"),
                            "Fondo independiente para esta salida.", row);
            pick->signal_clicked().connect(
                [parent, &settings, connector, path_label, update_preview]() {
                    if (connector.empty()) {
                        ui::alert(parent, "Fondo por monitor",
                                  "No se pudo identificar el conector XRandR de este monitor.");
                        return;
                    }
                    detail::choose_image(
                        parent, "Seleccionar fondo del monitor",
                        [&settings, connector, path_label, update_preview](const std::string& path) {
                            auto values =
                                detail::settings_dict(settings, "wallpaper-per-monitor");
                            values[connector] = path;
                            detail::set_settings_dict(settings, "wallpaper-per-monitor", values);
                            path_label->set_text(path);
                            update_preview();
                        });
                });
            clear->signal_clicked().connect(
                [&settings, connector, path_label, update_preview]() {
                    auto values = detail::settings_dict(settings, "wallpaper-per-monitor");
                    if (values.erase(connector) > 0) {
                        detail::set_settings_dict(settings, "wallpaper-per-monitor", values);
                    }
                    path_label->set_text("Usar el fondo global");
                    update_preview();
                });
        }
    }

    update_preview();
    return {page, update_preview};
}

Page build_desktop_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Escritorio", "Iconos opcionales del escritorio y su cuadrícula.");
    auto* icons = detail::section(page, "Iconos");
    detail::bind_bool(icons, settings, "desktop-show-icons", "Mostrar iconos",
                      "Los iconos están desactivados de forma predeterminada.");
    detail::bind_bool(icons, settings, "desktop-show-special", "Accesos especiales",
                      "Este PC, carpeta de usuario y papelera.");

    auto* grid = detail::section(page, "Cuadrícula");
    detail::bind_spin(grid, settings, "desktop-icon-size", "Tamaño de icono",
                      "Tamaño en píxeles de los iconos del escritorio.", 32, 96, 4);
    detail::bind_spin(grid, settings, "desktop-grid-spacing", "Espaciado",
                      "Separación entre celdas de la cuadrícula.", 4, 64, 2);
    detail::bind_combo(grid, settings, "desktop-sort", "Ordenación",
                       "Criterio aplicado al ordenar los iconos.",
                       {{"name", "Por nombre"}, {"modified", "Por fecha"},
                        {"type", "Por tipo"}});
    detail::bind_combo(grid, settings, "desktop-click-policy", "Activación",
                       "Abrir elementos con uno o dos clics.",
                       {{"double", "Doble clic"}, {"single", "Clic simple"}});
    (void)parent;
    return {page, {}};
}

Page build_panel_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Panel", "Panel superior, indicadores y distribución.");
    auto* layout = detail::section(page, "Distribución");
    auto* height = Gtk::manage(new Gtk::SpinButton(1.0, 0));
    height->set_range(32, 96);
    height->set_increments(2, 20);
    height->set_value(settings.integer("panel-height"));
    auto* height_controls = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* apply_height = Gtk::manage(ui::text_button("Aplicar", "accent-button"));
    height_controls->pack_start(*height, Gtk::PACK_SHRINK);
    height_controls->pack_start(*apply_height, Gtk::PACK_SHRINK);
    detail::add_row(layout, "Altura", "Altura del panel en píxeles lógicos.", height_controls);
    apply_height->signal_clicked().connect([&settings, height]() {
        settings.set_int("panel-height", height->get_value_as_int());
    });
    detail::bind_scale(layout, settings, "panel-opacity", "Opacidad",
                       "Opacidad del fondo del panel (0,30 a 1,00).", 0.30, 1.0, 0.01);
    auto* monitor = detail::bind_int_combo(
        layout, settings, "panel-monitor", "Monitor",
        "Monitor que aloja el panel; −1 usa el monitor principal.",
        {{"-1", "Principal"}, {"0", "Monitor 1"}, {"1", "Monitor 2"}, {"2", "Monitor 3"}});
    (void)monitor;

    auto* elements = detail::section(page, "Elementos");
    detail::bind_bool(elements, settings, "panel-show-logo", "Logotipo",
                      "Botón del logotipo para administrar las cuentas de usuario.");
    detail::bind_bool(elements, settings, "panel-show-clock", "Hora", "Reloj del panel.");
    detail::bind_bool(elements, settings, "panel-show-date", "Fecha", "Fecha al situar el cursor sobre el reloj.");
    detail::bind_bool(elements, settings, "panel-show-indicators", "Indicadores",
                      "Red, volumen, batería y energía.");

    auto* restore = detail::section(page, "Restaurar");
    auto* button = Gtk::manage(ui::text_button("Restaurar distribución", "secondary-button"));
    detail::add_row(restore, "Valores del panel",
                    "Altura 32 px, opacidad 0,80 y todos los elementos visibles.", button);
    button->signal_clicked().connect([parent, &settings]() {
        ui::confirm(parent, "Restaurar panel",
                    "Se restaurarán la altura, opacidad, elementos y monitor del panel.",
                    "Restaurar", [&settings]() {
                        for (const std::string& key : settings.keys()) {
                            if (key.rfind("panel-", 0) == 0) {
                                settings.reset(key.c_str());
                            }
                        }
                    });
    });
    return {page, {}};
}

Page build_dock_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Dock", "Posición, aplicaciones ancladas e indicadores.");
    auto* layout = detail::section(page, "Distribución");
    detail::bind_combo(layout, settings, "dock-position", "Posición",
                       "El autoocultamiento solo se aplica en la parte inferior.",
                       {{"bottom", "Abajo"}, {"left", "Izquierda"}, {"right", "Derecha"}});
    auto* height = Gtk::manage(new Gtk::SpinButton(1.0, 0));
    height->set_range(48, 128);
    height->set_increments(2, 20);
    height->set_value(settings.integer("dock-height"));
    auto* height_controls = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* apply_height = Gtk::manage(ui::text_button("Aplicar", "accent-button"));
    height_controls->pack_start(*height, Gtk::PACK_SHRINK);
    height_controls->pack_start(*apply_height, Gtk::PACK_SHRINK);
    detail::add_row(layout, "Altura", "Altura del dock en píxeles lógicos.", height_controls);
    apply_height->signal_clicked().connect([&settings, height]() {
        settings.set_int("dock-height", height->get_value_as_int());
    });
    detail::bind_spin(layout, settings, "dock-icon-size", "Tamaño de iconos",
                      "Tamaño de los iconos del dock.", 16, 64, 2);
    detail::bind_scale(layout, settings, "dock-opacity", "Opacidad",
                       "Opacidad del fondo del dock (0,30 a 1,00).", 0.30, 1.0, 0.01);
    detail::bind_bool(layout, settings, "dock-autohide", "Autoocultamiento",
                      "Ocultar el dock hasta acercar el puntero al borde inferior.");
    detail::bind_bool(layout, settings, "dock-intelligent-hide", "Ocultamiento inteligente",
                      "Ocultar el dock cuando una ventana ocupa su área.");

    auto* behavior = detail::section(page, "Comportamiento");
    detail::bind_bool(behavior, settings, "dock-show-running", "Aplicaciones abiertas",
                      "Mostrar ventanas en ejecución además de las ancladas.");
    detail::bind_bool(behavior, settings, "dock-show-indicators", "Indicadores",
                      "Punto de ventana activa y de aplicación en ejecución.");

    auto* pinned = detail::section(page, "Aplicaciones ancladas");
    auto* list = Gtk::manage(new Gtk::ListBox());
    list->set_selection_mode(Gtk::SELECTION_NONE);
    detail::add_wide(*pinned, *list);

    auto* add_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* app_combo = Gtk::manage(new Gtk::ComboBoxText());
    app_combo->append("launcher", "Menú de aplicaciones");
    app_combo->append("files", "Gestor de archivos");
    app_combo->append("settings", "Centro de configuración");
    app_combo->append("appearance", "Apariencia");
    const auto apps = xdg::load_applications();
    for (const auto& app : apps) {
        app_combo->append(app.id, app.name);
    }
    app_combo->set_active_id("launcher");
    auto* add_button = Gtk::manage(ui::text_button("Añadir", "secondary-button"));
    add_row->pack_start(*app_combo, Gtk::PACK_EXPAND_WIDGET);
    add_row->pack_start(*add_button, Gtk::PACK_SHRINK);
    detail::add_wide(*pinned, *add_row);

    auto rebuild = std::make_shared<std::function<void()>>();
    *rebuild = [&settings, list, rebuild]() {
        for (Gtk::Widget* child : list->get_children()) {
            list->remove(*child);
        }
        const std::vector<std::string> pinned_ids = settings.strv("dock-pinned");
        int index = 0;
        for (const std::string& id : pinned_ids) {
            auto* row = Gtk::manage(new Gtk::ListBoxRow());
            row->set_activatable(false);
            row->set_selectable(false);
            auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            box->set_margin_top(4);
            box->set_margin_bottom(4);
            box->set_margin_start(4);
            box->set_margin_end(4);
            box->pack_start(*ui::label(localized_special(id)), Gtk::PACK_EXPAND_WIDGET);
            auto* up = Gtk::manage(ui::icon_button("arrow-up", 14, Theme::current().icon, "Subir"));
            auto* down =
                Gtk::manage(ui::icon_button("arrow-down", 14, Theme::current().icon, "Bajar"));
            auto* remove = Gtk::manage(ui::icon_button("remove", 14, Theme::current().icon,
                                                       "Quitar del dock"));
            up->set_sensitive(index > 0);
            down->set_sensitive(index + 1 < static_cast<int>(pinned_ids.size()));
            const int position = index;
            up->signal_clicked().connect([&settings, rebuild, position]() {
                auto ids = settings.strv("dock-pinned");
                if (position > 0 && position < static_cast<int>(ids.size())) {
                    std::swap(ids[position], ids[position - 1]);
                    settings.set_strv("dock-pinned", ids);
                    (*rebuild)();
                }
            });
            down->signal_clicked().connect([&settings, rebuild, position]() {
                auto ids = settings.strv("dock-pinned");
                if (position >= 0 && position + 1 < static_cast<int>(ids.size())) {
                    std::swap(ids[position], ids[position + 1]);
                    settings.set_strv("dock-pinned", ids);
                    (*rebuild)();
                }
            });
            remove->signal_clicked().connect([&settings, rebuild, id]() {
                auto ids = settings.strv("dock-pinned");
                ids.erase(std::remove(ids.begin(), ids.end(), id), ids.end());
                settings.set_strv("dock-pinned", ids);
                (*rebuild)();
            });
            box->pack_start(*up, Gtk::PACK_SHRINK);
            box->pack_start(*down, Gtk::PACK_SHRINK);
            box->pack_start(*remove, Gtk::PACK_SHRINK);
            row->add(*box);
            row->show_all();
            list->append(*row);
            ++index;
        }
        if (pinned_ids.empty()) {
            auto* empty = Gtk::manage(new Gtk::ListBoxRow());
            empty->set_activatable(false);
            empty->set_selectable(false);
            auto* label = ui::label("No hay aplicaciones ancladas.", "dim-label");
            label->set_margin_top(4);
            label->set_margin_bottom(4);
            empty->add(*label);
            empty->show_all();
            list->append(*empty);
        }
    };
    (*rebuild)();

    add_button->signal_clicked().connect([&settings, app_combo, rebuild]() {
        const std::string id = app_combo->get_active_id();
        if (id.empty()) {
            return;
        }
        auto ids = settings.strv("dock-pinned");
        if (std::find(ids.begin(), ids.end(), id) == ids.end()) {
            ids.push_back(id);
            settings.set_strv("dock-pinned", ids);
        }
        (*rebuild)();
    });

    auto* restore = detail::section(page, "Restaurar");
    auto* restore_button =
        Gtk::manage(ui::text_button("Restaurar distribución del dock", "secondary-button"));
    detail::add_row(restore, "Valores del dock",
                    "Altura 72 px, iconos de 32 px, opacidad 0,85 y aplicaciones ancladas "
                    "predeterminadas.", restore_button);
    restore_button->signal_clicked().connect([parent, &settings, rebuild]() {
        ui::confirm(parent, "Restaurar dock",
                    "Se restaurarán la altura, el tamaño de los iconos, la opacidad, el "
                    "autoocultamiento y las aplicaciones ancladas.",
                    "Restaurar", [&settings, rebuild]() {
                        for (const std::string& key : settings.keys()) {
                            if (key.rfind("dock-", 0) == 0) {
                                settings.reset(key.c_str());
                            }
                        }
                        (*rebuild)();
                    });
    });
    return {page, [rebuild]() { (*rebuild)(); }};
}

Page build_notifications_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Notificaciones",
                                   "Comportamiento del servidor org.freedesktop.Notifications.");
    auto* general = detail::section(page, "General");
    detail::bind_bool(general, settings, "notifications-enabled", "Activación",
                      "Mostrar burbujas de notificación sobre el escritorio.");
    detail::bind_bool(general, settings, "notifications-dnd", "No molestar",
                      "Registrar notificaciones en el historial sin mostrarlas.");
    detail::bind_spin(general, settings, "notifications-duration", "Duración",
                      "Tiempo visible en milisegundos.", 1000, 60000, 500);
    detail::bind_spin(general, settings, "notifications-history-size", "Historial",
                      "Número máximo de notificaciones conservadas durante la sesión.", 10, 1000,
                      10);

    auto* apps = detail::section(page, "Preferencias por aplicación");
    auto* list = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
    detail::add_wide(*apps, *list);

    auto rebuild = std::make_shared<std::function<void()>>();
    *rebuild = [&settings, list, rebuild]() {
        detail::clear_box(*list);
        const auto values = detail::settings_dict(settings, "notifications-per-app");
        if (values.empty()) {
            list->pack_start(*detail::note("No hay preferencias específicas por aplicación."),
                             Gtk::PACK_SHRINK);
        }
        for (const auto& [app, preference] : values) {
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            row->pack_start(*ui::label(app), Gtk::PACK_EXPAND_WIDGET);
            auto* combo = Gtk::manage(new Gtk::ComboBoxText());
            combo->append("enabled", "Permitir");
            combo->append("silent", "Silenciar");
            combo->append("disabled", "Bloquear");
            combo->set_active_id(preference);
            combo->signal_changed().connect([&settings, combo, app]() {
                auto current =
                    detail::settings_dict(settings, "notifications-per-app");
                const std::string id = combo->get_active_id();
                if (!id.empty()) {
                    current[app] = id;
                    detail::set_settings_dict(settings, "notifications-per-app", current);
                }
            });
            auto* remove = Gtk::manage(
                ui::icon_button("remove", 14, Theme::current().icon, "Eliminar preferencia"));
            remove->signal_clicked().connect([&settings, rebuild, app]() {
                auto current = detail::settings_dict(settings, "notifications-per-app");
                current.erase(app);
                detail::set_settings_dict(settings, "notifications-per-app", current);
                (*rebuild)();
            });
            row->pack_start(*combo, Gtk::PACK_SHRINK);
            row->pack_start(*remove, Gtk::PACK_SHRINK);
            list->pack_start(*row, Gtk::PACK_SHRINK);
        }
        list->show_all();
    };
    (*rebuild)();

    auto* add = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* entry = Gtk::manage(new Gtk::Entry());
    entry->set_placeholder_text("Identificador de la aplicación");
    entry->set_hexpand(true);
    auto* preference = Gtk::manage(new Gtk::ComboBoxText());
    preference->append("enabled", "Permitir");
    preference->append("silent", "Silenciar");
    preference->append("disabled", "Bloquear");
    preference->set_active_id("enabled");
    auto* add_button = Gtk::manage(ui::text_button("Añadir", "secondary-button"));
    add->pack_start(*entry, Gtk::PACK_EXPAND_WIDGET);
    add->pack_start(*preference, Gtk::PACK_SHRINK);
    add->pack_start(*add_button, Gtk::PACK_SHRINK);
    detail::add_wide(*apps, *add);
    add_button->signal_clicked().connect([&settings, entry, preference, rebuild]() {
        const std::string app = entry->get_text();
        const std::string value = preference->get_active_id();
        if (app.empty() || value.empty()) {
            return;
        }
        auto current = detail::settings_dict(settings, "notifications-per-app");
        current[app] = value;
        detail::set_settings_dict(settings, "notifications-per-app", current);
        entry->set_text("");
        (*rebuild)();
    });

    (void)parent;
    return {page, [rebuild]() { (*rebuild)(); }};
}

Page build_datetime_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Fecha y hora", "Formato, zona horaria y sincronización.");
    auto* format = detail::section(page, "Formato");
    auto* clock = Gtk::manage(new Gtk::ComboBoxText());
    clock->append("24", "24 horas");
    clock->append("12", "12 horas con AM/PM");
    clock->set_active_id(settings.boolean("clock-use-24h") ? "24" : "12");
    detail::add_row(format, "Formato de hora", "Formato usado por el reloj del panel.", clock);
    clock->signal_changed().connect([&settings, clock]() {
        const bool use24 = clock->get_active_id() == "24";
        settings.set_bool("clock-use-24h", use24);
        settings.set_str("clock-format", use24 ? "%H:%M" : "%I:%M %p");
    });

    auto* date_entry = Gtk::manage(new Gtk::Entry());
    date_entry->set_text(settings.str("clock-date-format"));
    date_entry->set_width_chars(22);
    detail::add_row(format, "Formato de fecha",
                    "Cadena strftime, por ejemplo «%a, %d %b».", date_entry);
    date_entry->signal_changed().connect([&settings, date_entry]() {
        const std::string value = date_entry->get_text();
        if (!value.empty()) {
            settings.set_str("clock-date-format", value);
        }
    });
    auto* preview_label = ui::label("", "dim-label");
    detail::add_wide(*format, *preview_label);
    auto update_preview = [&settings, date_entry, preview_label]() {
        GDateTime* now = g_date_time_new_now_local();
        if (now == nullptr) {
            return;
        }
        const std::string pattern = date_entry->get_text().empty()
                                        ? settings.str("clock-date-format")
                                        : date_entry->get_text().raw();
        char* text = g_date_time_format(now, pattern.c_str());
        preview_label->set_text(text != nullptr ? std::string("Vista previa: ") + text : "");
        g_free(text);
        g_date_time_unref(now);
    };
    update_preview();
    date_entry->signal_changed().connect(update_preview);

    auto* zone = detail::section(page, "Zona horaria y sincronización");
    auto* timezone = Gtk::manage(new Gtk::ComboBoxText());
    for (const auto& [id, label] : available_timezones()) {
        timezone->append(id, label);
    }
    const std::string configured = settings.str("datetime-timezone");
    if (!timezone->set_active_id(configured)) {
        const std::string current = timezone_now();
        if (!current.empty()) {
            timezone->set_active_id(current);
        }
    }
    detail::add_row(zone, "Zona horaria",
                    "Zona configurada; «Sistema» mantiene la zona automática del sistema.",
                    timezone);
    timezone->signal_changed().connect([parent, &settings, timezone]() {
        const std::string id = timezone->get_active_id();
        if (id.empty()) {
            settings.set_str("datetime-timezone", "");
            return;
        }
        timedate_call("SetTimezone", g_variant_new("(sb)", id.c_str(), TRUE),
                      [parent, &settings, id](bool ok, const std::string& message) {
                          if (ok) {
                              settings.set_str("datetime-timezone", id);
                          } else {
                              ui::alert(parent, "Zona horaria",
                                        "No se pudo cambiar la zona horaria: " + message);
                          }
                      });
    });

    auto* ntp = Gtk::manage(new Gtk::Switch());
    ntp->set_active(settings.boolean("datetime-ntp"));
    detail::add_row(zone, "Sincronización automática",
                    "Usar NTP a través de systemd-timedated (puede requerir autorización).", ntp);
    ntp->signal_state_set().connect(
        [parent, &settings](bool state) {
            timedate_call("SetNTP", g_variant_new("(bb)", state, TRUE),
                          [parent, &settings, state](bool ok, const std::string& message) {
                              if (ok) {
                                  settings.set_bool("datetime-ntp", state);
                              } else {
                                  ui::alert(parent, "Sincronización automática",
                                            "No se pudo modificar NTP: " + message);
                              }
                          });
            return false;
        },
        false);
    return {page, update_preview};
}

Page build_about_page(Gtk::Window* parent, Settings& settings) {
    auto* page = detail::make_page("Acerca de", "Información de la versión y del entorno X11.");
    auto* card = detail::section(page, "Stellar Desktop");

    auto add = [card](const std::string& key, const std::string& value) {
        auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
        auto* name = ui::label(key, "settings-row-description");
        name->set_size_request(200, -1);
        row->pack_start(*name, Gtk::PACK_SHRINK);
        auto* data = ui::label(value, "settings-row-label");
        data->set_selectable(true);
        data->set_line_wrap(true);
        row->pack_start(*data, Gtk::PACK_EXPAND_WIDGET);
        card->pack_start(*row, Gtk::PACK_SHRINK);
    };

    add("Nombre", "Stellar Desktop");
    add("Versión", DESKTOP_VERSION);
    add("Sistema operativo", os_pretty_name());
    add("GTK", std::to_string(gtk_get_major_version()) + "." +
                  std::to_string(gtk_get_minor_version()) + "." +
                  std::to_string(gtk_get_micro_version()));
    const std::string display_name =
        Gdk::Display::get_default() ? Gdk::Display::get_default()->get_name().raw() : std::string();
    add("Sesión X11", !display_name.empty() ? display_name : "No disponible");

    std::string active = settings.str("wm-active");
    if (active.empty()) {
        active = x11::wm_name();
    }
    const std::string wm_name = active.empty() ? "Sin gestor de ventanas" : active;
    const std::string wm_binary = active.find("muffin") != std::string::npos ? "muffin" : "xfwm4";
    std::string wm_version = wm::installed_version(wm_binary);
    add("Gestor de ventanas activo", wm_name);
    add("Versión del gestor de ventanas", wm_version.empty() ? "No disponible" : wm_version);
    add("Compositor", x11::compositor_active() ? "Activo" : "Inactivo");
    add("Licencia", "GPL-3.0-or-later");
    add("Créditos", "Stellar Desktop; construido con GTK 3, gtkmm, Cairo y X11.");
    (void)parent;
    return {page, {}};
}

} // namespace desktop::settings
