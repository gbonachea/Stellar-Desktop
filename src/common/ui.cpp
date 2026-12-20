#include "desktop/common/ui.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/theme.hpp"

#include <gdkmm/display.h>
#include <gdkmm/monitor.h>
#include <gdkmm/seat.h>
#include <gdkmm/device.h>
#include <gtkmm/dialog.h>
#include <gtkmm/label.h>
#include <gtkmm/messagedialog.h>
#include <gtkmm/stylecontext.h>

#include <glib.h>
#include <glibmm/main.h>

#include <algorithm>
#include <cmath>
#include <functional>
#include <memory>

namespace desktop::ui {

Gtk::Image* symbolic(const std::string& name, int size, const std::string& color,
                     const std::string& css_class) {
    auto* image = new Gtk::Image();
    const auto themed = Icons::themed_name(name);
    if (!themed.empty()) {
        image->set_from_icon_name(themed, Gtk::ICON_SIZE_MENU);
    } else {
        image->set(Icons::symbolic(name, size, color));
    }
    image->set_pixel_size(size);
    if (!css_class.empty()) {
        add_class(*image, css_class);
    }
    return image;
}

Gtk::Image* pixbuf_image(const Glib::RefPtr<Gdk::Pixbuf>& pixbuf) {
    auto* image = new Gtk::Image();
    if (pixbuf) {
        image->set(pixbuf);
    }
    return image;
}

Gtk::Button* icon_button(const std::string& name, int size, const std::string& color,
                         const std::string& tooltip) {
    auto* button = new Gtk::Button();
    button->set_relief(Gtk::RELIEF_NONE);
    button->set_focus_on_click(false);
    button->add(*symbolic(name, size, color));
    if (!tooltip.empty()) {
        button->set_tooltip_text(tooltip);
    }
    add_class(*button, "flat-button");
    return button;
}

Gtk::Button* text_button(const std::string& text, const std::string& css_class) {
    auto* button = new Gtk::Button(text);
    button->set_relief(Gtk::RELIEF_NONE);
    add_class(*button, css_class.empty() ? "secondary-button" : css_class);
    return button;
}

Gtk::Label* label(const std::string& text, const std::string& css_class, Gtk::Align align) {
    auto* widget = new Gtk::Label(text);
    widget->set_halign(align);
    widget->set_xalign(align == Gtk::ALIGN_START ? 0.0 : (align == Gtk::ALIGN_END ? 1.0 : 0.5));
    widget->set_ellipsize(Pango::ELLIPSIZE_END);
    if (!css_class.empty()) {
        add_class(*widget, css_class);
    }
    return widget;
}

Gtk::Separator* separator(Gtk::Orientation orientation, const std::string& css_class) {
    auto* widget = new Gtk::Separator(orientation);
    if (!css_class.empty()) {
        add_class(*widget, css_class);
    }
    return widget;
}

Gtk::MenuItem* menu_item(const std::string& text, bool enabled) {
    auto* item = new Gtk::MenuItem(text);
    item->set_sensitive(enabled);
    return item;
}

Gtk::MenuItem* menu_icon_item(const std::string& icon, const std::string& text,
                              const std::string& color, bool enabled) {
    auto* item = new Gtk::MenuItem();
    auto* box = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10);
    box->pack_start(*symbolic(icon, 16, color), Gtk::PACK_SHRINK);
    box->pack_start(*label(text, "settings-row-label"), Gtk::PACK_SHRINK);
    item->add(*box);
    item->set_sensitive(enabled);
    item->show_all();
    return item;
}

void round_popup_window(Gtk::Widget& widget, int radius) {
    if (auto screen = widget.get_screen()) {
        if (auto visual = screen->get_rgba_visual()) {
            gtk_widget_set_visual(GTK_WIDGET(widget.gobj()), visual->gobj());
        }
    }
    const auto apply = [&widget, radius]() {
        GtkWidget* toplevel = gtk_widget_get_toplevel(GTK_WIDGET(widget.gobj()));
        if (GTK_IS_MENU(widget.gobj()) && GTK_IS_WINDOW(toplevel)) {
            gtk_style_context_add_class(gtk_widget_get_style_context(toplevel),
                                        "stellar-menu-window");
        }
        GdkWindow* window = gtk_widget_get_window(GTK_WIDGET(widget.gobj()));
        if (!window) return;
        GdkWindow* top = GTK_IS_WINDOW(toplevel) ? gtk_widget_get_window(toplevel) : nullptr;
        if (!top) top = gdk_window_get_effective_toplevel(window);
        if (!top) return;
        const int width = gdk_window_get_width(top);
        const int height = gdk_window_get_height(top);
        const int r = std::min({radius, width / 2, height / 2});
        cairo_region_t* region = cairo_region_create();
        for (int y = 0; y < height; ++y) {
            const int edge = std::min(y, height - 1 - y);
            int inset = 0;
            if (edge < r) {
                while (inset < r && (r - inset) * (r - inset) +
                       (r - edge) * (r - edge) > r * r) ++inset;
            }
            cairo_rectangle_int_t row{inset, y, width - inset * 2, 1};
            cairo_region_union_rectangle(region, &row);
        }
        gdk_window_shape_combine_region(top, region, 0, 0);
        cairo_region_destroy(region);
    };
    widget.signal_map_event().connect([apply](GdkEventAny*) {
        apply();
        return false;
    }, true);
    widget.signal_size_allocate().connect([apply](Gtk::Allocation&) { apply(); }, true);
}

Gtk::Menu* menu() {
    auto* result = new Gtk::Menu();
    round_popup_window(*result, 10);
    return result;
}

void clear_menu(Gtk::Menu& menu) {
    for (Gtk::Widget* child : menu.get_children()) {
        menu.remove(*child);
    }
}

geom::Rect monitor_rect(int index) {
    auto display = Gdk::Display::get_default();
    if (!display) {
        return {};
    }
    const int count = display->get_n_monitors();
    if (count <= 0) {
        return {};
    }
    if (index < 0 || index >= count) {
        auto primary = display->get_primary_monitor();
        index = 0;
        if (primary) {
            for (int i = 0; i < count; ++i) {
                if (display->get_monitor(i) == primary) {
                    index = i;
                    break;
                }
            }
        }
    }
    auto monitor = display->get_monitor(index);
    if (!monitor) {
        return {};
    }
    Gdk::Rectangle geometry;
    monitor->get_geometry(geometry);
    return geom::from_gdk(geometry);
}

geom::Rect monitor_workarea_rect(int index) {
    auto display = Gdk::Display::get_default();
    if (!display) {
        return {};
    }
    const int count = display->get_n_monitors();
    if (count <= 0) {
        return {};
    }
    if (index < 0 || index >= count) {
        auto primary = display->get_primary_monitor();
        index = 0;
        if (primary) {
            for (int i = 0; i < count; ++i) {
                if (display->get_monitor(i) == primary) {
                    index = i;
                    break;
                }
            }
        }
    }
    auto monitor = display->get_monitor(index);
    if (!monitor) {
        return {};
    }
    Gdk::Rectangle area;
    monitor->get_workarea(area);
    return geom::from_gdk(area);
}

int monitor_at(int x, int y) {
    auto display = Gdk::Display::get_default();
    if (!display) {
        return 0;
    }
    const int count = display->get_n_monitors();
    for (int i = 0; i < count; ++i) {
        auto monitor = display->get_monitor(i);
        Gdk::Rectangle geometry;
        monitor->get_geometry(geometry);
        if (x >= geometry.get_x() && y >= geometry.get_y() &&
            x < geometry.get_x() + geometry.get_width() &&
            y < geometry.get_y() + geometry.get_height()) {
            return i;
        }
    }
    auto primary = display->get_primary_monitor();
    if (primary) {
        for (int i = 0; i < count; ++i) {
            if (display->get_monitor(i) == primary) {
                return i;
            }
        }
    }
    return 0;
}

void configure_popup(Gtk::Window& window, int width, int height) {
    window.set_decorated(false);
    window.set_resizable(false);
    window.set_skip_taskbar_hint(true);
    window.set_skip_pager_hint(true);
    window.set_keep_above(true);
    window.set_type_hint(Gdk::WINDOW_TYPE_HINT_POPUP_MENU);
    window.set_default_size(width, height);
    window.set_size_request(width, height);
    add_class(window, "popup-window");
}

void position_above_dock(Gtk::Window& window, int width, int height, int dock_height) {
    int pointer_x = 0;
    int pointer_y = 0;
    int monitor = 0;
    if (auto display = Gdk::Display::get_default()) {
        auto seat = display->get_default_seat();
        if (seat) {
            auto pointer = seat->get_pointer();
            if (pointer) {
                pointer->get_position(pointer_x, pointer_y);
                monitor = monitor_at(pointer_x, pointer_y);
            }
        }
    }
    const geom::Rect area = monitor_workarea_rect(monitor);
    const int x = area.x + (area.width - width) / 2;
    const int y = area.y + area.height - dock_height - 12 - height;
    window.move(std::max(area.x, x), std::max(area.y, y));
}

void position_below_anchor(Gtk::Window& window, Gtk::Widget& anchor, int width, int height) {
    int origin_x = 0;
    int origin_y = 0;
    auto anchor_window = anchor.get_window();
    if (anchor_window) {
        anchor_window->get_origin(origin_x, origin_y);
    }
    const auto allocation = anchor.get_allocation();
    int x = origin_x;
    int monitor = monitor_at(origin_x, origin_y);
    const geom::Rect area = monitor_workarea_rect(monitor);
    x = std::clamp(x, area.x + 6, area.x + area.width - width - 6);
    const int y = origin_y + allocation.get_height() + 4;
    window.move(x, std::min(y, area.y + area.height - height - 6));
}

void position_centered(Gtk::Window& window, int width, int height) {
    int monitor = 0;
    if (auto display = Gdk::Display::get_default()) {
        if (auto seat = display->get_default_seat()) {
            if (auto pointer = seat->get_pointer()) {
                int x = 0;
                int y = 0;
                pointer->get_position(x, y);
                monitor = monitor_at(x, y);
            }
        }
    }
    const geom::Rect area = monitor_workarea_rect(monitor);
    window.move(area.x + (area.width - width) / 2, area.y + (area.height - height) / 2);
}

void add_class(Gtk::Widget& widget, const std::string& css_class) {
    widget.get_style_context()->add_class(css_class);
}

void remove_class(Gtk::Widget& widget, const std::string& css_class) {
    widget.get_style_context()->remove_class(css_class);
}

Gtk::Box* card(const std::string& orientation, int spacing) {
    auto* box = new Gtk::Box(orientation == "horizontal" ? Gtk::ORIENTATION_HORIZONTAL
                                                        : Gtk::ORIENTATION_VERTICAL,
                             spacing);
    box->set_margin_top(4);
    box->set_margin_bottom(4);
    add_class(*box, "settings-card");
    return box;
}

namespace {

struct SpawnContext {
    GSubprocess* process{nullptr};
    std::function<void(bool, std::string)> done;
};

void spawn_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<SpawnContext> context(static_cast<SpawnContext*>(data));
    GError* error = nullptr;
    gchar* standard_output = nullptr;
    gchar* standard_error = nullptr;
    const gboolean communicated = g_subprocess_communicate_utf8_finish(
        G_SUBPROCESS(source), result, &standard_output, &standard_error, &error);
    std::string output;
    if (standard_output != nullptr) {
        output += standard_output;
        g_free(standard_output);
    }
    if (standard_error != nullptr) {
        if (!output.empty()) {
            output += "\n";
        }
        output += standard_error;
        g_free(standard_error);
    }
    bool ok = communicated != FALSE;
    if (error != nullptr) {
        ok = false;
        output = error->message;
        g_error_free(error);
    }
    if (context->done) {
        context->done(ok, output);
    }
    g_object_unref(context->process);
}

} // namespace

void spawn(const std::vector<std::string>& argv, std::function<void(bool, std::string)> done) {
    if (argv.empty()) {
        if (done) {
            done(false, "Orden vacía");
        }
        return;
    }
    std::vector<std::string> owned = argv;
    std::vector<char*> raw;
    raw.reserve(owned.size() + 1);
    for (std::string& argument : owned) {
        raw.push_back(argument.data());
    }
    raw.push_back(nullptr);
    GError* error = nullptr;
    GSubprocess* process = g_subprocess_newv(
        raw.data(),
        static_cast<GSubprocessFlags>(G_SUBPROCESS_FLAGS_STDOUT_PIPE | G_SUBPROCESS_FLAGS_STDERR_PIPE),
        &error);
    if (process == nullptr) {
        if (done) {
            done(false, error != nullptr ? error->message : "No se pudo ejecutar la orden");
        }
        if (error != nullptr) {
            g_error_free(error);
        }
        return;
    }
    auto* context = new SpawnContext{process, std::move(done)};
    g_subprocess_communicate_utf8_async(process, nullptr, nullptr, spawn_finished, context);
}

std::string human_bytes(double bytes) {
    const char* units[] = {"B", "KiB", "MiB", "GiB", "TiB"};
    int unit = 0;
    while (std::abs(bytes) >= 1024.0 && unit < 4) {
        bytes /= 1024.0;
        ++unit;
    }
    char buffer[64];
    g_snprintf(buffer, sizeof(buffer), unit == 0 ? "%.0f %s" : "%.1f %s", bytes, units[unit]);
    return buffer;
}

void confirm(Gtk::Window* parent, const std::string& title, const std::string& message,
             const std::string& accept, std::function<void()> on_accept,
             const std::string& css_accept) {
    Gtk::MessageDialog* dialog = nullptr;
    if (parent != nullptr) {
        dialog = new Gtk::MessageDialog(*parent, message, false, Gtk::MESSAGE_QUESTION,
                                        Gtk::BUTTONS_NONE, true);
    } else {
        dialog = new Gtk::MessageDialog(message, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE,
                                        true);
    }
    dialog->set_title(title);
    dialog->add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    Gtk::Button* accept_button = dialog->add_button(accept, Gtk::RESPONSE_OK);
    add_class(*accept_button, css_accept);
    dialog->set_default_response(Gtk::RESPONSE_CANCEL);
    dialog->signal_response().connect([dialog, on_accept](int response) {
        dialog->hide();
        if (response == Gtk::RESPONSE_OK && on_accept) {
            on_accept();
        }
        delete dialog;
    });
    dialog->show();
}

void countdown(Gtk::Window* parent, const std::string& title, const std::string& message,
               int seconds, const std::string& accept, std::function<void()> on_finish) {
    struct State {
        Gtk::MessageDialog* dialog{nullptr};
        Gtk::Label* countdown_label{nullptr};
        sigc::connection timer;
        std::function<void()> on_finish;
        int remaining{0};
        bool finished{false};

        void finish(bool run) {
            if (finished) {
                return;
            }
            finished = true;
            if (timer.connected()) {
                timer.disconnect();
            }
            dialog->hide();
            if (run && on_finish) {
                on_finish();
            }
            delete dialog;
        }
    };

    Gtk::MessageDialog* dialog = nullptr;
    if (parent != nullptr) {
        dialog = new Gtk::MessageDialog(*parent, message, false, Gtk::MESSAGE_WARNING,
                                        Gtk::BUTTONS_NONE, true);
    } else {
        dialog = new Gtk::MessageDialog(message, false, Gtk::MESSAGE_WARNING, Gtk::BUTTONS_NONE,
                                        true);
    }
    dialog->set_title(title);
    dialog->add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    Gtk::Button* accept_button = dialog->add_button(accept, Gtk::RESPONSE_OK);
    add_class(*accept_button, "danger-button");
    dialog->set_default_response(Gtk::RESPONSE_CANCEL);

    auto* label = new Gtk::Label();
    label->set_xalign(0.0f);
    label->set_margin_top(8);
    add_class(*label, "countdown-label");
    dialog->get_message_area()->pack_start(*label, Gtk::PACK_SHRINK);
    label->show();
    dialog->get_message_area()->show_all();

    auto* state = new State();
    state->dialog = dialog;
    state->countdown_label = label;
    state->on_finish = std::move(on_finish);
    state->remaining = std::max(1, seconds);

    auto update_label = [state]() {
        state->countdown_label->set_text("La acción se ejecutará en " +
                                         std::to_string(state->remaining) + " segundo" +
                                         (state->remaining == 1 ? "" : "s") + ".");
    };
    update_label();

    dialog->signal_response().connect([state](int response) {
        state->finish(response == Gtk::RESPONSE_OK);
    });
    dialog->signal_delete_event().connect([state](GdkEventAny*) {
        state->finish(false);
        return true;
    });

    state->timer = Glib::signal_timeout().connect(
        [state, update_label]() {
            --state->remaining;
            if (state->remaining <= 0) {
                state->finish(true);
                return false;
            }
            update_label();
            return true;
        },
        1000);
    dialog->show();
}

void alert(Gtk::Window* parent, const std::string& title, const std::string& message) {    Gtk::MessageDialog* dialog = nullptr;
    if (parent != nullptr) {
        dialog = new Gtk::MessageDialog(*parent, message, false, Gtk::MESSAGE_INFO,
                                        Gtk::BUTTONS_CLOSE, true);
    } else {
        dialog = new Gtk::MessageDialog(message, false, Gtk::MESSAGE_INFO, Gtk::BUTTONS_CLOSE,
                                        true);
    }
    dialog->set_title(title);
    dialog->signal_response().connect([dialog](int) {
        dialog->hide();
        delete dialog;
    });
    dialog->show();
}

} // namespace desktop::ui
