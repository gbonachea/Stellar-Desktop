#include "panel.hpp"

#include "desktop/common/clock.hpp"
#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"
#include "platform/x11/x11.hpp"
#include "services/applications/applications_service.hpp"

#include <gdkmm/screen.h>
#include <giomm/dbusconnection.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/separatormenuitem.h>
#include <gtkmm/switch.h>

#include <glib.h>

#include <algorithm>

namespace desktop::panel {

using ui::add_class;

namespace {

const char* kPanelIntrospection =
    "<node>"
    "  <interface name='org.desktop.Panel'>"
    "    <method name='ToggleLauncher'><arg type='b' direction='out'/></method>"
    "    <method name='AdjustVolume'><arg type='d' direction='in'/></method>"
    "    <method name='ToggleMute'><arg type='b' direction='out'/></method>"
    "    <method name='ShowNetwork'/>"
    "    <method name='ShowCalendar'/>"
    "  </interface>"
    "</node>";

void panel_method_call(GDBusConnection*, const gchar*, const gchar* object_path,
                       const gchar* interface_name, const gchar* method_name, GVariant* parameters,
                       GDBusMethodInvocation* invocation, gpointer data) {
    auto* panel = static_cast<PanelWindow*>(data);
    if (object_path == nullptr || interface_name == nullptr || method_name == nullptr ||
        std::string(interface_name) != "org.desktop.Panel") {
        g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                              "Método no soportado");
        return;
    }
    const std::string method(method_name);
    if (method == "ToggleLauncher") {
        panel->toggle_launcher();
        g_dbus_method_invocation_return_value(invocation,
                                              g_variant_new("(b)", panel->launcher_visible()));
        return;
    }
    if (method == "AdjustVolume") {
        double delta = 0.0;
        g_variant_get(parameters, "(d)", &delta);
        panel->adjust_volume(delta);
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    if (method == "ToggleMute") {
        panel->toggle_mute();
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    if (method == "ShowNetwork" || method == "ShowCalendar") {
        g_dbus_method_invocation_return_value(invocation, nullptr);
        return;
    }
    g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR, G_DBUS_ERROR_UNKNOWN_METHOD,
                                          "Método no soportado");
}

std::string battery_icon_name(const power::BatteryInfo& battery) {
    if (!battery.present) {
        return "ac-power";
    }
    if (battery.state == 1) {
        return "battery-charging";
    }
    if (battery.percentage >= 95) {
        return "battery-full";
    }
    if (battery.percentage >= 60) {
        return "battery-high";
    }
    if (battery.percentage >= 35) {
        return "battery-medium";
    }
    if (battery.percentage >= 15) {
        return "battery-low";
    }
    return "battery-empty";
}

std::string volume_icon_name(double volume, bool muted) {
    if (muted || volume <= 0.5) {
        return "volume-muted";
    }
    if (volume < 34.0) {
        return "volume-low";
    }
    if (volume < 67.0) {
        return "volume-medium";
    }
    return "volume-high";
}

std::string network_icon_name(const network::NetworkService& service) {
    if (!service.available()) {
        return "network-off";
    }
    if (service.wired_connected()) {
        return "ethernet";
    }
    if (!service.wifi_enabled()) {
        return "wifi-off";
    }
    if (!service.wifi_device_present()) {
        return "wifi-disconnected";
    }
    for (const auto& wifi : service.networks()) {
        if (wifi.active) {
            if (wifi.strength >= 70) {
                return "wifi-high";
            }
            if (wifi.strength >= 40) {
                return "wifi-medium";
            }
            return "wifi-low";
        }
    }
    return "wifi-disconnected";
}

} // namespace

PanelWindow::PanelWindow() {
    set_title("Stellar Panel");
    set_decorated(false);
    set_resizable(true);
    set_type_hint(Gdk::WINDOW_TYPE_HINT_DOCK);
    set_skip_taskbar_hint(true);
    set_skip_pager_hint(true);
    set_keep_above(true);
    if (auto screen = get_screen()) {
        auto visual = screen->get_rgba_visual();
        if (visual) {
            gtk_widget_set_visual(GTK_WIDGET(gobj()), visual->gobj());
        }
    }
    add_class(*this, "panel-window");
    const std::string active = settings_.str("wm-active");
    wm_ = wm::create_backend(active == "muffin" ? "muffin" : "xfwm4");
    launcher_ = std::make_unique<launcher::LauncherWindow>();

    build_layout();
    place_on_monitor();
    refresh_logo();
    refresh_clock();
    refresh_indicators();
    refresh_battery();

    signal_map().connect([this]() {
        gtk_window_stick(GTK_WINDOW(gobj()));
        if (auto window = get_window()) {
            const geom::Rect monitor = ui::monitor_rect(settings_.integer("panel-monitor"));
            const geom::Rect root = x11::root_geometry();
            const int height = settings_.integer("panel-height");
            int x = 0;
            int y = 0;
            window->get_position(x, y);
            const geom::Rect bounds{x, y, window->get_width(), height};
            x11::set_dock_properties(*window.get(),
                                     geom::make_strut(bounds, monitor, root, "top"));
        }
    });

    minute_connection_ = Glib::signal_timeout().connect(
        [this]() {
            refresh_clock();
            minute_connection_.disconnect();
            minute_connection_ = Glib::signal_timeout().connect(
                [this]() {
                    refresh_clock();
                    return true;
                },
                60000);
            return true;
        },
        clock::milliseconds_to_next_minute());

    network_.on_changed = [this]() { refresh_indicators(); };
    audio_.on_changed = [this]() { refresh_indicators(); };
    power_.on_changed = [this]() { refresh_battery(); };

    settings_.signal_changed().connect([this](const Glib::ustring& key) {
        if (key == "panel-height" || key == "panel-monitor") {
            place_on_monitor();
            update_strut();
            Glib::signal_idle().connect_once([this]() {
                place_on_monitor();
                update_strut();
            });
        } else if (key == "panel-show-logo" || key == "panel-show-clock" ||
                   key == "panel-show-date" || key == "panel-show-indicators" ||
                   key == "panel-logo-path" || key == "clock-format" ||
                   key == "clock-date-format") {
            refresh_logo();
            refresh_clock();
            refresh_indicators();
        } else if (key == "theme" || key == "icon-theme" || key == "accent-color" || key == "font-family" ||
                   key == "font-size" || key == "transparency" || key == "panel-opacity") {
            Theme::apply(settings_);
            refresh_logo();
            refresh_indicators();
        }
    });

    if (auto display = Gdk::Display::get_default()) {
        display->signal_monitor_added().connect([this](const Glib::RefPtr<Gdk::Monitor>&) {
            place_on_monitor();
            update_strut();
        });
        display->signal_monitor_removed().connect([this](const Glib::RefPtr<Gdk::Monitor>&) {
            place_on_monitor();
            update_strut();
        });
    }
    show_all();
    hide();
    show_all();
    Glib::signal_idle().connect_once([this]() {
        place_on_monitor();
        present();
        update_strut();
    });
}

PanelWindow::~PanelWindow() {
    if (minute_connection_.connected()) {
        minute_connection_.disconnect();
    }
}

void PanelWindow::build_layout() {
    const Palette& palette = Theme::current();
    root_.set_size_request(-1, settings_.integer("panel-height"));
    root_.set_valign(Gtk::ALIGN_FILL);

    left_.set_margin_start(25);
    left_.set_valign(Gtk::ALIGN_CENTER);
    left_.set_spacing(8);

    logo_button_.set_relief(Gtk::RELIEF_NONE);
    logo_button_.set_size_request(24, 24);
    logo_button_.set_focus_on_click(false);
    add_class(logo_button_, "flat-button");
    logo_button_.set_tooltip_text("Cuentas de usuario");
    logo_button_.signal_clicked().connect(sigc::mem_fun(*this, &PanelWindow::open_accounts));
    logo_button_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
            show_logo_menu(reinterpret_cast<GdkEvent*>(event), true);
            return true;
        }
        return false;
    });
    left_.pack_start(logo_button_, Gtk::PACK_SHRINK);

    sep_left_.set_size_request(1, 20);
    add_class(sep_left_, "panel-separator");
    sep_left_.set_margin_start(8);
    left_.pack_start(sep_left_, Gtk::PACK_SHRINK);

    time_button_.set_relief(Gtk::RELIEF_NONE);
    time_button_.set_focus_on_click(false);
    time_button_.set_margin_start(4);
    add_class(time_button_, "flat-button");
    time_label_.set_text("");
    add_class(time_label_, "panel-text");
    time_button_.add(time_label_);
    time_button_.set_tooltip_text("Fecha y calendario");
    time_button_.signal_clicked().connect([this]() { show_calendar(); });
    time_button_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
            show_logo_menu(reinterpret_cast<GdkEvent*>(event), false);
            return true;
        }
        return false;
    });
    left_.pack_start(time_button_, Gtk::PACK_SHRINK);


    root_.pack_start(left_, Gtk::PACK_SHRINK);
    auto* spacer = new Gtk::Box();
    spacer->set_hexpand(true);
    root_.pack_start(*spacer, Gtk::PACK_EXPAND_WIDGET);

    right_.set_margin_end(23);
    right_.set_valign(Gtk::ALIGN_CENTER);
    right_.set_spacing(10);

    notifications_button_.set_relief(Gtk::RELIEF_NONE);
    notifications_button_.set_focus_on_click(false);
    add_class(notifications_button_, "flat-button");
    notifications_button_.add(*ui::symbolic("bell", 22, palette.icon));
    notifications_button_.set_tooltip_text("Notificaciones");
    notifications_button_.signal_clicked().connect([this]() { show_notifications(); });
    right_.pack_start(notifications_button_, Gtk::PACK_SHRINK);

    wifi_button_.set_relief(Gtk::RELIEF_NONE);
    wifi_button_.set_focus_on_click(false);
    add_class(wifi_button_, "flat-button");
    wifi_image_ = ui::symbolic("wifi-off", 22, palette.icon);
    wifi_button_.add(*wifi_image_);
    wifi_button_.set_tooltip_text("Conexiones");
    wifi_button_.signal_clicked().connect([this]() { show_network(); });
    right_.pack_start(wifi_button_, Gtk::PACK_SHRINK);

    volume_button_.set_relief(Gtk::RELIEF_NONE);
    volume_button_.set_focus_on_click(false);
    add_class(volume_button_, "flat-button");
    volume_image_ = ui::symbolic("volume-high", 22, palette.icon);
    volume_button_.add(*volume_image_);
    volume_button_.set_tooltip_text("Sonido");
    volume_button_.signal_clicked().connect([this]() { show_volume(); });
    volume_button_.signal_scroll_event().connect([this](GdkEventScroll* event) {
        if (event->direction == GDK_SCROLL_UP) {
            adjust_volume(5.0);
            return true;
        }
        if (event->direction == GDK_SCROLL_DOWN) {
            adjust_volume(-5.0);
            return true;
        }
        return false;
    });
    volume_button_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 2) {
            toggle_mute();
            return true;
        }
        return false;
    });
    right_.pack_start(volume_button_, Gtk::PACK_SHRINK);

    battery_button_.set_relief(Gtk::RELIEF_NONE);
    battery_button_.set_focus_on_click(false);
    add_class(battery_button_, "flat-button");
    battery_image_ = ui::symbolic("battery-full", 22, palette.icon);
    battery_button_.add(*battery_image_);
    battery_button_.set_tooltip_text("Energía");
    battery_button_.signal_clicked().connect([this]() { show_battery(); });
    right_.pack_start(battery_button_, Gtk::PACK_SHRINK);

    sep_right_.set_size_request(1, 20);
    add_class(sep_right_, "panel-separator");
    right_.pack_start(sep_right_, Gtk::PACK_SHRINK);

    power_button_.set_relief(Gtk::RELIEF_NONE);
    power_button_.set_focus_on_click(false);
    add_class(power_button_, "flat-button");
    power_button_.add(*ui::symbolic("power", 22, palette.icon));
    power_button_.set_tooltip_text("Sesión y energía");
    power_button_.signal_clicked().connect([this]() {
        GdkEvent* event = gtk_get_current_event();
        show_power_menu(event);
        if (event != nullptr) {
            gdk_event_free(event);
        }
    });
    right_.pack_start(power_button_, Gtk::PACK_SHRINK);

    root_.pack_end(right_, Gtk::PACK_SHRINK);
    add(root_);
}

void PanelWindow::place_on_monitor() {
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    if (monitor.empty()) {
        return;
    }
    const int height = settings_.integer("panel-height");
    set_size_request(monitor.width, height);
    root_.set_size_request(-1, height);
    resize(monitor.width, height);
    if (auto window = get_window()) {
        window->resize(monitor.width, height);
    }
    move(monitor.x, monitor.y);
}

bool PanelWindow::on_map_event(GdkEventAny* event) {
    update_strut();
    return Gtk::Window::on_map_event(event);
}

bool PanelWindow::on_configure_event(GdkEventConfigure* event) {
    update_strut();
    return Gtk::Window::on_configure_event(event);
}

void PanelWindow::update_strut() {
    auto window = get_window();
    if (!window) {
        return;
    }
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    const geom::Rect root = x11::root_geometry();
    const int height = settings_.integer("panel-height");
    const geom::Rect bounds{monitor.x, monitor.y, monitor.width, height};
    x11::update_strut(*window.get(), geom::make_strut(bounds, monitor, root, "top"));
}

void PanelWindow::refresh_clock() {
    const bool show_clock = settings_.boolean("panel-show-clock");
    const bool show_date = settings_.boolean("panel-show-date");
    time_label_.set_text(clock::format_now(settings_.str("clock-format")));
    time_button_.set_tooltip_text(show_date
        ? clock::capitalize_words(clock::format_now(settings_.str("clock-date-format")))
        : "Calendario");
    time_button_.set_visible(show_clock);
    if (!show_clock) {
        sep_left_.set_visible(false);
    } else {
        sep_left_.set_visible(settings_.boolean("panel-show-logo"));
    }
}

void PanelWindow::refresh_logo() {
    const bool visible = settings_.boolean("panel-show-logo");
    logo_button_.set_visible(visible);
    if (!visible) {
        return;
    }
    const std::string custom = settings_.str("panel-logo-path");
    while (logo_button_.get_child() != nullptr) {
        logo_button_.remove();
    }
    const Palette& palette = Theme::current();
    if (!custom.empty() && Glib::file_test(custom, Glib::FILE_TEST_EXISTS)) {
        try {
            auto pixbuf = Gdk::Pixbuf::create_from_file(custom, 24, 24, true);
            if (pixbuf) {
                logo_button_.add(*ui::pixbuf_image(pixbuf));
                logo_button_.show_all();
                return;
            }
        } catch (const Glib::Error& error) {
            log::warning("No se pudo cargar el logotipo: " + custom);
        }
    }
    logo_button_.add(*ui::symbolic("logo", 24, palette.icon));
    logo_button_.show_all();
}

void PanelWindow::refresh_indicators() {
    const Palette& palette = Theme::current();
    const bool visible = settings_.boolean("panel-show-indicators");
    wifi_button_.set_visible(visible);
    volume_button_.set_visible(visible);
    battery_button_.set_visible(visible);
    sep_right_.set_visible(visible);
    power_button_.set_visible(settings_.boolean("panel-show-indicators"));

    wifi_image_->set(Icons::symbolic(network_icon_name(network_), 22, palette.icon));
    std::string network_tip = "Conexiones";
    if (!network_.available()) {
        network_tip = "NetworkManager no está disponible";
    } else if (network_.wired_connected()) {
        network_tip = "Ethernet conectado";
    } else {
        for (const auto& wifi : network_.networks()) {
            if (wifi.active) {
                network_tip = wifi.ssid + " (" + std::to_string(wifi.strength) + " %)";
                break;
            }
        }
    }
    wifi_button_.set_tooltip_text(network_tip);

    volume_image_->set(Icons::symbolic(volume_icon_name(audio_.output_volume(), audio_.output_muted()),
                                       22, palette.icon));
    if (!audio_.available()) {
        volume_button_.set_tooltip_text("El servidor de sonido no está disponible");
    } else {
        volume_button_.set_tooltip_text("Volumen " +
                                        std::to_string(static_cast<int>(audio_.output_volume())) +
                                        " %");
    }
}

void PanelWindow::refresh_battery() {
    const Palette& palette = Theme::current();
    const auto& battery = power_.battery();
    battery_image_->set(Icons::symbolic(battery_icon_name(battery), 22, palette.icon));
    if (!battery.present) {
        battery_button_.set_tooltip_text("Alimentación eléctrica");
    } else {
        std::string tip = std::to_string(battery.percentage) + " %";
        if (battery.state == 1) {
            tip += " · cargando";
        } else if (battery.state == 2) {
            tip += " · descargando";
        }
        battery_button_.set_tooltip_text(tip);
    }
}

void PanelWindow::export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection) {
    if (!connection) {
        return;
    }
    GError* error = nullptr;
    GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kPanelIntrospection, &error);
    if (node == nullptr || node->interfaces == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        if (node != nullptr) {
            g_dbus_node_info_unref(node);
        }
        return;
    }
    static const GDBusInterfaceVTable vtable = {&panel_method_call, nullptr, nullptr, {nullptr}};
    g_dbus_connection_register_object(connection->gobj(), "/org/desktop/Panel",
                                      node->interfaces[0], &vtable, this, nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    g_dbus_node_info_unref(node);
}

void PanelWindow::toggle_launcher() {
    if (!launcher_) {
        return;
    }
    if (launcher_->is_open()) {
        launcher_->close_menu();
        return;
    }
    const geom::Rect monitor = ui::monitor_rect(settings_.integer("panel-monitor"));
    const int dock_height = settings_.integer("dock-height");
    (void)monitor;
    launcher_->open_menu(dock_height);
}

bool PanelWindow::launcher_visible() const {
    return launcher_ && launcher_->is_open();
}

void PanelWindow::adjust_volume(double delta) {
    if (!audio_.available()) {
        return;
    }
    audio_.adjust_output_volume(delta);
}

void PanelWindow::toggle_mute() {
    if (!audio_.available()) {
        return;
    }
    audio_.toggle_output_mute();
}

void PanelWindow::open_settings(const std::string& page) {
    const std::string binary = g_find_program_in_path("stellar-settings") != nullptr
                                   ? "stellar-settings"
                                   : std::string(DESKTOP_BUILD_SCHEMA_DIR) + "/../stellar-settings";
    std::vector<std::string> argv = {binary, "--page", page};
    ui::spawn(argv, [this](bool ok, std::string output) {
        if (!ok) {
            ui::alert(this, "Centro de Configuración",
                      "No se pudo abrir el Centro de Configuración.\n" + output);
        }
    });
}

void PanelWindow::show_about() {
    std::string wm_name = "ninguno";
    std::string wm_version;
    if (wm_) {
        wm_name = wm_->name();
        wm_version = wm_->version();
        if (!wm_->running()) {
            wm_name += " (inactivo)";
        }
    }
    const bool compositor = wm_ && wm_->capabilities().compositing;
    const std::string message =
        "Stellar Desktop " + std::string(DESKTOP_VERSION) + "\n\n" +
        "GTK " + std::to_string(gtk_get_major_version()) + "." +
        std::to_string(gtk_get_minor_version()) + "." +
        std::to_string(gtk_get_micro_version()) + "\n" +
        "Sesión X11: " + (x11::wm_running() ? "activa" : "sin gestor de ventanas") + "\n" +
        "Gestor de ventanas: " + wm_name +
        (wm_version.empty() ? "" : " " + wm_version) + "\n" +
        "Compositor: " + (compositor ? "activo" : "no disponible") + "\n" +
        "Licencia: GPL-3.0-or-later";
    ui::alert(this, "Acerca de Stellar Desktop", message);
}

void PanelWindow::open_accounts() {
    ui::spawn({"stellar-accounts"}, [this](bool ok, const std::string& message) {
        if (!ok) ui::alert(this, "Cuentas de usuario", message);
    });
}

void PanelWindow::show_logo_menu(const GdkEvent* event, bool secondary) {
    auto* menu = ui::menu();
    const Palette& palette = Theme::current();
    if (secondary) {
        Gtk::MenuItem* panel = ui::menu_icon_item("appearance", "Configurar panel", palette.icon);
        panel->signal_activate().connect([this]() { open_settings("panel"); });
        menu->append(*panel);
        Gtk::MenuItem* logo = ui::menu_icon_item("appearance", "Cambiar logotipo", palette.icon);
        logo->signal_activate().connect([this]() { choose_logo(); });
        menu->append(*logo);
        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        Gtk::MenuItem* about = ui::menu_icon_item("info", "Acerca del escritorio", palette.icon);
        about->signal_activate().connect([this]() { show_about(); });
        menu->append(*about);
    } else {
        Gtk::MenuItem* apps = ui::menu_icon_item("launcher", "Aplicaciones", palette.icon);
        apps->signal_activate().connect([this]() { toggle_launcher(); });
        menu->append(*apps);
        Gtk::MenuItem* home = ui::menu_icon_item("home", "Carpeta personal", palette.icon);
        home->signal_activate().connect([this]() {
            applications::open_directory(Glib::get_home_dir());
        });
        menu->append(*home);
        Gtk::MenuItem* settings = ui::menu_icon_item("settings", "Configuración", palette.icon);
        settings->signal_activate().connect([this]() { open_settings("general"); });
        menu->append(*settings);
        Gtk::MenuItem* command = ui::menu_icon_item("launcher", "Ejecutar comando", palette.icon);
        command->signal_activate().connect([this]() { run_command_dialog(); });
        menu->append(*command);
        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        Gtk::MenuItem* about = ui::menu_icon_item("info", "Acerca del escritorio", palette.icon);
        about->signal_activate().connect([this]() { show_about(); });
        menu->append(*about);
        Gtk::MenuItem* logout = ui::menu_icon_item("logout", "Cerrar sesión", palette.icon);
        logout->signal_activate().connect([this]() { confirm_power("logout"); });
        menu->append(*logout);
    }
    menu->show_all();
    menu->signal_deactivate().connect([menu]() {
        menu->hide();
        g_idle_add(
            [](gpointer data) -> gboolean {
                delete static_cast<Gtk::Menu*>(data);
                return G_SOURCE_REMOVE;
            },
            menu);
    });
    menu->popup_at_pointer(event);
}

void PanelWindow::run_command_dialog() {
    Gtk::Dialog dialog("Ejecutar comando", *this, true);
    dialog.set_default_size(420, -1);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    Gtk::Button* accept = dialog.add_button("Ejecutar", Gtk::RESPONSE_OK);
    add_class(*accept, "accent-button");
    auto* entry = Gtk::manage(new Gtk::Entry());
    entry->set_placeholder_text("Orden y argumentos");
    entry->set_margin_top(10);
    entry->set_margin_bottom(10);
    entry->set_margin_start(12);
    entry->set_margin_end(12);
    dialog.get_content_area()->pack_start(*entry, Gtk::PACK_SHRINK);
    dialog.show_all();
    entry->grab_focus();
    const int response = dialog.run();
    const std::string command = entry->get_text().raw();
    if (response != Gtk::RESPONSE_OK || command.empty()) {
        return;
    }
    gchar** parsed = nullptr;
    gint count = 0;
    GError* error = nullptr;
    if (!g_shell_parse_argv(command.c_str(), &count, &parsed, &error)) {
        ui::alert(this, "Ejecutar comando",
                  error != nullptr ? error->message : "Orden no válida");
        if (error != nullptr) {
            g_error_free(error);
        }
        return;
    }
    std::vector<std::string> argv;
    for (gint i = 0; i < count; ++i) {
        argv.emplace_back(parsed[i]);
    }
    g_strfreev(parsed);
    ui::spawn(argv, [this](bool ok, std::string output) {
        if (!ok) {
            ui::alert(this, "Ejecutar comando",
                      "La orden falló.\n" + (output.empty() ? "Sin salida." : output));
        }
    });
}

void PanelWindow::choose_logo() {
    Gtk::FileChooserDialog dialog(*this, "Cambiar logotipo", Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    Gtk::Button* accept = dialog.add_button("Seleccionar", Gtk::RESPONSE_ACCEPT);
    add_class(*accept, "accent-button");
    auto filter = Gtk::FileFilter::create();
    filter->set_name("Imágenes SVG y PNG");
    filter->add_mime_type("image/svg+xml");
    filter->add_mime_type("image/png");
    dialog.add_filter(filter);
    if (dialog.run() == Gtk::RESPONSE_ACCEPT) {
        const std::string filename = dialog.get_filename();
        if (!filename.empty()) {
            settings_.set_str("panel-logo-path", filename);
            refresh_logo();
        }
    }
}

void PanelWindow::show_calendar() {
    if (!calendar_popover_) {
        build_calendar_popover();
    }
    calendar_popover_->popup();
}

void PanelWindow::show_notifications() {
    if (!notifications_popover_) build_notifications_popover();
    refresh_calendar_popover();
    notifications_popover_->popup();
}

void PanelWindow::show_network() {
    if (!network_popover_) {
        build_network_popover();
    }
    refresh_network_popover();
    network_popover_->popup();
}

void PanelWindow::show_volume() {
    if (!volume_popover_) {
        build_volume_popover();
    }
    refresh_volume_popover();
    volume_popover_->popup();
}

void PanelWindow::show_battery() {
    if (!battery_popover_) {
        build_battery_popover();
    }
    refresh_battery_popover();
    battery_popover_->popup();
}

} // namespace desktop::panel
