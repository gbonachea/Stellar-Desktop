#include "settings.hpp"

#include "settings_common.hpp"

#include "desktop/common/log.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"
#include "platform/x11/x11.hpp"
#include "services/applications/applications_service.hpp"
#include "services/audio/audio_service.hpp"
#include "services/bluetooth/bluetooth_service.hpp"
#include "services/display/display_service.hpp"
#include "services/network/network_service.hpp"
#include "services/power/power_service.hpp"
#include "services/session/input_service.hpp"
#include "wm/wm_backend.hpp"

#include <gdkmm/display.h>
#include <giomm/dbusconnection.h>
#include <glibmm/main.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/label.h>
#include <gtkmm/radiobutton.h>
#include <pango/pango.h>

#include <algorithm>
#include <cmath>
#include <cstdio>
#include <functional>
#include <map>
#include <memory>
#include <set>
#include <sstream>
#include <string>
#include <vector>

namespace desktop::settings {

namespace {

using namespace detail;

std::string compatibility_label(const std::string& value) {
    if (value == "compatible") {
        return "Compatible";
    }
    if (value == "incompatible") {
        return "No compatible";
    }
    if (value == "unavailable") {
        return "No disponible";
    }
    return "Compatibilidad sin verificar";
}

std::string active_wm_id(const Settings& settings) {
    std::string active = settings.str("wm-active");
    if (active.empty()) {
        active = x11::wm_name();
        std::transform(active.begin(), active.end(), active.begin(),
                       [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
        if (active.find("muffin") != std::string::npos) {
            return "muffin";
        }
        return "xfwm4";
    }
    return active;
}

void session_call(Gtk::Window* parent, const std::string& method) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (parent != nullptr) {
            ui::alert(parent, "Sesión",
                      "No se pudo contactar con el servicio de sesión: " +
                          std::string(error != nullptr ? error->message : "bus no disponible"));
        }
        if (error != nullptr) {
            g_error_free(error);
        }
        return;
    }
    g_dbus_connection_call(
        bus, "org.desktop.Session", "/org/desktop/Session", "org.desktop.Session",
        method.c_str(), nullptr, nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            std::unique_ptr<std::string> name(static_cast<std::string*>(data));
            GError* call_error = nullptr;
            GVariant* reply =
                g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &call_error);
            if (reply != nullptr) {
                g_variant_unref(reply);
            }
            if (call_error != nullptr) {
                log::warning("La llamada de sesión " + *name + " falló: " +
                             std::string(call_error->message));
                g_error_free(call_error);
            }
        },
        new std::string(method));
    g_object_unref(bus);
}

void show_wm_confirmation(Gtk::Window* parent, Settings& settings, const std::string& id,
                          const std::function<void()>& sync_radios) {
    auto* dialog = new Gtk::Dialog("Gestor de ventanas", *parent, true);
    dialog->add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog->add_button("Aplicar", Gtk::RESPONSE_APPLY);
    auto* logout = dialog->add_button("Cerrar sesión ahora", Gtk::RESPONSE_YES);
    ui::add_class(*logout, "danger-button");
    dialog->set_default_response(Gtk::RESPONSE_CANCEL);
    auto* label = ui::label(
        "El cambio de gestor de ventanas se aplicará la próxima vez que inicies sesión.",
        "settings-row-label");
    label->set_line_wrap(true);
    label->set_max_width_chars(52);
    label->set_margin_top(12);
    label->set_margin_bottom(12);
    label->set_margin_start(12);
    label->set_margin_end(12);
    dialog->get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
    dialog->signal_response().connect([dialog, parent, &settings, id, sync_radios,
                                       logout](int response) {
        dialog->hide();
        delete dialog;
        if (response == Gtk::RESPONSE_APPLY) {
            settings.set_str("wm-selected", id);
            sync_radios();
        } else if (response == Gtk::RESPONSE_YES) {
            sync_radios();
            ui::confirm(parent, "Cerrar sesión",
                        "¿Cerrar la sesión actual ahora? Se cerrarán las aplicaciones abiertas. "
                        "El gestor seleccionado se usará al volver a iniciar sesión.",
                        "Cerrar sesión",
                        [parent]() { session_call(parent, "Logout"); }, "danger-button");
        } else {
            sync_radios();
        }
        (void)logout;
    });
    dialog->show_all();
}

void show_display_confirmation(Gtk::Window* parent, display::DisplayService& service,
                               const std::vector<display::OutputConfig>& previous) {
    auto* dialog = new Gtk::Dialog("Confirmar cambios de pantalla", *parent, true);
    dialog->add_button("Revertir", Gtk::RESPONSE_CANCEL);
    auto* keep = dialog->add_button("Mantener cambios", Gtk::RESPONSE_OK);
    ui::add_class(*keep, "accent-button");
    dialog->set_default_response(Gtk::RESPONSE_OK);
    auto* label = Gtk::manage(new Gtk::Label());
    label->set_line_wrap(true);
    label->set_max_width_chars(50);
    label->set_margin_top(12);
    label->set_margin_bottom(12);
    label->set_margin_start(12);
    label->set_margin_end(12);
    dialog->get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);

    auto remaining = std::make_shared<int>(15);
    auto timer = std::make_shared<sigc::connection>();
    auto update = [label, remaining]() {
        label->set_text("Los cambios de resolución, orientación o posición se revertirán en " +
                        std::to_string(*remaining) +
                        " segundos si no los confirmas. Mantén la configuración si la imagen es "
                        "correcta.");
    };
    update();
    *timer = Glib::signal_timeout().connect(
        [dialog, remaining, timer, update]() {
            --(*remaining);
            if (*remaining <= 0) {
                timer->disconnect();
                dialog->response(Gtk::RESPONSE_CANCEL);
                return false;
            }
            update();
            return true;
        },
        1000);
    dialog->signal_response().connect(
        [dialog, &service, previous, timer](int response) {
            timer->disconnect();
            if (response != Gtk::RESPONSE_OK) {
                std::string error;
                if (!service.apply(previous, error)) {
                    ui::alert(nullptr, "Pantalla",
                              "No se pudo revertir la configuración anterior: " + error);
                }
            }
            dialog->hide();
            delete dialog;
        });
    dialog->show_all();
}

bool prompt_passkey(Gtk::Window* parent, const std::string& device, const std::string& passkey) {
    Gtk::Dialog dialog("Confirmación Bluetooth", *parent, true);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Confirmar", Gtk::RESPONSE_OK);
    dialog.set_default_response(Gtk::RESPONSE_OK);
    auto* label = ui::label("El dispositivo " + device + " solicita el código " + passkey + ".",
                            "settings-row-label");
    label->set_line_wrap(true);
    label->set_margin_top(12);
    label->set_margin_bottom(12);
    label->set_margin_start(12);
    label->set_margin_end(12);
    dialog.get_content_area()->pack_start(*label, Gtk::PACK_SHRINK);
    dialog.show_all();
    return dialog.run() == Gtk::RESPONSE_OK;
}

std::string prompt_pin(Gtk::Window* parent, const std::string& device) {
    Gtk::Dialog dialog("PIN Bluetooth", *parent, true);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Aceptar", Gtk::RESPONSE_OK);
    dialog.set_default_response(Gtk::RESPONSE_OK);
    auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    box->set_margin_top(12);
    box->set_margin_bottom(12);
    box->set_margin_start(12);
    box->set_margin_end(12);
    box->pack_start(*ui::label("Introduce el PIN solicitado por " + device + ".",
                               "settings-row-label"),
                    Gtk::PACK_SHRINK);
    auto* entry = Gtk::manage(new Gtk::Entry());
    entry->set_visibility(false);
    box->pack_start(*entry, Gtk::PACK_SHRINK);
    dialog.get_content_area()->pack_start(*box, Gtk::PACK_SHRINK);
    dialog.show_all();
    std::string pin;
    if (dialog.run() == Gtk::RESPONSE_OK) {
        pin = entry->get_text();
    }
    return pin;
}

} // namespace

Page build_wm_page(Gtk::Window* parent, Settings& settings) {
    auto* page = make_page("Gestor de ventanas",
                           "Xfwm4 es el gestor predeterminado; Muffin solo se habilita cuando "
                           "está instalado y su compatibilidad X11 ha sido verificada.");

    auto infos = wm::detect_backends();
    auto* selection = section(page, "Selección para el próximo inicio de sesión");

    struct RadioState {
        std::map<std::string, Gtk::RadioButton*> radios;
        bool updating{false};
        std::function<void()> sync;
    };
    auto state = std::make_shared<RadioState>();

    Gtk::RadioButton* first = nullptr;
    Gtk::RadioButton::Group group;
    for (const auto& info : infos) {
        auto* radio = Gtk::manage(new Gtk::RadioButton());
        if (first == nullptr) {
            first = radio;
            group = radio->get_group();
        } else {
            radio->set_group(group);
        }
        state->radios[info.id] = radio;
        std::string detail = "Versión: " + (info.version.empty() ? "no disponible" : info.version) +
                             " · " + (info.installed ? "Instalado" : "No instalado") + " · " +
                             compatibility_label(info.compatibility) +
                             (info.running ? " · En uso ahora" : "");
        add_row(selection, info.name, detail, radio);
        const bool selectable =
            info.installed && !(info.id == "muffin" && info.compatibility == "incompatible");
        radio->set_sensitive(selectable);
        if (!selectable) {
            radio->set_tooltip_text(info.detail.empty()
                                        ? "El gestor no está disponible en este sistema."
                                        : info.detail);
        } else {
            radio->set_tooltip_text(info.detail);
        }
    }

    state->sync = [state, &settings]() {
        state->updating = true;
        const std::string selected = settings.str("wm-selected");
        const std::string active = settings.str("wm-active");
        for (auto& [id, radio] : state->radios) {
            radio->set_active(id == selected);
        }
        if (state->radios.count(selected) == 0 && state->radios.count(active) != 0) {
            state->radios[active]->set_active(true);
        }
        state->updating = false;
    };
    state->sync();

    for (const auto& info : infos) {
        Gtk::RadioButton* radio = state->radios[info.id];
        radio->signal_toggled().connect([parent, &settings, state, id = info.id, radio]() {
            if (state->updating || !radio->get_active()) {
                return;
            }
            if (id == settings.str("wm-selected")) {
                return;
            }
            show_wm_confirmation(parent, settings, id, state->sync);
            if (settings.str("wm-selected") != id) {
                state->sync();
            }
        });
    }

    auto* active_card = section(page, "Estado actual");
    std::string active = settings.str("wm-active");
    if (active.empty()) {
        active = x11::wm_name();
    }
    add_row(active_card, "Gestor activo",
            active.empty() ? "No se detectó un gestor de ventanas EWMH." : active, nullptr);
    add_row(active_card, "Compositor",
            x11::compositor_active() ? "Compositor activo" : "Compositor inactivo", nullptr);

    auto* config = section(page, "Configuración común");
    auto backend = wm::create_backend(active_wm_id(settings));
    if (!backend->running()) {
        add_wide(*config, *note("La configuración solo está disponible cuando el gestor "
                                "seleccionado está gestionando la sesión actual."));
    } else {
        wm::BackendConfig current = backend->read_config();
        struct Form {
            std::shared_ptr<wm::WindowManagerBackend> backend;
            wm::BackendConfig config;
            Gtk::ComboBoxText* theme{nullptr};
            Gtk::FontButton* font{nullptr};
            Gtk::Entry* buttons{nullptr};
            Gtk::Switch* focus{nullptr};
            Gtk::Switch* compositing{nullptr};
            Gtk::Switch* shadows{nullptr};
            std::vector<std::string> themes;
        };
        auto form = std::make_shared<Form>();
        form->backend = backend;
        form->config = current;

        if (current.can_theme) {
            form->themes = backend->decoration_themes();
            auto* combo = Gtk::manage(new Gtk::ComboBoxText());
            for (const std::string& theme : form->themes) {
                combo->append(theme, theme);
            }
            if (!current.theme.empty()) {
                if (!combo->set_active_id(current.theme)) {
                    combo->append(current.theme, current.theme);
                    combo->set_active_id(current.theme);
                }
            }
            form->theme = combo;
            add_row(config, "Decoraciones", "Tema de decoración de ventanas de Xfwm4.", combo);
        }
        if (current.can_title_font) {
            auto* font = Gtk::manage(new Gtk::FontButton(
                current.title_font.empty() ? "Sans Bold 9" : current.title_font));
            font->set_use_font(true);
            font->set_use_size(true);
            form->font = font;
            add_row(config, "Fuente del título", "Tipografía de la barra de título.", font);
        }
        if (current.can_buttons) {
            auto* entry = Gtk::manage(new Gtk::Entry());
            entry->set_text(current.button_layout);
            entry->set_width_chars(16);
            form->buttons = entry;
            add_row(config, "Botones de ventana",
                    "Disposición estilo Xfwm4, por ejemplo «O|HMC».", entry);
        }
        if (current.can_focus) {
            auto* toggle = Gtk::manage(new Gtk::Switch());
            toggle->set_active(current.click_to_focus);
            form->focus = toggle;
            add_row(config, "Enfoque", "Enfocar ventanas al hacer clic.", toggle);
        }
        if (current.can_compositing) {
            auto* toggle = Gtk::manage(new Gtk::Switch());
            toggle->set_active(current.compositing);
            form->compositing = toggle;
            add_row(config, "Composición", "Compositor integrado del gestor de ventanas.", toggle);
        }
        if (current.can_shadows) {
            auto* toggle = Gtk::manage(new Gtk::Switch());
            toggle->set_active(current.shadows);
            form->shadows = toggle;
            add_row(config, "Sombras", "Sombras de ventana del compositor.", toggle);
        }
        if (!current.writable) {
            add_wide(*config,
                     *note(current.detail.empty()
                               ? "El gestor no expone opciones de escritura verificadas."
                               : current.detail));
        }
        auto* apply = Gtk::manage(ui::text_button("Aplicar configuración", "accent-button"));
        apply->set_sensitive(current.writable);
        add_wide(*config, *apply);
        apply->signal_clicked().connect([parent, form]() {
            wm::BackendConfig next = form->config;
            if (form->theme != nullptr) {
                const std::string theme = form->theme->get_active_id();
                if (!theme.empty()) {
                    next.theme = theme;
                }
            }
            if (form->font != nullptr) {
                const std::string name = form->font->get_font_name();
                if (!name.empty()) {
                    next.title_font = name;
                }
            }
            if (form->buttons != nullptr) {
                const std::string layout = form->buttons->get_text();
                if (!layout.empty()) {
                    next.button_layout = layout;
                }
            }
            if (form->focus != nullptr) {
                next.click_to_focus = form->focus->get_active();
            }
            if (form->compositing != nullptr) {
                next.compositing = form->compositing->get_active();
            }
            if (form->shadows != nullptr) {
                next.shadows = form->shadows->get_active();
            }
            if (!form->backend->apply_config(next)) {
                ui::alert(parent, "Gestor de ventanas",
                          "El gestor no pudo aplicar la configuración solicitada. Comprueba que "
                          "las propiedades existan en esta versión.");
            }
        });
    }
    return {page, {}};
}

Page build_display_page(Gtk::Window* parent, Settings& settings, display::DisplayService& display) {
    auto* page = make_page("Pantalla",
                           "Resolución, frecuencia, orientación y monitor principal mediante "
                           "XRandR. Los cambios se aplican con confirmación y reversión.");
    if (!display.available()) {
        auto* card = section(page, "Pantalla");
        add_wide(*card, *note("XRandR no está disponible en esta sesión X11."));
        return {page, {}};
    }
    const auto outputs = display.outputs();
    struct Row {
        display::OutputInfo info;
        Gtk::Switch* enabled{nullptr};
        Gtk::ComboBoxText* mode{nullptr};
        Gtk::ComboBoxText* rotation{nullptr};
        Gtk::RadioButton* primary{nullptr};
    };
    auto rows = std::make_shared<std::vector<Row>>();
    auto* card = section(page, "Salidas conectadas");
    Gtk::RadioButton* first_primary = nullptr;
    Gtk::RadioButton::Group primary_group;
    int connected = 0;
    for (const auto& output : outputs) {
        if (!output.connected) {
            continue;
        }
        ++connected;
        auto* box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
        box->set_margin_top(4);
        box->set_margin_bottom(4);
        auto* header = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        header->pack_start(*ui::label(output.name, "settings-row-label"),
                           Gtk::PACK_EXPAND_WIDGET);
        auto* enable = Gtk::manage(new Gtk::Switch());
        enable->set_active(output.enabled);
        header->pack_end(*enable, Gtk::PACK_SHRINK);
        box->pack_start(*header, Gtk::PACK_SHRINK);

        auto* controls = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        auto* mode = Gtk::manage(new Gtk::ComboBoxText());
        std::set<std::string> seen;
        for (const auto& entry : output.modes) {
            const std::string id = std::to_string(entry.id);
            char label[64];
            g_snprintf(label, sizeof(label), "%dx%d @ %.2f Hz", entry.width, entry.height,
                       entry.refresh);
            if (seen.insert(std::string(label)).second) {
                mode->append(id, label);
            }
        }
        if (!output.modes.empty()) {
            mode->set_active_id(std::to_string(output.current.id));
            if (mode->get_active_id().empty()) {
                mode->set_active_id(std::to_string(output.modes.front().id));
            }
        }
        auto* rotation = Gtk::manage(new Gtk::ComboBoxText());
        rotation->append("1", "Normal");
        rotation->append("2", "90°");
        rotation->append("4", "180°");
        rotation->append("8", "270°");
        rotation->set_active_id(std::to_string(output.rotation > 0 ? output.rotation : 1));
        auto* primary = Gtk::manage(new Gtk::RadioButton("Principal"));
        if (first_primary == nullptr) {
            first_primary = primary;
            primary_group = primary->get_group();
        } else {
            primary->set_group(primary_group);
        }
        primary->set_active(output.primary);
        controls->pack_start(*mode, Gtk::PACK_EXPAND_WIDGET);
        controls->pack_start(*rotation, Gtk::PACK_SHRINK);
        controls->pack_start(*primary, Gtk::PACK_SHRINK);
        box->pack_start(*controls, Gtk::PACK_SHRINK);
        card->pack_start(*box, Gtk::PACK_SHRINK);
        rows->push_back(Row{output, enable, mode, rotation, primary});
    }
    if (connected == 0) {
        add_wide(*card, *note("No hay salidas XRandR conectadas."));
    }

    detail::add_row(card, "Frecuencias y escalado",
                    "Se ofrecen únicamente los modos anunciados por XRandR. El escalado entero "
                    "depende de la configuración de la sesión X11.", nullptr);
    auto* apply = Gtk::manage(ui::text_button("Aplicar cambios de pantalla", "accent-button"));
    apply->set_sensitive(connected > 0);
    add_wide(*card, *apply);
    apply->signal_clicked().connect([parent, rows, &display]() {
        std::vector<display::OutputConfig> configs;
        for (const auto& row : *rows) {
            display::OutputConfig config;
            config.name = row.info.name;
            config.enabled = row.enabled->get_active();
            if (config.enabled) {
                const std::string mode = row.mode->get_active_id();
                const std::string rotation = row.rotation->get_active_id();
                if (mode.empty()) {
                    ui::alert(parent, "Pantalla",
                              "La salida " + row.info.name + " no tiene un modo seleccionado.");
                    return;
                }
                config.mode_id = static_cast<std::uint32_t>(std::stoul(mode));
                config.rotation = std::stoi(rotation);
                config.primary = row.primary->get_active();
            }
            configs.push_back(config);
        }
        const auto previous = display.snapshot();
        std::string error;
        if (!display.apply(configs, error)) {
            ui::alert(parent, "Pantalla", "No se pudo aplicar la configuración: " + error);
            return;
        }
        show_display_confirmation(parent, display, previous);
    });
    (void)settings;
    return {page, {}};
}

Page build_sound_page(Gtk::Window* parent, Settings& settings, audio::AudioService& audio) {
    auto* page = make_page("Sonido", "Dispositivos y volumen a través de PulseAudio o pipewire.");
    (void)parent;
    (void)settings;
    if (!audio.available()) {
        auto* card = section(page, "Servidor de audio");
        add_wide(*card, *note(audio.last_error().empty()
                                  ? "El servidor de audio no está disponible."
                                  : audio.last_error()));
        return {page, {}};
    }
    auto* output = section(page, "Salida");
    auto* sinks = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    add_wide(*output, *sinks);
    auto* input = section(page, "Entrada");
    auto* sources = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    add_wide(*input, *sources);
    auto* streams_card = section(page, "Volumen por aplicación");
    auto* streams = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
    add_wide(*streams_card, *streams);

    auto refresh = [&audio, sinks, sources, streams]() {
        clear_box(*sinks);
        clear_box(*sources);
        clear_box(*streams);

        auto* sink_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        auto* sink_combo = Gtk::manage(new Gtk::ComboBoxText());
        for (const auto& sink : audio.sinks()) {
            sink_combo->append(sink.name,
                               sink.description.empty() ? sink.name : sink.description);
        }
        if (!audio.default_sink_name().empty()) {
            sink_combo->set_active_id(audio.default_sink_name());
        }
        sink_combo->signal_changed().connect([&audio, sink_combo]() {
            const std::string name = sink_combo->get_active_id();
            if (!name.empty()) {
                audio.set_default_sink(name);
            }
        });
        sink_row->pack_start(*ui::label("Dispositivo predeterminado", "settings-row-description"),
                             Gtk::PACK_SHRINK);
        sink_row->pack_start(*sink_combo, Gtk::PACK_EXPAND_WIDGET);
        sinks->pack_start(*sink_row, Gtk::PACK_SHRINK);

        auto* volume_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        auto* volume = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
        volume->set_range(0, 100);
        volume->set_value(audio.output_volume() * 100.0);
        volume->set_hexpand(true);
        volume->signal_value_changed().connect(
            [&audio, volume]() { audio.set_output_volume(volume->get_value() / 100.0); });
        auto* mute = Gtk::manage(new Gtk::CheckButton("Silencio"));
        mute->set_active(audio.output_muted());
        mute->signal_toggled().connect(
            [&audio, mute]() { audio.set_output_mute(mute->get_active()); });
        volume_row->pack_start(*ui::label("Volumen", "settings-row-description"),
                               Gtk::PACK_SHRINK);
        volume_row->pack_start(*volume, Gtk::PACK_EXPAND_WIDGET);
        volume_row->pack_start(*mute, Gtk::PACK_SHRINK);
        sinks->pack_start(*volume_row, Gtk::PACK_SHRINK);

        auto* source_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        auto* source_combo = Gtk::manage(new Gtk::ComboBoxText());
        for (const auto& source : audio.sources()) {
            source_combo->append(source.name,
                                 source.description.empty() ? source.name : source.description);
        }
        if (!audio.default_source_name().empty()) {
            source_combo->set_active_id(audio.default_source_name());
        }
        source_combo->signal_changed().connect([&audio, source_combo]() {
            const std::string name = source_combo->get_active_id();
            if (!name.empty()) {
                audio.set_default_source(name);
            }
        });
        source_row->pack_start(*ui::label("Micrófono predeterminado", "settings-row-description"),
                               Gtk::PACK_SHRINK);
        source_row->pack_start(*source_combo, Gtk::PACK_EXPAND_WIDGET);
        sources->pack_start(*source_row, Gtk::PACK_SHRINK);

        const auto& list = audio.streams();
        if (list.empty()) {
            streams->pack_start(*note("No hay aplicaciones reproduciendo audio."),
                                Gtk::PACK_SHRINK);
        }
        for (const auto& stream : list) {
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            std::string name = stream.application.empty() ? stream.media_name : stream.application;
            if (!stream.media_name.empty() && name != stream.media_name) {
                name += " — " + stream.media_name;
            }
            row->pack_start(*ui::label(name.empty() ? "Aplicación" : name,
                                       "settings-row-description"),
                            Gtk::PACK_SHRINK);
            auto* scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
            scale->set_range(0, 100);
            scale->set_value(stream.volume * 100.0);
            scale->set_hexpand(true);
            const std::uint32_t index = stream.index;
            scale->signal_value_changed().connect([&audio, scale, index]() {
                audio.set_stream_volume(index, scale->get_value() / 100.0);
            });
            auto* mute = Gtk::manage(new Gtk::CheckButton("Silencio"));
            mute->set_active(stream.muted);
            mute->signal_toggled().connect(
                [&audio, mute, index]() { audio.set_stream_mute(index, mute->get_active()); });
            row->pack_start(*scale, Gtk::PACK_EXPAND_WIDGET);
            row->pack_start(*mute, Gtk::PACK_SHRINK);
            streams->pack_start(*row, Gtk::PACK_SHRINK);
        }
        sinks->show_all();
        sources->show_all();
        streams->show_all();
    };
    audio.on_changed = refresh;
    audio.refresh();
    refresh();
    return {page, refresh};
}

Page build_network_page(Gtk::Window* parent, Settings& settings, network::NetworkService& network) {
    auto* page = make_page("Red", "Wi-Fi, Ethernet, conexiones guardadas e información de red.");
    (void)settings;
    if (!network.available()) {
        auto* card = section(page, "NetworkManager");
        add_wide(*card, *note(network.last_error().empty()
                                  ? "NetworkManager no está disponible en el bus del sistema."
                                  : network.last_error()));
        return {page, {}};
    }
    auto* status = section(page, "Estado");
    auto* status_box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
    add_wide(*status, *status_box);

    auto* wifi_card = section(page, "Redes inalámbricas");
    auto* wifi_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* wifi_switch = Gtk::manage(new Gtk::Switch());
    auto* scan = Gtk::manage(ui::text_button("Escanear", "secondary-button"));
    wifi_row->pack_start(*ui::label("Wi-Fi", "settings-row-label"), Gtk::PACK_EXPAND_WIDGET);
    wifi_row->pack_start(*wifi_switch, Gtk::PACK_SHRINK);
    wifi_row->pack_start(*scan, Gtk::PACK_SHRINK);
    add_wide(*wifi_card, *wifi_row);
    auto* networks = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
    add_wide(*wifi_card, *networks);

    auto* saved_card = section(page, "Conexiones guardadas");
    auto* saved = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
    add_wide(*saved_card, *saved);

    auto refresh = [&network, status_box, wifi_switch, networks, saved, parent]() {
        clear_box(*status_box);
        clear_box(*networks);
        clear_box(*saved);
        status_box->pack_start(
            *ui::label(network.networking_enabled() ? "Red activada" : "Red desactivada",
                       "settings-row-label"),
            Gtk::PACK_SHRINK);
        status_box->pack_start(
            *ui::label(network.wired_connected() ? "Ethernet conectado" : "Ethernet desconectado",
                       "settings-row-description"),
            Gtk::PACK_SHRINK);
        const auto info = network.ip_info();
        if (!info.address.empty()) {
            status_box->pack_start(
                *ui::label("Dirección IP: " + info.address, "settings-row-description"),
                Gtk::PACK_SHRINK);
        }
        if (!info.gateway.empty()) {
            status_box->pack_start(
                *ui::label("Puerta de enlace: " + info.gateway, "settings-row-description"),
                Gtk::PACK_SHRINK);
        }
        status_box->show_all();

        wifi_switch->set_active(network.wifi_enabled());
        wifi_switch->set_sensitive(network.wifi_device_present() &&
                                   network.wifi_hardware_enabled());

        if (!network.wifi_device_present()) {
            networks->pack_start(*note("No se detectó una interfaz Wi-Fi."), Gtk::PACK_SHRINK);
        }
        for (const auto& entry : network.networks()) {
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            std::string title = entry.ssid.empty() ? "(red oculta)" : entry.ssid;
            if (entry.active) {
                title += " · conectada";
            }
            row->pack_start(*ui::label(title, "settings-row-label"), Gtk::PACK_EXPAND_WIDGET);
            row->pack_start(*ui::label(entry.secured ? "Protegida" : "Abierta",
                                       "settings-row-description"),
                            Gtk::PACK_SHRINK);
            row->pack_start(*ui::label(std::to_string(entry.strength) + "%",
                                       "settings-row-description"),
                            Gtk::PACK_SHRINK);
            auto* action = Gtk::manage(ui::text_button(entry.active ? "Desconectar" : "Conectar",
                                                       "secondary-button"));
            const network::WifiNetwork selected = entry;
            action->signal_clicked().connect([&network, selected, parent]() {
                if (selected.active) {
                    network.disconnect_active(
                        [parent](bool ok, std::string message) {
                            if (!ok) {
                                ui::alert(parent, "Red", "No se pudo desconectar: " + message);
                            }
                        });
                    return;
                }
                std::string psk;
                if (selected.secured) {
                    Gtk::Dialog dialog("Conectar a " + selected.ssid, *parent, true);
                    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
                    dialog.add_button("Conectar", Gtk::RESPONSE_OK);
                    dialog.set_default_response(Gtk::RESPONSE_OK);
                    auto* entry_widget = Gtk::manage(new Gtk::Entry());
                    entry_widget->set_visibility(false);
                    entry_widget->set_placeholder_text("Contraseña");
                    entry_widget->set_margin_top(12);
                    entry_widget->set_margin_bottom(12);
                    entry_widget->set_margin_start(12);
                    entry_widget->set_margin_end(12);
                    dialog.get_content_area()->pack_start(*entry_widget, Gtk::PACK_SHRINK);
                    dialog.show_all();
                    if (dialog.run() != Gtk::RESPONSE_OK) {
                        return;
                    }
                    psk = entry_widget->get_text();
                }
                network.connect_to(
                    selected, psk,
                    [parent](bool ok, std::string message) {
                        if (!ok) {
                            ui::alert(parent, "Red", "No se pudo conectar: " + message);
                        }
                    });
            });
            row->pack_start(*action, Gtk::PACK_SHRINK);
            networks->pack_start(*row, Gtk::PACK_SHRINK);
        }
        if (network.networks().empty()) {
            networks->pack_start(*note("No hay redes disponibles; pulsa Escanear."),
                                 Gtk::PACK_SHRINK);
        }

        const auto connections = network.saved_connections();
        if (connections.empty()) {
            saved->pack_start(*note("No hay conexiones guardadas."), Gtk::PACK_SHRINK);
        }
        for (const auto& connection : connections) {
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            std::string title = connection.id.empty() ? connection.uuid : connection.id;
            if (connection.active) {
                title += " · activa";
            }
            row->pack_start(*ui::label(title, "settings-row-label"), Gtk::PACK_EXPAND_WIDGET);
            row->pack_start(*ui::label(connection.type, "settings-row-description"),
                            Gtk::PACK_SHRINK);
            auto* forget = Gtk::manage(ui::text_button("Olvidar", "secondary-button"));
            const std::string uuid = connection.uuid;
            forget->signal_clicked().connect([&network, uuid, parent]() {
                ui::confirm(parent, "Olvidar conexión",
                            "La conexión guardada se eliminará de NetworkManager.",
                            "Olvidar",
                            [&network, uuid, parent]() {
                                network.forget(
                                    uuid, [parent](bool ok, std::string message) {
                                        if (!ok) {
                                            ui::alert(parent, "Red",
                                                      "No se pudo olvidar la conexión: " + message);
                                        }
                                    });
                            },
                            "danger-button");
            });
            row->pack_start(*forget, Gtk::PACK_SHRINK);
            saved->pack_start(*row, Gtk::PACK_SHRINK);
        }
        networks->show_all();
        saved->show_all();
    };
    network.on_changed = refresh;
    wifi_switch->signal_state_set().connect(
        [&network](bool state) {
            network.set_wifi_enabled(state);
            return false;
        },
        false);
    scan->signal_clicked().connect([&network]() { network.request_scan(); });
    network.refresh();
    refresh();
    return {page, refresh};
}

Page build_bluetooth_page(Gtk::Window* parent, Settings& settings,
                          bluetooth::BluetoothService& bluetooth) {
    auto* page = make_page("Bluetooth", "Adaptadores y dispositivos gestionados por BlueZ.");
    (void)settings;
    if (!bluetooth.available()) {
        auto* card = section(page, "BlueZ");
        add_wide(*card, *note(bluetooth.last_error().empty()
                                  ? "El servicio BlueZ no está disponible."
                                  : bluetooth.last_error()));
        return {page, {}};
    }
    bluetooth.confirm_request = [parent](const std::string& device, const std::string& passkey) {
        return prompt_passkey(parent, device, passkey);
    };
    bluetooth.pin_request = [parent](const std::string& device) {
        return prompt_pin(parent, device);
    };

    auto* adapter_card = section(page, "Adaptador");
    auto* adapter_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    auto* power_switch = Gtk::manage(new Gtk::Switch());
    auto* discover_switch = Gtk::manage(new Gtk::Switch());
    adapter_row->pack_start(*ui::label("Bluetooth activado", "settings-row-label"),
                            Gtk::PACK_EXPAND_WIDGET);
    adapter_row->pack_start(*power_switch, Gtk::PACK_SHRINK);
    add_wide(*adapter_card, *adapter_row);
    auto* discover_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    discover_row->pack_start(*ui::label("Buscar dispositivos", "settings-row-label"),
                             Gtk::PACK_EXPAND_WIDGET);
    discover_row->pack_start(*discover_switch, Gtk::PACK_SHRINK);
    add_wide(*adapter_card, *discover_row);
    auto* devices_card = section(page, "Dispositivos");
    auto* devices = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 4));
    add_wide(*devices_card, *devices);
    auto* empty = ui::label("", "settings-row-description");
    add_wide(*devices_card, *empty);

    auto refresh = [&bluetooth, power_switch, discover_switch, devices, empty, parent]() {
        clear_box(*devices);
        power_switch->set_active(bluetooth.powered());
        discover_switch->set_active(bluetooth.discovering());
        discover_switch->set_sensitive(bluetooth.powered());
        empty->set_text(bluetooth.adapters().empty() ? "No se detectaron adaptadores Bluetooth."
                                                     : "");
        for (const auto& device : bluetooth.devices()) {
            auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
            std::string title = device.name.empty() ? device.address : device.name;
            if (device.connected) {
                title += " · conectado";
            } else if (device.paired) {
                title += " · emparejado";
            }
            row->pack_start(*ui::label(title, "settings-row-label"), Gtk::PACK_EXPAND_WIDGET);
            auto add_action = [row](const std::string& label,
                                    std::function<void(std::function<void(bool, std::string)>)>
                                        action) {
                auto* button = Gtk::manage(ui::text_button(label, "secondary-button"));
                button->signal_clicked().connect([button, action]() {
                    button->set_sensitive(false);
                    action([button](bool, std::string) { button->set_sensitive(true); });
                });
                row->pack_start(*button, Gtk::PACK_SHRINK);
            };
            if (!device.paired) {
                add_action("Emparejar", [&bluetooth, device, parent](auto done) {
                    bluetooth.pair(device, [parent, done](bool ok, std::string message) {
                        if (!ok) {
                            ui::alert(parent, "Bluetooth", "No se pudo emparejar: " + message);
                        }
                        done(ok, message);
                    });
                });
            }
            if (!device.connected) {
                add_action("Conectar", [&bluetooth, device, parent](auto done) {
                    bluetooth.connect_device(device, [parent, done](bool ok, std::string message) {
                        if (!ok) {
                            ui::alert(parent, "Bluetooth", "No se pudo conectar: " + message);
                        }
                        done(ok, message);
                    });
                });
            } else {
                add_action("Desconectar", [&bluetooth, device, parent](auto done) {
                    bluetooth.disconnect_device(
                        device, [parent, done](bool ok, std::string message) {
                            if (!ok) {
                                ui::alert(parent, "Bluetooth",
                                          "No se pudo desconectar: " + message);
                            }
                            done(ok, message);
                        });
                });
            }
            add_action("Eliminar", [&bluetooth, device, parent](auto done) {
                ui::confirm(parent, "Eliminar emparejamiento",
                            "El dispositivo " +
                                (device.name.empty() ? device.address : device.name) +
                                " se eliminará de BlueZ.",
                            "Eliminar",
                            [&bluetooth, device, parent, done]() {
                                bluetooth.remove(
                                    device, [parent, done](bool ok, std::string message) {
                                        if (!ok) {
                                            ui::alert(parent, "Bluetooth",
                                                      "No se pudo eliminar: " + message);
                                        }
                                        done(ok, message);
                                    });
                            },
                            "danger-button");
            });
            devices->pack_start(*row, Gtk::PACK_SHRINK);
        }
        devices->show_all();
    };
    bluetooth.on_changed = refresh;
    power_switch->signal_state_set().connect(
        [&bluetooth](bool state) {
            bluetooth.set_powered(state);
            return false;
        },
        false);
    discover_switch->signal_state_set().connect(
        [&bluetooth](bool state) {
            bluetooth.set_discovery(state);
            return false;
        },
        false);
    bluetooth.refresh();
    refresh();
    return {page, refresh};
}

Page build_power_page(Gtk::Window* parent, Settings& settings, power::PowerService& power) {
    auto* page = make_page("Energía", "Perfil energético, brillo y estado de la batería.");
    (void)settings;
    if (!power.profiles_available() && !power.brightness_available() &&
        !power.battery().present) {
        auto* card = section(page, "Servicios de energía");
        add_wide(*card, *note("UPower, power-profiles-daemon y el control de brillo no están "
                              "disponibles en esta sesión."));
        return {page, {}};
    }
    auto* profile_card = section(page, "Perfil energético");
    auto* profile_combo = Gtk::manage(new Gtk::ComboBoxText());
    auto* profile_detail = ui::label("", "settings-row-description");
    add_row(profile_card, "Perfil", "Perfil gestionado por power-profiles-daemon.",
            profile_combo);
    add_wide(*profile_card, *profile_detail);

    auto* brightness_card = section(page, "Brillo");
    auto* brightness_scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    add_row(brightness_card, "Brillo de pantalla",
            "Control de retroiluminación del dispositivo detectado.", brightness_scale);

    auto* battery_card = section(page, "Batería");
    auto* battery_label = ui::label("", "settings-row-label");
    auto* battery_detail = ui::label("", "settings-row-description");
    add_wide(*battery_card, *battery_label);
    add_wide(*battery_card, *battery_detail);

    auto syncing = std::make_shared<bool>(false);
    auto brightness_max = std::make_shared<int>(0);
    profile_combo->signal_changed().connect([&power, profile_combo, parent, syncing]() {
        if (*syncing) {
            return;
        }
        const std::string profile = profile_combo->get_active_id();
        if (profile.empty()) {
            return;
        }
        power.set_profile(profile, [parent](bool ok, std::string message) {
            if (!ok) {
                ui::alert(parent, "Energía", "No se pudo cambiar el perfil: " + message);
            }
        });
    });
    brightness_scale->signal_value_changed().connect(
        [&power, brightness_scale, parent, syncing]() {
            if (*syncing) {
                return;
            }
            power.set_brightness(static_cast<int>(brightness_scale->get_value()),
                                 [parent](bool ok, std::string message) {
                                     if (!ok) {
                                         ui::alert(parent, "Energía",
                                                   "No se pudo ajustar el brillo: " + message);
                                     }
                                 });
        });

    auto refresh = [&power, profile_combo, profile_detail, brightness_scale, brightness_card,
                    profile_card, battery_label, battery_detail, syncing, brightness_max]() {
        *syncing = true;
        profile_combo->remove_all();
        const auto profiles = power.profiles();
        for (const std::string& profile : profiles) {
            profile_combo->append(profile, profile);
        }
        const std::string active = power.active_profile();
        if (!active.empty()) {
            profile_combo->set_active_id(active);
        }
        profile_combo->set_sensitive(!profiles.empty());
        profile_combo->show_all();
        profile_detail->set_text(power.profiles_available()
                                     ? "Perfiles disponibles: " + std::to_string(profiles.size())
                                     : "power-profiles-daemon no está disponible.");

        if (power.brightness_available() && power.brightness_max() > 0) {
            *brightness_max = power.brightness_max();
            brightness_scale->set_range(0, *brightness_max);
            brightness_scale->set_value(power.brightness());
            brightness_scale->set_sensitive(true);
        } else {
            *brightness_max = 0;
            brightness_scale->set_sensitive(false);
            brightness_card->set_tooltip_text("No hay un dispositivo de brillo disponible.");
        }

        const auto& battery = power.battery();
        if (battery.present) {
            const char* state_text = "Desconocido";
            switch (battery.state) {
            case 1:
                state_text = "Cargando";
                break;
            case 2:
                state_text = "Descargando";
                break;
            case 3:
                state_text = "Vacía";
                break;
            case 4:
                state_text = "Carga completa";
                break;
            case 5:
                state_text = "Carga pendiente";
                break;
            case 6:
                state_text = "Descarga pendiente";
                break;
            default:
                break;
            }
            battery_label->set_text("Batería: " + std::to_string(battery.percentage) + "%");
            battery_detail->set_text(std::string("Estado: ") + state_text);
        } else {
            battery_label->set_text("Sin batería detectada");
            battery_detail->set_text("UPower no informa de una batería en este equipo.");
        }
        if (power.profiles_available()) {
            profile_card->show_all();
        }
        *syncing = false;
    };
    power.on_changed = refresh;
    power.refresh();
    refresh();
    return {page, refresh};
}

Page build_input_page(Gtk::Window* parent, Settings& settings) {
    auto* page = make_page("Teclado y ratón",
                           "Distribución XKB, repetición, puntero y tiempo de doble clic.");
    auto* keyboard = section(page, "Teclado");
    auto* layout = Gtk::manage(new Gtk::ComboBoxText());
    layout->append("", "Mantener la distribución actual");
    for (const auto& entry : input::keyboard_layouts()) {
        layout->append(entry.code, entry.description + " (" + entry.code + ")");
    }
    layout->set_active_id(settings.str("input-keyboard-layout"));
    detail::cap_combo_width(*layout, 24);
    auto* variant = Gtk::manage(new Gtk::Entry());
    variant->set_text(settings.str("input-keyboard-variant"));
    variant->set_width_chars(10);
    auto* apply_layout = Gtk::manage(ui::text_button("Aplicar distribución", "secondary-button"));
    auto* layout_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    layout_row->pack_start(*layout, Gtk::PACK_EXPAND_WIDGET);
    layout_row->pack_start(*variant, Gtk::PACK_SHRINK);
    layout_row->pack_start(*apply_layout, Gtk::PACK_SHRINK);
    detail::add_row(keyboard, "Distribución",
                    "Distribuciones anunciadas por las reglas XKB instaladas.", layout_row);
    apply_layout->signal_clicked().connect([parent, &settings, layout, variant]() {
        const std::string code = layout->get_active_id();
        const std::string value = variant->get_text();
        settings.set_str("input-keyboard-layout", code);
        settings.set_str("input-keyboard-variant", value);
        input::apply_keyboard_layout(
            code, value, [parent](bool ok, std::string message) {
                if (!ok) {
                    ui::alert(parent, "Teclado",
                              "No se pudo aplicar la distribución: " + message);
                }
            });
    });

    auto* repeat_delay = detail::bind_spin(keyboard, settings, "input-repeat-delay",
                                           "Retardo de repetición",
                                           "Milisegundos antes de repetir una tecla.", 100, 2000,
                                           50);
    auto* repeat_interval = detail::bind_spin(
        keyboard, settings, "input-repeat-interval", "Intervalo de repetición",
        "Milisegundos entre repeticiones.", 10, 200, 5);
    auto apply_repeat = [parent, &settings]() {
        std::string error;
        if (!input::apply_repeat(settings.integer("input-repeat-delay"),
                                 settings.integer("input-repeat-interval"), error)) {
            ui::alert(parent, "Teclado", "No se pudo aplicar la repetición: " + error);
        }
    };
    repeat_delay->signal_value_changed().connect(apply_repeat);
    repeat_interval->signal_value_changed().connect(apply_repeat);

    auto* pointer = section(page, "Ratón");
    auto* acceleration = detail::bind_scale(pointer, settings, "input-pointer-acceleration",
                                            "Aceleración del puntero",
                                            "Multiplicador aplicado por el servidor X11.",
                                            -1.0, 1.0, 0.05);
    acceleration->signal_value_changed().connect([parent, &settings, acceleration]() {
        std::string error;
        if (!input::apply_pointer_acceleration(acceleration->get_value(), error)) {
            ui::alert(parent, "Ratón", "No se pudo aplicar la aceleración: " + error);
        }
        settings.set_double("input-pointer-acceleration", acceleration->get_value());
    });
    auto* double_click = detail::bind_spin(pointer, settings, "input-double-click-time",
                                           "Tiempo de doble clic",
                                           "Tiempo máximo en milisegundos.", 100, 2000, 50);
    double_click->signal_value_changed().connect([&settings, double_click]() {
        input::apply_double_click_time(double_click->get_value_as_int());
        settings.set_int("input-double-click-time", double_click->get_value_as_int());
    });
    return {page, {}};
}

Page build_applications_page(Gtk::Window* parent, Settings& settings) {
    auto* page = make_page("Aplicaciones predeterminadas",
                           "Asociaciones MIME y aplicaciones preferidas del sistema.");
    (void)settings;
    const auto defaults = applications::defaults();
    if (defaults.empty()) {
        auto* card = section(page, "Asociaciones");
        add_wide(*card, *note("No se encontraron asociaciones MIME registradas en el sistema."));
        return {page, {}};
    }
    auto* card = section(page, "Asociaciones MIME");
    for (const auto& entry : defaults) {
        const auto handlers = applications::handlers_for(entry.mime);
        auto* combo = Gtk::manage(new Gtk::ComboBoxText());
        combo->append("", "Sin asociación");
        for (const auto& handler : handlers) {
            const std::string label = handler.application_name.empty()
                                          ? handler.desktop_id
                                          : handler.application_name;
            combo->append(handler.desktop_id, label);
        }
        combo->set_active_id(entry.desktop_id);
        detail::cap_combo_width(*combo, 24);
        const std::string mime = entry.mime;
        combo->signal_changed().connect([parent, combo, mime]() {
            const std::string id = combo->get_active_id();
            if (id.empty()) {
                return;
            }
            if (!applications::set_default_for_mime(mime, id)) {
                ui::alert(parent, "Aplicaciones predeterminadas",
                          "No se pudo registrar la asociación para " + mime + ".");
            }
        });
        add_row(card, entry.label.empty() ? entry.mime : entry.label,
                entry.mime + (entry.application_name.empty()
                                  ? ""
                                  : " · Actual: " + entry.application_name),
                combo);
    }
    return {page, {}};
}

Page build_workspaces_page(Gtk::Window* parent, Settings& settings) {
    auto* page = make_page("Escritorios virtuales",
                           "Número, nombres y cambio de escritorio mediante EWMH y libwnck.");
    auto backend = wm::create_backend(active_wm_id(settings));
    if (!backend->running()) {
        auto* card = section(page, "Escritorios virtuales");
        add_wide(*card, *note("El gestor de ventanas no está activo en este momento; los "
                              "escritorios virtuales solo pueden modificarse en una sesión "
                              "gestionada."));
        return {page, {}};
    }
    auto* card = section(page, "Configuración");
    auto* count = Gtk::manage(new Gtk::SpinButton(1.0, 0));
    count->set_range(1, 16);
    count->set_increments(1, 2);
    count->set_value(std::max(1, backend->workspace_count()));
    auto* apply_count = Gtk::manage(ui::text_button("Aplicar", "secondary-button"));
    auto* count_row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
    count_row->pack_start(*count, Gtk::PACK_EXPAND_WIDGET);
    count_row->pack_start(*apply_count, Gtk::PACK_SHRINK);
    add_row(card, "Número de escritorios", "Cambia el número de espacios de trabajo.", count_row);
    apply_count->signal_clicked().connect([parent, backend, count]() {
        if (!backend->set_workspace_count(count->get_value_as_int())) {
            ui::alert(parent, "Escritorios virtuales",
                      "El gestor de ventanas rechazó el número de escritorios solicitado.");
        }
    });

    auto* current = Gtk::manage(new Gtk::ComboBoxText());
    const std::vector<std::string> names = backend->workspace_names();
    const int workspace_count = std::max(1, backend->workspace_count());
    for (int index = 0; index < workspace_count; ++index) {
        std::string label = "Escritorio " + std::to_string(index + 1);
        if (index < static_cast<int>(names.size()) && !names[index].empty()) {
            label += " — " + names[index];
        }
        current->append(std::to_string(index), label);
    }
    current->set_active_id(std::to_string(std::max(0, backend->current_workspace())));
    detail::cap_combo_width(*current, 28);
    add_row(card, "Escritorio actual", "Cambiar el escritorio activo.", current);
    current->signal_changed().connect([backend, current]() {
        const std::string id = current->get_active_id();
        if (!id.empty()) {
            backend->set_current_workspace(std::stoi(id));
        }
    });

    auto* names_box = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6));
    std::vector<Gtk::Entry*> entries;
    for (int index = 0; index < workspace_count; ++index) {
        auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        row->pack_start(*ui::label("Escritorio " + std::to_string(index + 1),
                                   "settings-row-description"),
                        Gtk::PACK_SHRINK);
        auto* entry = Gtk::manage(new Gtk::Entry());
        entry->set_text(index < static_cast<int>(names.size()) ? names[index] : "");
        entry->set_hexpand(true);
        entries.push_back(entry);
        row->pack_start(*entry, Gtk::PACK_EXPAND_WIDGET);
        names_box->pack_start(*row, Gtk::PACK_SHRINK);
    }
    add_wide(*card, *names_box);
    auto* apply_names = Gtk::manage(ui::text_button("Guardar nombres", "secondary-button"));
    add_wide(*card, *apply_names);
    apply_names->signal_clicked().connect([parent, backend, entries]() {
        std::vector<std::string> values;
        for (Gtk::Entry* entry : entries) {
            values.push_back(entry->get_text());
        }
        if (!backend->set_workspace_names(values)) {
            ui::alert(parent, "Escritorios virtuales",
                      "El gestor de ventanas no pudo guardar los nombres.");
        }
    });
    return {page, {}};
}

} // namespace desktop::settings
