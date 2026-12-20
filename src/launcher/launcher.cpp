#include "launcher.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"

#include <gtkmm/eventbox.h>
#include <gtkmm/grid.h>
#include <gtkmm/image.h>
#include <gtkmm/menu.h>
#include <gtkmm/menuitem.h>
#include <gtkmm/radiobutton.h>
#include <glibmm/main.h>
#include <gtkmm/separator.h>
#include <gtkmm/separatormenuitem.h>

#include <algorithm>

namespace desktop::launcher {

namespace {

constexpr int kWidth = 640;
constexpr int kHeight = 480;

Gtk::Widget* app_button(const xdg::AppEntry& entry, int icon_size) {
    auto* button = new Gtk::Button();
    button->set_relief(Gtk::RELIEF_NONE);
    button->set_size_request(96, 92);
    auto* box = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 6);
    box->set_halign(Gtk::ALIGN_CENTER);
    box->set_valign(Gtk::ALIGN_CENTER);
    auto* icon = new Gtk::Image();
    Glib::RefPtr<Gdk::Pixbuf> pixbuf = Icons::app_icon(entry.info, icon_size);
    if (pixbuf) {
        icon->set(pixbuf);
    } else if (!entry.icon_name.empty()) {
        icon->set_from_icon_name(entry.icon_name, Gtk::ICON_SIZE_DIALOG);
        icon->set_pixel_size(icon_size);
    } else {
        icon->set_from_icon_name("application-x-executable", Gtk::ICON_SIZE_DIALOG);
        icon->set_pixel_size(icon_size);
    }
    box->pack_start(*icon, Gtk::PACK_SHRINK);
    auto* label = ui::label(entry.name, "launcher-app-name", Gtk::ALIGN_CENTER);
    label->set_max_width_chars(14);
    label->set_ellipsize(Pango::ELLIPSIZE_END);
    label->set_justify(Gtk::JUSTIFY_CENTER);
    box->pack_start(*label, Gtk::PACK_SHRINK);
    button->add(*box);
    ui::add_class(*button, "launcher-app");
    button->show_all();
    return button;
}

} // namespace

LauncherWindow::LauncherWindow() {
    ui::configure_popup(*this, kWidth, kHeight);
    ui::round_popup_window(*this, 18);
    ui::add_class(*this, "launcher-window");
    set_type_hint(Gdk::WINDOW_TYPE_HINT_POPUP_MENU);
    set_skip_taskbar_hint(true);
    set_skip_pager_hint(true);
    set_keep_above(true);
    set_decorated(false);
    set_resizable(false);
    set_default_size(kWidth, kHeight);
    set_title("Lanzador de aplicaciones");
    add_events(Gdk::BUTTON_PRESS_MASK);
    signal_button_press_event().connect([this](GdkEventButton* event) {
        int x, y;
        get_window()->get_origin(x, y);
        if (event->x_root >= x && event->x_root < x + get_width() &&
            event->y_root >= y && event->y_root < y + get_height()) return false;
        close_menu();
        return true;
    }, false);
    signal_hide().connect(sigc::mem_fun(*this, &LauncherWindow::release_pointer));
    signal_map_event().connect([this](GdkEventAny*) {
        grab_pointer();
        return false;
    });
    set_size_request(kWidth, kHeight);
    build();
    apps_ = xdg::load_applications();
    load_categories();
    apply_filter();
    signal_key_press_event().connect([this](GdkEventKey* event) { return on_key_press(event); });
    signal_focus_out_event().connect([this](GdkEventFocus* event) { return on_focus_out(event); });
    settings_.signal_changed().connect([this](const Glib::ustring& key) {
        if (key == "launcher-favorites" || key == "dock-pinned") {
            if (key == "launcher-favorites") load_categories();
            apply_filter();
        }
    });
}

LauncherWindow::~LauncherWindow() {
    release_pointer();
    if (fade_connection_.connected()) {
        fade_connection_.disconnect();
    }
}

void LauncherWindow::build() {
    root_.set_margin_top(12);
    root_.set_margin_bottom(12);
    root_.set_margin_start(14);
    root_.set_margin_end(14);
    ui::add_class(root_, "launcher-content");
    add(root_);

    search_.set_placeholder_text("Buscar aplicaciones");
    search_.set_icon_from_icon_name("system-search-symbolic", Gtk::ENTRY_ICON_PRIMARY);
    search_.set_icon_from_icon_name("edit-clear-symbolic", Gtk::ENTRY_ICON_SECONDARY);
    search_.signal_changed().connect([this]() { apply_filter(); });
    search_.signal_icon_press().connect([this](Gtk::EntryIconPosition position, const GdkEventButton*) {
        if (position == Gtk::ENTRY_ICON_SECONDARY) {
            search_.set_text("");
        }
    });
    ui::add_class(search_, "launcher-search");
    root_.pack_start(search_, Gtk::PACK_SHRINK);

    auto* body = new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12);
    category_box_.set_spacing(2);
    category_box_.set_size_request(140, -1);
    category_box_.set_valign(Gtk::ALIGN_START);
    auto* category_scroll = new Gtk::ScrolledWindow();
    category_scroll->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    category_scroll->set_size_request(140, -1);
    category_scroll->add(category_box_);
    body->pack_start(*category_scroll, Gtk::PACK_SHRINK);

    grid_.set_selection_mode(Gtk::SELECTION_NONE);
    grid_.set_homogeneous(true);
    grid_.set_column_spacing(6);
    grid_.set_row_spacing(6);
    grid_.set_max_children_per_line(6);
    grid_.set_min_children_per_line(4);
    grid_.set_valign(Gtk::ALIGN_START);
    grid_.set_margin_top(4);
    grid_.set_margin_bottom(4);

    scroll_.set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
    scroll_.set_hexpand(true);
    scroll_.set_vexpand(true);
    auto* grid_box = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 0);
    grid_box->pack_start(grid_, Gtk::PACK_SHRINK);
    empty_label_.set_text("No hay aplicaciones que coincidan con la búsqueda.");
    ui::add_class(empty_label_, "dim-label");
    empty_label_.set_halign(Gtk::ALIGN_CENTER);
    empty_label_.set_no_show_all(true);
    grid_box->pack_start(empty_label_, Gtk::PACK_SHRINK);
    scroll_.add(*grid_box);
    body->pack_start(scroll_, Gtk::PACK_EXPAND_WIDGET);
    root_.pack_start(*body, Gtk::PACK_EXPAND_WIDGET);
    // Show the content only: the launcher window itself must stay unmapped until
    // open_menu() is called, otherwise an empty menu would appear at start-up.
    root_.show_all();
    empty_label_.hide();
}

void LauncherWindow::load_categories() {
    for (Gtk::Widget* child : category_box_.get_children()) {
        category_box_.remove(*child);
    }
    Gtk::RadioButton::Group group;
    const auto favorites = settings_.strv("launcher-favorites");
    const auto populated = [&](const std::string& id) {
        return id == "all" || !xdg::filter(apps_, id, favorites).empty();
    };
    if (!populated(category_)) category_ = "all";

    for (const auto& category : xdg::categories()) {
        if (!populated(category.id)) continue;
        auto* button = Gtk::manage(new Gtk::RadioButton(group, category.label));
        if (category.id == category_) button->set_active(true);
        button->set_mode(false);
        button->set_relief(Gtk::RELIEF_NONE);
        button->set_halign(Gtk::ALIGN_FILL);
        ui::add_class(*button, "launcher-category");
        const std::string id = category.id;
        button->signal_toggled().connect([this, button, id]() {
            if (button->get_active()) select_category(id);
        });
        category_box_.pack_start(*button, Gtk::PACK_SHRINK);
    }
    category_box_.show_all();
}

void LauncherWindow::select_category(const std::string& category) {
    category_ = category;
    settings_.set_str("launcher-last-category", category);
    search_.set_text("");
    apply_filter();
}

void LauncherWindow::apply_filter() {
    const auto favorites = settings_.strv("launcher-favorites");
    const std::string query = search_.get_text().raw();
    auto visible = xdg::filter(apps_, category_, favorites);
    if (!query.empty()) {
        visible = xdg::search(visible, query);
    }
    for (Gtk::Widget* child : grid_.get_children()) {
        grid_.remove(*child);
    }
    const Palette& palette = Theme::current();
    for (const auto& entry : visible) {
        Gtk::Widget* button = app_button(entry, 48);
        auto* child = new Gtk::FlowBoxChild();
        child->add(*button);
        child->set_halign(Gtk::ALIGN_CENTER);
        auto* flow_button = dynamic_cast<Gtk::Button*>(button);
        if (flow_button != nullptr) {
            xdg::AppEntry copy = entry;
            flow_button->signal_clicked().connect([this, copy]() { activate(copy); });
            flow_button->signal_button_press_event().connect(
                [this, copy](GdkEventButton* event) {
                    if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
                        show_context_menu(copy, reinterpret_cast<GdkEvent*>(event));
                        return true;
                    }
                    return false;
                });
        }
        grid_.add(*child);
    }
    grid_.show_all();
    if (visible.empty()) {
        empty_label_.show();
    } else {
        empty_label_.hide();
    }
    (void)palette;
}

void LauncherWindow::activate(const xdg::AppEntry& entry) {
    close_menu();
    xdg::launch(entry);
}

void LauncherWindow::toggle_favorite(const std::string& id) {
    auto favorites = settings_.strv("launcher-favorites");
    auto found = std::find(favorites.begin(), favorites.end(), id);
    if (found == favorites.end()) {
        favorites.push_back(id);
    } else {
        favorites.erase(found);
    }
    settings_.set_strv("launcher-favorites", favorites);
    apply_filter();
}

void LauncherWindow::toggle_pinned(const std::string& id) {
    auto pinned = settings_.strv("dock-pinned");
    auto found = std::find(pinned.begin(), pinned.end(), id);
    if (found == pinned.end()) {
        pinned.push_back(id);
    } else {
        pinned.erase(found);
    }
    settings_.set_strv("dock-pinned", pinned);
}

void LauncherWindow::show_context_menu(const xdg::AppEntry& entry, const GdkEvent* event) {
    auto* menu = ui::menu();
    const auto favorites = settings_.strv("launcher-favorites");
    const bool is_favorite =
        std::find(favorites.begin(), favorites.end(), entry.id) != favorites.end();
    const auto pinned = settings_.strv("dock-pinned");
    const bool is_pinned = std::find(pinned.begin(), pinned.end(), entry.id) != pinned.end();
    const Palette& palette = Theme::current();

    Gtk::MenuItem* open = ui::menu_icon_item("launcher", "Abrir", palette.icon);
    open->signal_activate().connect([this, entry]() { activate(entry); });
    menu->append(*open);

    Gtk::MenuItem* favorite = ui::menu_icon_item(
        is_favorite ? "star-filled" : "star",
        is_favorite ? "Quitar de favoritos" : "Añadir a favoritos", palette.icon);
    favorite->signal_activate().connect([this, id = entry.id]() { toggle_favorite(id); });
    menu->append(*favorite);

    Gtk::MenuItem* pin = ui::menu_icon_item("appearance",
                                            is_pinned ? "Desanclar del dock" : "Anclar al dock",
                                            palette.icon);
    pin->signal_activate().connect([this, id = entry.id]() { toggle_pinned(id); });
    menu->append(*pin);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));

    Gtk::MenuItem* shortcut = ui::menu_icon_item("documents", "Crear acceso directo",
                                                 palette.icon);
    shortcut->signal_activate().connect([this, entry]() {
        const std::string path = xdg::create_shortcut(entry);
        if (path.empty()) {
            ui::alert(this, "Acceso directo", "No se pudo crear el acceso directo.");
        }
    });
    menu->append(*shortcut);

    Gtk::MenuItem* info = ui::menu_icon_item("info", "Información", palette.icon);
    info->signal_activate().connect([this, entry]() { show_info(entry); });
    menu->append(*info);

    menu->show_all();
    menu_open_ = true;
    release_pointer();
    menu->signal_deactivate().connect([this, menu]() {
        menu_open_ = false;
        Glib::signal_idle().connect_once(sigc::mem_fun(*this, &LauncherWindow::grab_pointer));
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

void LauncherWindow::show_info(const xdg::AppEntry& entry) {
    const std::string command = entry.info ? entry.info->get_commandline() : "";
    std::string categories;
    for (const auto& category : entry.categories) {
        if (!categories.empty()) {
            categories += ", ";
        }
        categories += category;
    }
    const std::string message = entry.name + "\n\n" +
                                (entry.comment.empty() ? "Sin descripción disponible."
                                                       : entry.comment) +
                                "\n\nIdentificador: " + entry.id +
                                "\nOrden: " + (command.empty() ? "no declarada" : command) +
                                "\nCategorías: " + (categories.empty() ? "no declaradas" : categories);
    ui::alert(this, "Información de la aplicación", message);
}

void LauncherWindow::open_menu(int dock_height, const std::string& edge, int monitor) {
    apps_ = xdg::load_applications();
    load_categories();
    search_.set_text("");
    apply_filter();
    if (edge == "left" || edge == "right") {
        const auto area = ui::monitor_rect(monitor);
        const int x = edge == "left" ? area.x + dock_height + 8
                                      : area.right() - dock_height - kWidth - 8;
        const int y = area.y + (area.height - kHeight) / 2;
        move(std::max(area.x, x), std::max(area.y, y));
    } else {
        ui::position_above_dock(*this, kWidth, kHeight, dock_height);
    }
    show_all();
    deiconify();
    raise();
    present();
    menu_open_ = false;
    fade_in();
    search_.grab_focus();
    grab_pointer();
}

void LauncherWindow::grab_pointer() {
    if (grabbed_seat_ || closing_ || menu_open_ || !is_visible()) return;
    auto* seat = gdk_display_get_default_seat(get_display()->gobj());
    if (gdk_seat_grab(seat, get_window()->gobj(), GDK_SEAT_CAPABILITY_POINTER, TRUE,
                      nullptr, nullptr, nullptr, nullptr) == GDK_GRAB_SUCCESS) {
        grabbed_seat_ = seat;
        gtk_grab_add(GTK_WIDGET(gobj()));
    }
}

void LauncherWindow::release_pointer() {
    if (!grabbed_seat_) return;
    gtk_grab_remove(GTK_WIDGET(gobj()));
    gdk_seat_ungrab(grabbed_seat_);
    grabbed_seat_ = nullptr;
}

void LauncherWindow::close_menu() {
    if (!is_visible() || closing_) {
        return;
    }
    release_pointer();
    fade_out();
}

bool LauncherWindow::is_open() const { return is_visible(); }

void LauncherWindow::fade_in() {
    if (fade_connection_.connected()) {
        fade_connection_.disconnect();
    }
    closing_ = false;
    if (!settings_.boolean("animations")) {
        set_opacity(1.0);
        return;
    }
    fade_step_ = 0;
    set_opacity(0.0);
    fade_connection_ = Glib::signal_timeout().connect(
        [this]() {
            fade_step_ += 1;
            const double value = std::min(1.0, fade_step_ / 10.0);
            set_opacity(value);
            if (value >= 1.0) {
                fade_connection_.disconnect();
            }
            return true;
        },
        15);
}

void LauncherWindow::fade_out() {
    if (fade_connection_.connected()) {
        fade_connection_.disconnect();
    }
    closing_ = true;
    if (!settings_.boolean("animations")) {
        hide();
        menu_open_ = false;
        closed_();
        return;
    }
    fade_step_ = 10;
    fade_connection_ = Glib::signal_timeout().connect(
        [this]() {
            fade_step_ -= 1;
            const double value = std::max(0.0, fade_step_ / 10.0);
            set_opacity(value);
            if (fade_step_ <= 0) {
                fade_connection_.disconnect();
                hide();
                set_opacity(1.0);
                closing_ = false;
                menu_open_ = false;
                closed_();
            }
            return true;
        },
        12);
}

bool LauncherWindow::on_key_press(GdkEventKey* event) {
    if (event->keyval == GDK_KEY_Escape) {
        close_menu();
        return true;
    }
    if (event->keyval == GDK_KEY_Return || event->keyval == GDK_KEY_KP_Enter) {
        const std::string text = search_.get_text().raw();
        if (!text.empty()) {
            std::vector<xdg::AppEntry> matches = xdg::search(apps_, text);
            if (!matches.empty()) {
                activate(matches.front());
                return true;
            }
        }
    }
    return false;
}

bool LauncherWindow::on_focus_out(GdkEventFocus*) {
    if (menu_open_) {
        return false;
    }
    close_menu();
    return false;
}

} // namespace desktop::launcher
