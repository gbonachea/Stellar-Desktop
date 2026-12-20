#include "panel.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/theme.hpp"

#include <gdkmm/rgba.h>
#include <gdkmm/monitor.h>
#include <giomm/dbusconnection.h>
#include <glibmm/main.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/radiobutton.h>
#include <gtkmm/separatormenuitem.h>

#include <algorithm>

namespace desktop::panel {

using ui::add_class;

namespace {

void clear_box(Gtk::Box& box) {
    for (Gtk::Widget* child : box.get_children()) {
        box.remove(*child);
    }
}

Gtk::Box* row_box() {
    auto* row = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10);
    row->set_valign(Gtk::ALIGN_CENTER);
    return row;
}

bool action_available(const std::string& state) {
    return state == "yes" || state == "challenge";
}

struct SessionCallData {
    std::function<void(bool, std::string)> done;
};

void session_call_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<SessionCallData> context(static_cast<SessionCallData*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    const bool ok = error == nullptr;
    std::string message = error != nullptr ? error->message : "";
    if (error != nullptr) {
        g_error_free(error);
    }
    if (context->done) {
        context->done(ok, message);
    }
}

struct HistoryData {
    Gtk::Box* box{nullptr};
};

void history_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<HistoryData> context(static_cast<HistoryData*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    if (context->box == nullptr) {
        if (reply != nullptr) {
            g_variant_unref(reply);
        }
        return;
    }
    Gtk::Box* box = context->box;
    clear_box(*box);
    if (reply == nullptr) {
        box->pack_start(*ui::label("El servicio de notificaciones no está activo.", "dim-label"),
                        Gtk::PACK_SHRINK);
        box->show_all();
        return;
    }
    GVariantIter* iter = nullptr;
    g_variant_get(reply, "(a(ssss))", &iter);
    const gchar* app = nullptr;
    const gchar* summary = nullptr;
    const gchar* body = nullptr;
    const gchar* stamp = nullptr;
    int count = 0;
    const Palette& palette = Theme::current();
    while (g_variant_iter_next(iter, "(&s&s&s&s)", &app, &summary, &body, &stamp)) {
        auto* row = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8);
        row->set_margin_top(3);
        row->set_margin_bottom(3);
        row->pack_start(*ui::symbolic("bell", 16, palette.icon), Gtk::PACK_SHRINK);
        auto* text = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1);
        auto* title = ui::label(summary != nullptr ? summary : "", "settings-row-label");
        title->set_ellipsize(Pango::ELLIPSIZE_END);
        title->set_max_width_chars(28);
        text->pack_start(*title, Gtk::PACK_SHRINK);
        if (body && *body) {
            auto* description = ui::label(body, "settings-row-description");
            description->set_line_wrap(true);
            description->set_max_width_chars(38);
            text->pack_start(*description, Gtk::PACK_SHRINK);
        }
        auto* meta = ui::label(std::string(app != nullptr ? app : "") + "  " +
                                   (stamp != nullptr ? stamp : ""),
                               "dim-label");
        meta->set_ellipsize(Pango::ELLIPSIZE_END);
        meta->set_max_width_chars(32);
        text->pack_start(*meta, Gtk::PACK_SHRINK);
        row->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
        row->show_all();
        box->pack_start(*row, Gtk::PACK_SHRINK);
        ++count;
    }
    g_variant_iter_free(iter);
    g_variant_unref(reply);
    if (count == 0) {
        auto* empty = ui::label("Sin notificaciones recientes.", "dim-label");
        box->pack_start(*empty, Gtk::PACK_SHRINK);
    }
    box->show_all();
}

} // namespace

PanelPopup::PanelPopup(Gtk::Window& panel, Gtk::Button& anchor, const std::string& title)
    : Gtk::Window(Gtk::WINDOW_POPUP), panel_(panel), anchor_(anchor) {
    set_title(title);
    set_transient_for(panel);
    set_type_hint(Gdk::WINDOW_TYPE_HINT_POPUP_MENU);
    set_resizable(false);
    ui::round_popup_window(*this, 12);
    add_class(*this, "popup-window");
    scroll_.set_policy(Gtk::POLICY_AUTOMATIC, Gtk::POLICY_AUTOMATIC);
    scroll_.set_propagate_natural_width(true);
    scroll_.set_propagate_natural_height(true);
    add(scroll_);
    add_events(Gdk::BUTTON_PRESS_MASK | Gdk::KEY_PRESS_MASK);
    signal_button_press_event().connect([this](GdkEventButton* event) {
        int x, y;
        get_window()->get_origin(x, y);
        if (event->x_root >= x && event->x_root < x + get_width() &&
            event->y_root >= y && event->y_root < y + get_height()) return false;
        hide();
        return true;
    }, false);
    signal_key_press_event().connect([this](GdkEventKey* event) {
        if (event->keyval != GDK_KEY_Escape) return false;
        hide();
        return true;
    }, false);
    signal_hide().connect([this]() {
        if (grabbed_seat_) {
            gtk_grab_remove(GTK_WIDGET(gobj()));
            gdk_seat_ungrab(grabbed_seat_);
            grabbed_seat_ = nullptr;
        }
    });
}

void PanelPopup::set_content(Gtk::Widget& content) {
    scroll_.add(content);
    scroll_.show_all();
}

void PanelPopup::popup() {
    int px, py, ax, ay;
    panel_.get_window()->get_origin(px, py);
    anchor_.translate_coordinates(panel_, 0, 0, ax, ay);
    auto monitor = panel_.get_display()->get_monitor_at_window(panel_.get_window());
    Gdk::Rectangle bounds;
    monitor->get_geometry(bounds);
    const int y = py + panel_.get_height();
    scroll_.set_max_content_width(std::max(1, bounds.get_width() - 4));
    scroll_.set_max_content_height(std::max(1, bounds.get_y() + bounds.get_height() - y - 4));
    Gtk::Requisition minimum, natural;
    get_preferred_size(minimum, natural);
    // Hidden GTK windows can report a zero requisition; measure the visible child.
    if (natural.width == 0) scroll_.get_preferred_size(minimum, natural);
    const int width = std::min(bounds.get_width(), natural.width + 2);
    const int x = std::clamp(px + ax + anchor_.get_width() / 2 - width / 2,
                             bounds.get_x(), bounds.get_x() + bounds.get_width() - width);
    move(x, y);
    show();
    auto* seat = gdk_display_get_default_seat(get_display()->gobj());
    if (gdk_seat_grab(seat, get_window()->gobj(), GDK_SEAT_CAPABILITY_ALL, TRUE,
                      nullptr, nullptr, nullptr, nullptr) != GDK_GRAB_SUCCESS) {
        hide();
        return;
    }
    grabbed_seat_ = seat;
    gtk_grab_add(GTK_WIDGET(gobj()));
}

void PanelWindow::build_network_popover() {
    network_popover_ = std::make_unique<PanelPopup>(*this, wifi_button_, "Conexiones");
    network_content_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    network_content_->set_margin_top(12);
    network_content_->set_margin_bottom(12);
    network_content_->set_margin_start(14);
    network_content_->set_margin_end(14);
    network_content_->set_size_request(330, -1);

    auto* header = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8);
    header->pack_start(*ui::label("Conexiones", "popup-title"), Gtk::PACK_EXPAND_WIDGET);
    auto* scan = ui::icon_button("search", 16, Theme::current().icon, "Buscar redes");
    scan->signal_clicked().connect([this]() {
        network_.request_scan();
        network_popover_->hide();
        ui::alert(this, "Redes inalámbricas",
                  "Se ha solicitado un escaneo de redes cercanas.");
    });
    header->pack_start(*scan, Gtk::PACK_SHRINK);
    network_content_->pack_start(*header, Gtk::PACK_SHRINK);

    auto* toggle_row = row_box();
    wifi_switch_ = Gtk::manage(new Gtk::Switch());
    wifi_switch_->property_active().signal_changed().connect([this]() {
        if (updating_) {
            return;
        }
        const bool enabled = wifi_switch_->get_active();
        network_.set_wifi_enabled(enabled, [this, enabled](bool ok, std::string message) {
            if (!ok) {
                updating_ = true;
                wifi_switch_->set_active(!enabled);
                updating_ = false;
                network_popover_->hide();
                ui::alert(this, "Wi-Fi", "No se pudo cambiar el estado del Wi-Fi.\n" + message);
            }
        });
    });
    toggle_row->pack_start(*wifi_switch_, Gtk::PACK_SHRINK);
    auto* toggle_label = ui::label("Wi-Fi", "settings-row-label");
    toggle_label->set_xalign(0.0f);
    toggle_row->pack_start(*toggle_label, Gtk::PACK_EXPAND_WIDGET);
    network_content_->pack_start(*toggle_row, Gtk::PACK_SHRINK);

    network_status_ = Gtk::manage(new Gtk::Label());
    network_status_->set_xalign(0.0f);
    add_class(*network_status_, "dim-label");
    network_status_->set_line_wrap(true);
    network_content_->pack_start(*network_status_, Gtk::PACK_SHRINK);

    network_list_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    network_content_->pack_start(*network_list_, Gtk::PACK_SHRINK);

    network_content_->pack_start(*ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator"),
                                 Gtk::PACK_SHRINK);
    network_content_->pack_start(*ui::label("Conexiones guardadas", "popup-section"),
                                 Gtk::PACK_SHRINK);
    saved_list_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    network_content_->pack_start(*saved_list_, Gtk::PACK_SHRINK);

    auto* footer = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6);
    auto* details = ui::text_button("Configuración de red", "secondary-button");
    details->signal_clicked().connect([this]() {
        network_popover_->hide();
        open_settings("network");
    });
    footer->pack_start(*details, Gtk::PACK_SHRINK);
    network_content_->pack_end(*footer, Gtk::PACK_SHRINK);

    network_content_->show_all();
    network_popover_->set_content(*network_content_);
}

void PanelWindow::refresh_network_popover() {
    if (network_content_ == nullptr || network_list_ == nullptr) {
        return;
    }
    updating_ = true;
    wifi_switch_->set_active(network_.wifi_enabled());
    wifi_switch_->set_sensitive(network_.available() && network_.wifi_device_present());
    updating_ = false;
    clear_box(*network_list_);
    clear_box(*saved_list_);

    const Palette& palette = Theme::current();
    if (!network_.available()) {
        network_status_->set_text("NetworkManager no está disponible en este sistema.");
        network_status_->show();
    } else if (!network_.wifi_device_present()) {
        network_status_->set_text(network_.wired_connected()
                                      ? "Conexión por cable activa. No se detecta un adaptador Wi-Fi."
                                      : "No se detecta un adaptador Wi-Fi.");
        network_status_->show();
    } else {
        network_status_->set_text("Redes disponibles cerca de este equipo.");
    }

    int shown = 0;
    for (const auto& wifi : network_.networks()) {
        if (shown >= 8) {
            break;
        }
        auto* button = new Gtk::Button();
        button->set_relief(Gtk::RELIEF_NONE);
        button->set_focus_on_click(false);
        add_class(*button, "popup-row");
        auto* row = row_box();
        std::string icon = "wifi-low";
        if (wifi.strength >= 70) {
            icon = "wifi-high";
        } else if (wifi.strength >= 40) {
            icon = "wifi-medium";
        }
        row->pack_start(*ui::symbolic(icon, 18, palette.icon), Gtk::PACK_SHRINK);
        auto* text = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1);
        auto* name = ui::label(wifi.ssid, "settings-row-label");
        name->set_xalign(0.0f);
        name->set_ellipsize(Pango::ELLIPSIZE_END);
        name->set_max_width_chars(24);
        text->pack_start(*name, Gtk::PACK_SHRINK);
        const std::string detail =
            wifi.active ? "Conectada" : (wifi.security.empty() ? "Abierta" : wifi.security);
        text->pack_start(*ui::label(detail, "dim-label"), Gtk::PACK_SHRINK);
        row->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
        if (wifi.active) {
            row->pack_start(*ui::label("✓", "popup-icon"), Gtk::PACK_SHRINK);
        }
        button->add(*row);
        button->show_all();
        network::WifiNetwork copy = wifi;
        button->signal_clicked().connect([this, copy]() {
            network_popover_->hide();
            if (copy.active) {
                network_.disconnect_active([](bool, std::string) {});
            } else {
                connect_network(copy);
            }
        });
        network_list_->pack_start(*button, Gtk::PACK_SHRINK);
        ++shown;
    }
    if (shown == 0 && network_.available()) {
        if (!network_.wifi_enabled()) {
            network_list_->pack_start(*ui::label("El Wi-Fi está desactivado.", "dim-label"),
                                      Gtk::PACK_SHRINK);
        } else {
            network_list_->pack_start(*ui::label("No se encontraron redes.", "dim-label"),
                                      Gtk::PACK_SHRINK);
        }
    }

    for (const auto& saved : network_.saved_connections()) {
        auto* button = new Gtk::Button();
        button->set_relief(Gtk::RELIEF_NONE);
        button->set_focus_on_click(false);
        add_class(*button, "popup-row");
        auto* row = row_box();
        row->pack_start(*ui::symbolic(saved.type.find("wireless") != std::string::npos ? "wifi-high"
                                                                                       : "ethernet",
                                      18, palette.icon),
                        Gtk::PACK_SHRINK);
        auto* label = ui::label(saved.id, "settings-row-label");
        label->set_xalign(0.0f);
        label->set_ellipsize(Pango::ELLIPSIZE_END);
        label->set_max_width_chars(22);
        row->pack_start(*label, Gtk::PACK_EXPAND_WIDGET);
        if (saved.active) {
            row->pack_start(*ui::label("Conectada", "dim-label"), Gtk::PACK_SHRINK);
        } else {
            auto* forget = ui::text_button("Olvidar", "secondary-button");
            const std::string uuid = saved.uuid;
            forget->signal_clicked().connect([this, uuid]() {
                network_popover_->hide();
                ui::confirm(this, "Olvidar conexión",
                            "La conexión guardada se eliminará de NetworkManager.",
                            "Olvidar",
                            [this, uuid]() {
                                network_.forget(uuid, [this](bool ok, std::string message) {
                                    if (!ok) {
                                        ui::alert(this, "Olvidar conexión", message);
                                    }
                                });
                            });
            });
            row->pack_start(*forget, Gtk::PACK_SHRINK);
        }
        button->add(*row);
        button->show_all();
        saved_list_->pack_start(*button, Gtk::PACK_SHRINK);
    }
    if (saved_list_->get_children().empty()) {
        saved_list_->pack_start(*ui::label("Ninguna conexión guardada.", "dim-label"),
                                Gtk::PACK_SHRINK);
    }
    network_content_->show_all();
}

void PanelWindow::connect_network(const network::WifiNetwork& network) {
    if (network.secured && network.security.find("Enterprise") != std::string::npos) {
        GError* error = nullptr;
        if (!g_spawn_command_line_async("nm-connection-editor", &error)) {
            ui::alert(this, "Red empresarial",
                      "Se necesita el editor de conexiones de NetworkManager. " +
                          std::string(error->message));
            g_error_free(error);
        }
        return;
    }
    if (network.secured) {
        prompt_password(network);
        return;
    }
    network_.connect_to(network, "", [this, ssid = network.ssid](bool ok, std::string message) {
        if (!ok) {
            ui::alert(this, "Conectar a " + ssid,
                      "No se pudo establecer la conexión.\n" + message);
        }
    });
}

void PanelWindow::prompt_password(const network::WifiNetwork& network) {
    Gtk::Dialog dialog("Conectar a " + network.ssid, *this, true);
    dialog.set_default_size(380, -1);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    auto* accept = dialog.add_button("Conectar", Gtk::RESPONSE_OK);
    add_class(*accept, "accent-button");
    auto* content = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    content->set_margin_top(12);
    content->set_margin_bottom(12);
    content->set_margin_start(14);
    content->set_margin_end(14);
    content->pack_start(*ui::label("Introduce la contraseña de la red (" + network.security + ").",
                                   "dim-label"),
                        Gtk::PACK_SHRINK);
    auto* entry = Gtk::manage(new Gtk::Entry());
    entry->set_visibility(false);
    entry->set_placeholder_text("Contraseña");
    entry->set_activates_default(true);
    content->pack_start(*entry, Gtk::PACK_SHRINK);
    dialog.get_content_area()->pack_start(*content, Gtk::PACK_SHRINK);
    dialog.show_all();
    entry->grab_focus();
    const int response = dialog.run();
    const std::string password = entry->get_text().raw();
    if (response != Gtk::RESPONSE_OK || password.empty()) {
        return;
    }
    network::WifiNetwork copy = network;
    network_.connect_to(copy, password,
                        [this, ssid = network.ssid](bool ok, std::string message) {
                            if (!ok) {
                                ui::alert(this, "Conectar a " + ssid,
                                          "No se pudo establecer la conexión.\n" + message);
                            }
                        });
}

void PanelWindow::build_volume_popover() {
    volume_popover_ = std::make_unique<PanelPopup>(*this, volume_button_, "Sonido");
    volume_content_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    volume_content_->set_margin_top(12);
    volume_content_->set_margin_bottom(12);
    volume_content_->set_margin_start(14);
    volume_content_->set_margin_end(14);
    volume_content_->set_size_request(330, -1);
    volume_content_->pack_start(*ui::label("Sonido", "popup-title"), Gtk::PACK_SHRINK);

    volume_content_->pack_start(*ui::label("Salida", "popup-section"), Gtk::PACK_SHRINK);
    auto* output_row = row_box();
    output_mute_ = Gtk::manage(new Gtk::Button());
    output_mute_->set_relief(Gtk::RELIEF_NONE);
    output_mute_->set_focus_on_click(false);
    add_class(*output_mute_, "flat-button");
    output_mute_->add(*ui::symbolic("volume-high", 18, Theme::current().icon));
    output_mute_->signal_clicked().connect([this]() {
        audio_.toggle_output_mute();
    });
    output_row->pack_start(*output_mute_, Gtk::PACK_SHRINK);
    output_slider_ = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    output_slider_->set_range(0.0, 100.0);
    output_slider_->set_draw_value(false);
    output_slider_->set_hexpand(true);
    output_slider_->signal_value_changed().connect([this]() {
        if (updating_) {
            return;
        }
        audio_.set_output_volume(output_slider_->get_value());
    });
    output_row->pack_start(*output_slider_, Gtk::PACK_EXPAND_WIDGET);
    volume_content_->pack_start(*output_row, Gtk::PACK_SHRINK);
    output_devices_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
    volume_content_->pack_start(*output_devices_, Gtk::PACK_SHRINK);

    volume_content_->pack_start(*ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator"),
                                Gtk::PACK_SHRINK);
    volume_content_->pack_start(*ui::label("Entrada", "popup-section"), Gtk::PACK_SHRINK);
    auto* input_row = row_box();
    input_mute_ = Gtk::manage(new Gtk::Button());
    input_mute_->set_relief(Gtk::RELIEF_NONE);
    input_mute_->set_focus_on_click(false);
    add_class(*input_mute_, "flat-button");
    input_mute_->add(*ui::symbolic("volume-medium", 18, Theme::current().icon));
    input_mute_->signal_clicked().connect([this]() {
        if (!audio_.sources().empty()) {
            const auto source = audio_.sources().front();
            audio_.set_source_mute(source.index, !source.muted);
        }
    });
    input_row->pack_start(*input_mute_, Gtk::PACK_SHRINK);
    input_slider_ = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    input_slider_->set_range(0.0, 100.0);
    input_slider_->set_draw_value(false);
    input_slider_->set_hexpand(true);
    input_slider_->signal_value_changed().connect([this]() {
        if (updating_ || audio_.sources().empty()) {
            return;
        }
        audio_.set_source_volume(audio_.sources().front().index, input_slider_->get_value());
    });
    input_row->pack_start(*input_slider_, Gtk::PACK_EXPAND_WIDGET);
    volume_content_->pack_start(*input_row, Gtk::PACK_SHRINK);
    input_devices_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
    volume_content_->pack_start(*input_devices_, Gtk::PACK_SHRINK);

    volume_content_->pack_start(*ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator"),
                                Gtk::PACK_SHRINK);
    volume_content_->pack_start(*ui::label("Aplicaciones", "popup-section"), Gtk::PACK_SHRINK);
    streams_box_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1));
    volume_content_->pack_start(*streams_box_, Gtk::PACK_SHRINK);

    auto* details = ui::text_button("Configuración de sonido", "secondary-button");
    details->signal_clicked().connect([this]() {
        volume_popover_->hide();
        open_settings("sound");
    });
    volume_content_->pack_end(*details, Gtk::PACK_SHRINK);
    volume_content_->show_all();
    volume_popover_->set_content(*volume_content_);
}

void PanelWindow::refresh_volume_popover() {
    if (volume_content_ == nullptr) {
        return;
    }
    const Palette& palette = Theme::current();
    updating_ = true;
    output_slider_->set_value(audio_.output_volume());
    output_slider_->set_sensitive(audio_.available());
    output_slider_->set_tooltip_text(audio_.available() ? "Volumen de salida"
                                                        : "PulseAudio no está disponible");
    output_slider_->set_value(audio_.output_volume());
    updating_ = false;

    while (Gtk::Widget* child = output_mute_->get_child()) {
        output_mute_->remove();
        (void)child;
    }
    output_mute_->add(*ui::symbolic(
        audio_.output_muted() || audio_.output_volume() <= 0.5 ? "volume-muted" : "volume-high", 18,
        palette.icon));
    output_mute_->show_all();

    clear_box(*output_devices_);
    Gtk::RadioButton::Group output_group;
    bool first_output = true;
    for (const auto& sink : audio_.sinks()) {
        auto* button = Gtk::manage(new Gtk::RadioButton(sink.description.empty() ? sink.name
                                                                                 : sink.description));
        if (first_output) {
            output_group = button->get_group();
            first_output = false;
        } else {
            button->set_group(output_group);
        }
        button->set_active(sink.name == audio_.default_sink_name());
        button->set_mode(false);
        button->set_relief(Gtk::RELIEF_NONE);
        add_class(*button, "popup-row");
        const std::string name = sink.name;
        button->signal_toggled().connect([this, button, name]() {
            if (!updating_ && button->get_active()) {
                audio_.set_default_sink(name);
            }
        });
        output_devices_->pack_start(*button, Gtk::PACK_SHRINK);
    }
    if (audio_.sinks().empty()) {
        output_devices_->pack_start(*ui::label("Sin dispositivos de salida.", "dim-label"),
                                    Gtk::PACK_SHRINK);
    }

    clear_box(*input_devices_);
    Gtk::RadioButton::Group input_group;
    bool first_input = true;
    for (const auto& source : audio_.sources()) {
        if (!source.monitor_source.empty()) {
            continue;
        }
        auto* button = Gtk::manage(new Gtk::RadioButton(source.description.empty()
                                                           ? source.name
                                                           : source.description));
        if (first_input) {
            input_group = button->get_group();
            first_input = false;
        } else {
            button->set_group(input_group);
        }
        button->set_active(source.name == audio_.default_source_name());
        button->set_mode(false);
        button->set_relief(Gtk::RELIEF_NONE);
        add_class(*button, "popup-row");
        const std::string name = source.name;
        button->signal_toggled().connect([this, button, name]() {
            if (!updating_ && button->get_active()) {
                audio_.set_default_source(name);
            }
        });
        input_devices_->pack_start(*button, Gtk::PACK_SHRINK);
    }
    if (input_devices_->get_children().empty()) {
        input_devices_->pack_start(*ui::label("Sin dispositivos de entrada.", "dim-label"),
                                   Gtk::PACK_SHRINK);
    }
    if (!audio_.sources().empty()) {
        updating_ = true;
        input_slider_->set_value(audio_.sources().front().volume);
        input_slider_->set_sensitive(true);
        updating_ = false;
    } else {
        input_slider_->set_sensitive(false);
    }

    clear_box(*streams_box_);
    for (const auto& stream : audio_.streams()) {
        auto* row = row_box();
        auto* text = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 1);
        std::string title = stream.application.empty() ? stream.media_name : stream.application;
        if (title.empty()) {
            title = "Reproducción";
        }
        text->pack_start(*ui::label(title, "settings-row-label"), Gtk::PACK_SHRINK);
        text->pack_start(*ui::label(stream.media_name, "dim-label"), Gtk::PACK_SHRINK);
        row->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
        auto* slider = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
        slider->set_range(0.0, 100.0);
        slider->set_draw_value(false);
        slider->set_size_request(120, -1);
        slider->set_value(stream.volume);
        slider->signal_value_changed().connect([this, slider, stream]() {
            if (!updating_) {
                audio_.set_stream_volume(stream.index, slider->get_value());
            }
        });
        row->pack_start(*slider, Gtk::PACK_SHRINK);
        row->show_all();
        streams_box_->pack_start(*row, Gtk::PACK_SHRINK);
    }
    if (audio_.streams().empty()) {
        streams_box_->pack_start(*ui::label("No hay aplicaciones reproduciendo audio.", "dim-label"),
                                 Gtk::PACK_SHRINK);
    }
    volume_content_->show_all();
}

void PanelWindow::build_battery_popover() {
    battery_popover_ = std::make_unique<PanelPopup>(*this, battery_button_, "Energía");
    battery_content_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    battery_content_->set_margin_top(12);
    battery_content_->set_margin_bottom(12);
    battery_content_->set_margin_start(14);
    battery_content_->set_margin_end(14);
    battery_content_->set_size_request(300, -1);
    battery_content_->show_all();
    battery_popover_->set_content(*battery_content_);
}

void PanelWindow::refresh_battery_popover() {
    if (battery_content_ == nullptr) {
        return;
    }
    clear_box(*battery_content_);
    const Palette& palette = Theme::current();
    battery_content_->pack_start(*ui::label("Energía", "popup-title"), Gtk::PACK_SHRINK);
    const auto battery = power_.battery();
    auto* status_row = row_box();
    status_row->pack_start(*ui::symbolic(battery.state == 1 ? "battery-charging" : "battery-full",
                                         22, palette.icon),
                           Gtk::PACK_SHRINK);
    std::string status;
    if (!battery.present) {
        status = "Conectado a la red eléctrica";
    } else {
        status = std::to_string(battery.percentage) + " %";
        if (battery.state == 1) {
            status += " · cargando";
        } else if (battery.state == 2) {
            status += " · descargando";
        }
    }
    status_row->pack_start(*ui::label(status, "settings-row-label"), Gtk::PACK_EXPAND_WIDGET);
    battery_content_->pack_start(*status_row, Gtk::PACK_SHRINK);

    if (battery.present && battery.state == 2 && battery.time_to_empty > 0) {
        battery_content_->pack_start(
            *ui::label("Tiempo restante: " + std::to_string(static_cast<int>(battery.time_to_empty / 60.0)) +
                           " min",
                       "dim-label"),
            Gtk::PACK_SHRINK);
    }

    if (power_.profiles_available()) {
        battery_content_->pack_start(
            *ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator"), Gtk::PACK_SHRINK);
        battery_content_->pack_start(*ui::label("Perfil de energía", "popup-section"),
                                     Gtk::PACK_SHRINK);
        Gtk::RadioButton::Group group;
        bool first = true;
        const std::string active = power_.active_profile();
        for (const std::string& profile : power_.profiles()) {
            std::string label = profile;
            if (profile == "power-saver") {
                label = "Ahorro de energía";
            } else if (profile == "balanced") {
                label = "Equilibrado";
            } else if (profile == "performance") {
                label = "Rendimiento";
            }
            auto* button = Gtk::manage(new Gtk::RadioButton(label));
            if (first) {
                group = button->get_group();
                first = false;
            } else {
                button->set_group(group);
            }
            button->set_active(profile == active);
            button->set_mode(false);
            button->set_relief(Gtk::RELIEF_NONE);
            add_class(*button, "popup-row");
            button->signal_toggled().connect([this, button, profile]() {
                if (!updating_ && button->get_active()) {
                    power_.set_profile(profile, [this](bool ok, const std::string& message) {
                        if (!ok) {
                            battery_popover_->hide();
                            ui::alert(this, "Perfil de energía", message);
                        }
                    });
                }
            });
            battery_content_->pack_start(*button, Gtk::PACK_SHRINK);
        }
    }

    if (power_.brightness_available()) {
        battery_content_->pack_start(
            *ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator"), Gtk::PACK_SHRINK);
        battery_content_->pack_start(*ui::label("Brillo", "popup-section"), Gtk::PACK_SHRINK);
        auto* slider = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
        slider->set_range(0.0, 100.0);
        slider->set_draw_value(false);
        slider->set_value(power_.brightness_max() > 0
                              ? 100.0 * power_.brightness() / power_.brightness_max()
                              : 50.0);
        slider->signal_value_changed().connect([this, slider]() {
            if (updating_) {
                return;
            }
            const int value = static_cast<int>(
                std::lround(slider->get_value() * power_.brightness_max() / 100.0));
            power_.set_brightness(value, [this](bool ok, const std::string& message) {
                if (!ok) {
                    battery_popover_->hide();
                    ui::alert(this, "Brillo", message);
                }
            });
        });
        battery_content_->pack_start(*slider, Gtk::PACK_SHRINK);
    }

    auto* details = ui::text_button("Configuración de energía", "secondary-button");
    details->signal_clicked().connect([this]() {
        battery_popover_->hide();
        open_settings("power");
    });
    battery_content_->pack_end(*details, Gtk::PACK_SHRINK);
    battery_content_->show_all();
}

void PanelWindow::build_calendar_popover() {
    calendar_popover_ = std::make_unique<PanelPopup>(*this, time_button_, "Calendario");
    auto* content = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    content->set_margin_top(12);
    content->set_margin_bottom(12);
    content->set_margin_start(14);
    content->set_margin_end(14);
    content->set_size_request(300, -1);
    content->pack_start(*ui::label("Calendario", "popup-title"), Gtk::PACK_SHRINK);
    calendar_ = Gtk::manage(new Gtk::Calendar());
    content->pack_start(*calendar_, Gtk::PACK_SHRINK);
    content->show_all();
    calendar_popover_->set_content(*content);
}

void PanelWindow::build_notifications_popover() {
    notifications_popover_ = std::make_unique<PanelPopup>(*this, notifications_button_, "Notificaciones");
    auto* content = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    content->set_margin_top(12);
    content->set_margin_bottom(12);
    content->set_margin_start(14);
    content->set_margin_end(14);
    content->set_size_request(340, -1);
    auto* history_header = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 6);
    history_header->pack_start(*ui::label("Notificaciones", "popup-title"),
                               Gtk::PACK_EXPAND_WIDGET);
    auto* settings_button = ui::icon_button("settings", 16, Theme::current().icon,
                                            "Configurar notificaciones");
    settings_button->signal_clicked().connect([this]() {
        notifications_popover_->hide();
        open_settings("notifications");
    });
    history_header->pack_end(*settings_button, Gtk::PACK_SHRINK);
    content->pack_start(*history_header, Gtk::PACK_SHRINK);
    history_box_ = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    content->pack_start(*history_box_, Gtk::PACK_SHRINK);
    content->show_all();
    notifications_popover_->set_content(*content);
}

void PanelWindow::refresh_calendar_popover() {
    if (notifications_popover_ == nullptr || history_box_ == nullptr) {
        return;
    }
    clear_box(*history_box_);
    history_box_->pack_start(*ui::label("Cargando notificaciones…", "dim-label"),
                             Gtk::PACK_SHRINK);
    history_box_->show_all();
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        clear_box(*history_box_);
        history_box_->pack_start(*ui::label("Sin notificaciones recientes.", "dim-label"),
                                 Gtk::PACK_SHRINK);
        history_box_->show_all();
        return;
    }
    g_dbus_connection_call(bus, "org.desktop.Notifications", "/org/desktop/Notifications",
                           "org.desktop.Notifications", "GetHistory", nullptr, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, 3000, nullptr, &history_finished,
                           new HistoryData{history_box_});
    g_object_unref(bus);
}

void PanelWindow::show_power_menu(const GdkEvent* event) {
    auto* menu = ui::menu();
    const Palette& palette = Theme::current();
    Gtk::MenuItem* lock = ui::menu_icon_item("lock", "Bloquear sesión", palette.icon);
    lock->signal_activate().connect([this]() { request_system_action("lock"); });
    menu->append(*lock);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    Gtk::MenuItem* logout = ui::menu_icon_item("logout", "Cerrar sesión", palette.icon);
    logout->signal_activate().connect([this]() { confirm_power("logout"); });
    menu->append(*logout);

    Gtk::MenuItem* suspend = ui::menu_icon_item("suspend", "Suspender", palette.icon);
    suspend->set_sensitive(action_available(power_.can("suspend")));
    suspend->signal_activate().connect([this]() { confirm_power("suspend"); });
    menu->append(*suspend);

    Gtk::MenuItem* hibernate = ui::menu_icon_item("hibernate", "Hibernar", palette.icon);
    hibernate->set_sensitive(action_available(power_.can("hibernate")));
    hibernate->signal_activate().connect([this]() { confirm_power("hibernate"); });
    menu->append(*hibernate);

    Gtk::MenuItem* reboot = ui::menu_icon_item("reboot", "Reiniciar", palette.icon);
    reboot->set_sensitive(action_available(power_.can("reboot")));
    reboot->signal_activate().connect([this]() {
        confirm_power("reboot");
    });
    menu->append(*reboot);

    Gtk::MenuItem* shutdown = ui::menu_icon_item("power", "Apagar", palette.icon);
    shutdown->set_sensitive(action_available(power_.can("poweroff")));
    shutdown->signal_activate().connect([this]() { confirm_power("poweroff"); });
    menu->append(*shutdown);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::MenuItem* settings = ui::menu_icon_item("settings", "Configuración", palette.icon);
    settings->signal_activate().connect([this]() { open_settings("general"); });
    menu->append(*settings);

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
    menu->popup_at_widget(&power_button_, Gdk::GRAVITY_SOUTH_EAST, Gdk::GRAVITY_NORTH_EAST, event);
}

void PanelWindow::confirm_power(const std::string& action) {
    std::string title;
    std::string message;
    std::string accept = "Continuar";
    if (action == "logout") {
        title = "Cerrar sesión";
        message = "Se cerrarán todas las aplicaciones abiertas. Guarda tu trabajo antes de "
                  "continuar.";
        accept = "Cerrar sesión";
    } else if (action == "reboot") {
        title = "Reiniciar el equipo";
        message = "El equipo se reiniciará. Se cerrarán todas las aplicaciones abiertas.";
        accept = "Reiniciar";
    } else if (action == "poweroff") {
        title = "Apagar el equipo";
        message = "El equipo se apagará. Se cerrarán todas las aplicaciones abiertas.";
        accept = "Apagar";
    } else if (action == "suspend") {
        title = "Suspender";
        message = "El equipo entrará en suspensión.";
    } else if (action == "hibernate") {
        title = "Hibernar";
        message = "El equipo guardará el estado y se apagará.";
    } else {
        return;
    }
    ui::confirm(this, title, message, accept, [this, action]() {
        if (action == "logout") {
            ui::countdown(this, "Cerrar sesión",
                          "La sesión se cerrará de forma ordenada. Puedes cancelar la "
                          "operación durante la cuenta atrás.",
                          30, "Cerrar sesión ahora", [this]() {
                              call_session("Logout", [this](bool ok, std::string error) {
                                  if (!ok) {
                                      ui::alert(this, "Cerrar sesión",
                                                "No se pudo cerrar la sesión.\n" + error);
                                  }
                              });
                          });
            return;
        }
        if (action == "reboot" || action == "poweroff") {
            const bool reboot = action == "reboot";
            ui::countdown(this, reboot ? "Reiniciar el equipo" : "Apagar el equipo",
                          reboot ? "El equipo se reiniciará cuando termine la cuenta atrás."
                                 : "El equipo se apagará cuando termine la cuenta atrás.",
                          30, reboot ? "Reiniciar ahora" : "Apagar ahora",
                          [this, action]() { power_action(action); });
            return;
        }
        power_action(action);
    });
}

void PanelWindow::power_action(const std::string& action) {
    power_.request_action(action, true,
                          [this, action](bool ok, const std::string& message) {
                              if (!ok) {
                                  ui::alert(this, "Energía",
                                            "La acción '" + action + "' falló.\n" + message);
                              }
                          });
}

void PanelWindow::countdown_action(const std::string& title, const std::string& message,
                                   const std::string& method) {
    ui::countdown(this, title, message, 30, "Aplicar ahora", [this, method]() {
        call_session(method, [this](bool ok, std::string error) {
            if (!ok) {
                ui::alert(this, "Sesión", "No se pudo completar la acción.\n" + error);
            }
        });
    });
}

void PanelWindow::call_session(const std::string& method,
                               std::function<void(bool, std::string)> done) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        if (done) {
            done(false, "No hay conexión con el bus de sesión");
        }
        return;
    }
    g_dbus_connection_call(bus, "org.desktop.Session", "/org/desktop/Session",
                           "org.desktop.Session", method.c_str(), nullptr, nullptr,
                           G_DBUS_CALL_FLAGS_NONE, 30000, nullptr, &session_call_finished,
                           new SessionCallData{std::move(done)});
    g_object_unref(bus);
}

void PanelWindow::request_system_action(const std::string& action) {
    if (action == "logout" || action == "lock") {
        call_session(action == "logout" ? "Logout" : "Lock",
                     [this, action](bool ok, std::string error) {
                         (void)action;
                         if (!ok) {
                             ui::alert(this, "Sesión",
                                       "No se pudo ejecutar la acción.\n" + error);
                         }
                     });
        return;
    }
    call_session(action == "reboot" ? "Reboot"
                                    : action == "shutdown" ? "Shutdown" : "Suspend",
                 [this, action](bool ok, std::string error) {
                     (void)error;
                     if (!ok) {
                         power_action(action == "shutdown" ? "poweroff" : action);
                     }
                 });
}

} // namespace desktop::panel
