#pragma once

#include "desktop/common/settings.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"

#include <gdk/gdk.h>
#include <gtk/gtk.h>
#include <gtkmm/box.h>
#include <gtkmm/cellrenderertext.h>
#include <gtkmm/colorbutton.h>
#include <gtkmm/comboboxtext.h>
#include <gtkmm/filechooser.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/fontbutton.h>
#include <gtkmm/label.h>
#include <gtkmm/scale.h>
#include <gtkmm/spinbutton.h>
#include <gtkmm/switch.h>
#include <gtkmm/window.h>

#include <functional>
#include <map>
#include <sstream>
#include <string>
#include <utility>
#include <vector>

namespace desktop::audio {
class AudioService;
}
namespace desktop::network {
class NetworkService;
}
namespace desktop::bluetooth {
class BluetoothService;
}
namespace desktop::power {
class PowerService;
}
namespace desktop::display {
class DisplayService;
}

namespace desktop::settings {

struct Page {
    Gtk::Widget* widget{nullptr};
    std::function<void()> refresh;
};

namespace detail {

inline Gtk::Box* make_page(const std::string& title, const std::string& subtitle) {
    auto* page = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12);
    page->set_margin_top(20);
    page->set_margin_bottom(20);
    page->set_margin_start(24);
    page->set_margin_end(24);
    page->pack_start(*ui::label(title, "settings-title"), Gtk::PACK_SHRINK);
    if (!subtitle.empty()) {
        auto* label = ui::label(subtitle, "settings-subtitle");
        label->set_line_wrap(true);
        page->pack_start(*label, Gtk::PACK_SHRINK);
    }
    page->pack_start(*Gtk::manage(ui::separator(Gtk::ORIENTATION_HORIZONTAL, "section-separator")),
                     Gtk::PACK_SHRINK);
    return page;
}

inline Gtk::Box* section(Gtk::Box* page, const std::string& title) {
    auto* card = Gtk::manage(ui::card());
    card->set_spacing(8);
    card->pack_start(*ui::label(title, "settings-section-title"), Gtk::PACK_SHRINK);
    page->pack_start(*card, Gtk::PACK_SHRINK);
    return card;
}

inline void add_row(Gtk::Box* card, const std::string& label, const std::string& description,
                    Gtk::Widget* control) {
    auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
    auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
    text->set_hexpand(true);
    text->pack_start(*ui::label(label, "settings-row-label"), Gtk::PACK_SHRINK);
    if (!description.empty()) {
        auto* note = ui::label(description, "settings-row-description");
        note->set_line_wrap(true);
        note->set_max_width_chars(46);
        text->pack_start(*note, Gtk::PACK_SHRINK);
    }
    row->pack_start(*text, Gtk::PACK_EXPAND_WIDGET);
    if (control != nullptr) {
        control->set_valign(Gtk::ALIGN_CENTER);
        row->pack_end(*control, Gtk::PACK_SHRINK);
    }
    card->pack_start(*row, Gtk::PACK_SHRINK);
}

inline void add_wide(Gtk::Box& card, Gtk::Widget& widget) {
    card.pack_start(widget, Gtk::PACK_SHRINK);
}

inline void clear_box(Gtk::Box& box) {
    for (Gtk::Widget* child : box.get_children()) {
        box.remove(*child);
    }
}

inline Gtk::Widget* note(const std::string& text) {
    auto* label = ui::label(text, "settings-row-description");
    label->set_line_wrap(true);
    label->set_max_width_chars(60);
    return label;
}

inline Gtk::Switch* bind_bool(Gtk::Box* card, Settings& settings, const char* key,
                              const std::string& label, const std::string& description) {
    auto* toggle = Gtk::manage(new Gtk::Switch());
    toggle->set_active(settings.boolean(key));
    toggle->signal_state_set().connect(
        [&settings, key](bool state) {
            settings.set_bool(key, state);
            return false;
        },
        false);
    add_row(card, label, description, toggle);
    return toggle;
}

inline void cap_combo_width(Gtk::ComboBoxText& combo, int characters) {
    for (Gtk::CellRenderer* cell : combo.get_cells()) {
        if (auto* text = dynamic_cast<Gtk::CellRendererText*>(cell)) {
            text->property_width_chars() = characters;
            text->property_ellipsize() = Pango::ELLIPSIZE_END;
        }
    }
}

inline Gtk::ComboBoxText* bind_combo(Gtk::Box* card, Settings& settings, const char* key,
                                     const std::string& label, const std::string& description,
                                     const std::vector<std::pair<std::string, std::string>>& options) {
    auto* combo = Gtk::manage(new Gtk::ComboBoxText());
    for (const auto& [id, text] : options) {
        combo->append(id, text);
    }
    const std::string current = settings.str(key);
    if (combo->set_active_id(current) == false && !current.empty()) {
        combo->append(current, current);
        combo->set_active_id(current);
    }
    add_row(card, label, description, combo);
    combo->signal_changed().connect([&settings, key, combo]() {
        const std::string id = combo->get_active_id();
        if (combo->get_active_row_number() >= 0) {
            settings.set_str(key, id);
        }
    });
    return combo;
}

inline Gtk::ComboBoxText* bind_int_combo(
    Gtk::Box* card, Settings& settings, const char* key, const std::string& label,
    const std::string& description,
    const std::vector<std::pair<std::string, std::string>>& options) {
    auto* combo = Gtk::manage(new Gtk::ComboBoxText());
    for (const auto& [id, text] : options) {
        combo->append(id, text);
    }
    const int current = settings.integer(key);
    if (!combo->set_active_id(std::to_string(current)) && !options.empty()) {
        combo->set_active_id(options.front().first);
    }
    add_row(card, label, description, combo);
    combo->signal_changed().connect([&settings, key, combo]() {
        const std::string id = combo->get_active_id();
        if (!id.empty()) {
            settings.set_int(key, std::stoi(id));
        }
    });
    return combo;
}

inline Gtk::SpinButton* bind_spin(Gtk::Box* card, Settings& settings, const char* key,
                                  const std::string& label, const std::string& description,
                                  double minimum, double maximum, double step) {
    auto* spin = Gtk::manage(new Gtk::SpinButton(1.0, 0));
    spin->set_range(minimum, maximum);
    spin->set_increments(step, step * 10.0);
    spin->set_value(settings.integer(key));
    add_row(card, label, description, spin);
    spin->signal_value_changed().connect([&settings, key, spin]() {
        settings.set_int(key, spin->get_value_as_int());
    });
    return spin;
}

inline Gtk::Scale* bind_scale(Gtk::Box* card, Settings& settings, const char* key,
                              const std::string& label, const std::string& description,
                              double minimum, double maximum, double step) {
    auto* scale = Gtk::manage(new Gtk::Scale(Gtk::ORIENTATION_HORIZONTAL));
    scale->set_range(minimum, maximum);
    scale->set_increments(step, step * 10.0);
    scale->set_value(settings.number(key));
    scale->set_size_request(180, -1);
    scale->set_draw_value(true);
    add_row(card, label, description, scale);
    scale->signal_value_changed().connect([&settings, key, scale]() {
        settings.set_double(key, scale->get_value());
    });
    return scale;
}

inline std::string rgba_to_hex(const GdkRGBA& color) {
    char buffer[8];
    const int red = static_cast<int>(color.red * 255.0 + 0.5);
    const int green = static_cast<int>(color.green * 255.0 + 0.5);
    const int blue = static_cast<int>(color.blue * 255.0 + 0.5);
    g_snprintf(buffer, sizeof(buffer), "#%02X%02X%02X", red, green, blue);
    return buffer;
}

inline Gtk::ColorButton* bind_color(Gtk::Box* card, Settings& settings, const char* key,
                                    const std::string& label, const std::string& description) {
    auto* button = Gtk::manage(new Gtk::ColorButton());
    GdkRGBA color{0.75, 0.77, 0.90, 1.0};
    gdk_rgba_parse(&color, settings.str(key).c_str());
    gtk_color_chooser_set_rgba(GTK_COLOR_CHOOSER(button->gobj()), &color);
    button->set_title(label);
    add_row(card, label, description, button);
    button->signal_color_set().connect([&settings, key, button]() {
        GdkRGBA selected{0.0, 0.0, 0.0, 1.0};
        gtk_color_chooser_get_rgba(GTK_COLOR_CHOOSER(button->gobj()), &selected);
        settings.set_str(key, rgba_to_hex(selected));
    });
    return button;
}

inline Gtk::FontButton* bind_font(Gtk::Box* card, Settings& settings,
                                  const std::string& label, const std::string& description) {
    const std::string initial =
        settings.str("font-family") + " " + std::to_string(settings.integer("font-size"));
    auto* button = Gtk::manage(new Gtk::FontButton(initial));
    button->set_use_font(true);
    button->set_use_size(true);
    add_row(card, label, description, button);
    button->signal_font_set().connect([&settings, button]() {
        const Glib::ustring name = button->get_font_name();
        const std::string text = name;
        const std::size_t space = text.find_last_of(' ');
        if (space != std::string::npos) {
            try {
                const int size = std::stoi(text.substr(space + 1));
                if (size > 0) {
                    settings.set_int("font-size", size);
                    settings.set_str("font-family", text.substr(0, space));
                    return;
                }
            } catch (const std::exception&) {
            }
        }
        if (!text.empty()) {
            settings.set_str("font-family", text);
        }
    });
    return button;
}

inline void choose_image(Gtk::Window* parent, const std::string& title,
                         std::function<void(const std::string&)> on_selected) {
    auto* dialog =
        new Gtk::FileChooserDialog(*parent, title, Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog->add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog->add_button("Seleccionar", Gtk::RESPONSE_ACCEPT);
    dialog->set_default_response(Gtk::RESPONSE_ACCEPT);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("Imágenes");
    filter->add_pixbuf_formats();
    dialog->add_filter(filter);
    dialog->set_modal(true);
    dialog->signal_response().connect([dialog, on_selected](int response) {
        if (response == Gtk::RESPONSE_ACCEPT) {
            const std::string path = dialog->get_filename();
            if (!path.empty() && on_selected) {
                on_selected(path);
            }
        }
        dialog->hide();
        delete dialog;
    });
    dialog->show();
}

inline std::map<std::string, std::string> settings_dict(const Settings& settings,
                                                        const char* key) {
    std::map<std::string, std::string> result;
    Glib::VariantBase value;
    settings.gio()->get_value(key, value);
    if (!value) {
        return result;
    }
    GVariantIter* iterator = g_variant_iter_new(value.gobj());
    const char* name = nullptr;
    const char* entry = nullptr;
    while (g_variant_iter_next(iterator, "{&s&s}", &name, &entry)) {
        if (name != nullptr && entry != nullptr) {
            result[name] = entry;
        }
    }
    g_variant_iter_free(iterator);
    return result;
}

inline void set_settings_dict(Settings& settings, const char* key,
                              const std::map<std::string, std::string>& values) {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{ss}"));
    for (const auto& [name, value] : values) {
        g_variant_builder_add(&builder, "{ss}", name.c_str(), value.c_str());
    }
    GVariant* variant = g_variant_ref_sink(g_variant_builder_end(&builder));
    settings.gio()->set_value(key, Glib::VariantBase(variant, false));
}

inline std::vector<std::string> command_lines(const std::vector<std::string>& arguments) {
    std::vector<char*> argv;
    argv.reserve(arguments.size() + 1);
    for (const std::string& argument : arguments) {
        argv.push_back(const_cast<char*>(argument.c_str()));
    }
    argv.push_back(nullptr);
    gchar* standard_output = nullptr;
    gchar* standard_error = nullptr;
    gint status = 0;
    GError* error = nullptr;
    std::vector<std::string> lines;
    const bool ok = g_spawn_sync(nullptr, argv.data(), nullptr, G_SPAWN_SEARCH_PATH, nullptr,
                                 nullptr, &standard_output, &standard_error, &status, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    if (ok && g_spawn_check_wait_status(status, nullptr) && standard_output != nullptr) {
        std::istringstream stream(standard_output);
        std::string line;
        while (std::getline(stream, line)) {
            while (!line.empty() && (line.back() == '\r' || line.back() == ' ')) {
                line.pop_back();
            }
            if (!line.empty() && line.front() != '#') {
                lines.push_back(line);
            }
        }
    }
    g_free(standard_output);
    g_free(standard_error);
    return lines;
}

} // namespace detail

// Page builders implemented across settings.cpp and settings_system.cpp.
Page build_general_page(Gtk::Window* parent, Settings& settings);
Page build_appearance_page(Gtk::Window* parent, Settings& settings);
Page build_wallpaper_page(Gtk::Window* parent, Settings& settings);
Page build_desktop_page(Gtk::Window* parent, Settings& settings);
Page build_panel_page(Gtk::Window* parent, Settings& settings);
Page build_dock_page(Gtk::Window* parent, Settings& settings);
Page build_wm_page(Gtk::Window* parent, Settings& settings);
Page build_display_page(Gtk::Window* parent, Settings& settings, display::DisplayService& display);
Page build_sound_page(Gtk::Window* parent, Settings& settings, audio::AudioService& audio);
Page build_network_page(Gtk::Window* parent, Settings& settings, network::NetworkService& network);
Page build_bluetooth_page(Gtk::Window* parent, Settings& settings, bluetooth::BluetoothService& bluetooth);
Page build_power_page(Gtk::Window* parent, Settings& settings, power::PowerService& power);
Page build_input_page(Gtk::Window* parent, Settings& settings);
Page build_applications_page(Gtk::Window* parent, Settings& settings);
Page build_workspaces_page(Gtk::Window* parent, Settings& settings);
Page build_notifications_page(Gtk::Window* parent, Settings& settings);
Page build_datetime_page(Gtk::Window* parent, Settings& settings);
Page build_about_page(Gtk::Window* parent, Settings& settings);

} // namespace desktop::settings
