#include "dock.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/xdg.hpp"
#include "platform/x11/x11.hpp"
#include "services/applications/applications_service.hpp"

#include <gdkmm/screen.h>
#include <giomm/appinfo.h>
#include <giomm/desktopappinfo.h>
#include <giomm/file.h>

#include <gio/gdesktopappinfo.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <gtkmm/separatormenuitem.h>

#include <glib.h>

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>

namespace desktop::dock {

using ui::add_class;

namespace {

constexpr const char* kDockIntrospection =
    "<node>"
    "  <interface name='org.desktop.Dock'>"
    "    <method name='ToggleLauncher'><arg type='b' direction='out'/></method>"
    "    <method name='OpenSettings'><arg type='s' direction='in'/></method>"
    "  </interface>"
    "</node>";

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string normalize(std::string value) {
    value = lower(std::move(value));
    value.erase(std::remove_if(value.begin(), value.end(),
                               [](char c) {
                                   return !std::isalnum(static_cast<unsigned char>(c));
                               }),
                value.end());
    return value;
}

std::string settings_binary() {
    const char* found = g_find_program_in_path("stellar-settings");
    if (found != nullptr) {
        return std::string(found);
    }
    return std::string(DESKTOP_BUILD_SCHEMA_DIR) + "/../stellar-settings";
}

std::filesystem::path trash_directory() {
    return std::filesystem::path(Glib::get_user_data_dir()) / "Trash";
}

bool trash_has_items() {
    std::error_code error;
    const std::filesystem::path files = trash_directory() / "files";
    if (!std::filesystem::is_directory(files, error)) {
        return false;
    }
    for (const auto& entry : std::filesystem::directory_iterator(files, error)) {
        (void)entry;
        return true;
    }
    return false;
}

std::string path_uri(const std::string& path) {
    if (path.empty()) {
        return {};
    }
    try {
        return Gio::File::create_for_path(path)->get_uri();
    } catch (const Glib::Error&) {
        return {};
    }
}

std::string desktop_entry_string(const Glib::RefPtr<Gio::DesktopAppInfo>& app, const char* key) {
    if (!app) {
        return {};
    }
    const char* value = g_desktop_app_info_get_string(app->gobj(), key);
    return value != nullptr ? std::string(value) : std::string();
}

Gtk::Image* app_image(const xdg::AppEntry& entry, int size) {
    if (entry.info) {
        auto pixbuf = Icons::app_icon(entry.info, size);
        if (pixbuf) {
            return ui::pixbuf_image(pixbuf);
        }
    }
    return ui::symbolic("folder", size, Theme::current().icon);
}

struct SettingsCallData {
    std::string page;
};

void settings_call_finished(GObject* source, GAsyncResult* result, gpointer data) {
    std::unique_ptr<SettingsCallData> context(static_cast<SettingsCallData*>(data));
    GError* error = nullptr;
    GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
    if (reply != nullptr) {
        g_variant_unref(reply);
    }
    if (error != nullptr) {
        g_error_free(error);
        std::vector<std::string> argv = {settings_binary(), "--page", context->page};
        ui::spawn(argv, {});
    }
}

struct LauncherCallData {
    DockWindow* dock{nullptr};
};

} // namespace

DockWindow::DockWindow() {
    set_title("Stellar Dock");
    set_decorated(false);
    set_resizable(true);
    set_type_hint(Gdk::WINDOW_TYPE_HINT_DOCK);
    set_accept_focus(false);
    set_skip_taskbar_hint(true);
    set_skip_pager_hint(true);
    set_keep_above(true);
    if (auto screen = get_screen()) {
        auto visual = screen->get_rgba_visual();
        if (visual) {
            gtk_widget_set_visual(GTK_WIDGET(gobj()), visual->gobj());
        }
    }
    add_class(*this, "dock-window");
    const std::string active = settings_.str("wm-active");
    wm_ = wm::create_backend(active == "muffin" ? "muffin" : "xfwm4");
    launcher_ = std::make_unique<launcher::LauncherWindow>();
    build_surface();
    apply_geometry();
    refresh_trash_icon();
    rebuild_items();

    signal_map().connect([this]() {
        gtk_window_stick(GTK_WINDOW(gobj()));
        apply_geometry();
        update_strut();
    });
    signal_enter_notify_event().connect(
        [this](GdkEventCrossing* event) { return on_enter(event); });
    signal_leave_notify_event().connect(
        [this](GdkEventCrossing* event) { return on_leave(event); });
    signal_button_press_event().connect(
        [this](GdkEventButton* event) { return on_button_press(event); });

    windows_connection_ = wm_->signal_windows_changed().connect([this]() {
        refresh_window_state();
        update_visibility();
    });

    settings_.signal_changed().connect([this](const Glib::ustring& key) {
        if (key == "dock-pinned" || key == "dock-show-running" ||
            key == "dock-show-indicators" || key == "dock-icon-size") {
            rebuild_items();
            apply_geometry();
        } else if (key == "dock-height" || key == "dock-width" ||
                   key == "dock-position" ||
                   key == "dock-side-alignment" || key == "panel-monitor" ||
                   key == "panel-height") {
            if (slide_connection_.connected()) slide_connection_.disconnect();
            revealed_ = true;
            apply_geometry();
            rebuild_items();
            update_strut();
            update_visibility();
        } else if (key == "theme" || key == "icon-theme" || key == "accent-color" || key == "font-family" ||
                   key == "font-size" || key == "transparency" || key == "dock-opacity") {
            Theme::apply(settings_);
            apply_geometry();
            rebuild_items();
        } else if (key == "dock-autohide" || key == "dock-intelligent-hide") {
            update_visibility();
        }
    });

    if (auto display = Gdk::Display::get_default()) {
        display->signal_monitor_added().connect([this](const Glib::RefPtr<Gdk::Monitor>&) {
            apply_geometry();
            update_strut();
        });
        display->signal_monitor_removed().connect([this](const Glib::RefPtr<Gdk::Monitor>&) {
            apply_geometry();
            update_strut();
        });
    }

    trash_connection_ = Glib::signal_timeout().connect(
        [this]() {
            refresh_trash_icon();
            return true;
        },
        5000);

    hide_connection_ = Glib::signal_timeout().connect(
        [this]() {
            if (!autohide_ && !settings_.boolean("dock-intelligent-hide")) {
                return true;
            }
            update_visibility();
            return true;
        },
        150);

    show_all();
    hide();
    show_all();
    Glib::signal_idle().connect_once([this]() {
        place();
        update_visibility();
        update_strut();
    });
}

DockWindow::~DockWindow() {
    destroyed_ = true;
    if (hide_connection_.connected()) {
        hide_connection_.disconnect();
    }
    if (slide_connection_.connected()) {
        slide_connection_.disconnect();
    }
    if (trash_connection_.connected()) {
        trash_connection_.disconnect();
    }
}

void DockWindow::build_surface() {
    add_class(base_, "dock-base");
    add(base_);
    surface_.set_margin_bottom(7);
    add_class(surface_, "dock-surface");
    base_.pack_start(surface_, Gtk::PACK_EXPAND_WIDGET);

    items_.set_valign(Gtk::ALIGN_CENTER);
    items_.set_halign(Gtk::ALIGN_FILL);
    items_.set_homogeneous(true);
    items_.set_hexpand(true);
    items_.set_margin_start(11);
    items_.set_margin_end(17);
    surface_.pack_start(items_, Gtk::PACK_EXPAND_WIDGET);
    surface_.pack_start(side_spacer_, Gtk::PACK_EXPAND_WIDGET);
    side_spacer_.set_no_show_all(true);
    side_spacer_.hide();

    separator_.set_size_request(1, settings_.integer("dock-icon-size"));
    separator_.set_valign(Gtk::ALIGN_CENTER);
    add_class(separator_, "dock-separator");
    surface_.pack_start(separator_, Gtk::PACK_SHRINK);
    surface_.set_spacing(0);

    trash_button_.set_relief(Gtk::RELIEF_NONE);
    trash_button_.set_focus_on_click(false);
    trash_button_.set_margin_start(6);
    trash_button_.set_valign(Gtk::ALIGN_CENTER);
    trash_button_.set_tooltip_text("Papelera");
    add_class(trash_button_, "dock-item");
    add_class(trash_button_, "flat-button");
    trash_image_ = ui::symbolic("dock-trash", settings_.integer("dock-icon-size"),
                                Theme::current().icon);
    trash_button_.add(*trash_image_);
    trash_button_.signal_clicked().connect([this]() {
        if (trash_has_items()) {
            xdg::launch_uri("trash:///");
        } else {
            ui::alert(this, "Papelera", "La papelera está vacía.");
        }
    });
    trash_button_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
            auto* menu = ui::menu();
            Gtk::MenuItem* open = ui::menu_icon_item("trash-empty", "Abrir papelera",
                                                     Theme::current().icon);
            open->signal_activate().connect([this]() { xdg::launch_uri("trash:///"); });
            menu->append(*open);
            Gtk::MenuItem* empty = ui::menu_icon_item("remove", "Vaciar papelera",
                                                      Theme::current().icon);
            empty->set_sensitive(trash_has_items());
            empty->signal_activate().connect([this]() { empty_trash(); });
            menu->append(*empty);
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
            menu->popup_at_pointer(reinterpret_cast<GdkEvent*>(event));
            return true;
        }
        return false;
    });

    trash_button_.drag_dest_set({Gtk::TargetEntry("text/uri-list")}, Gtk::DEST_DEFAULT_ALL,
                                Gdk::ACTION_MOVE);
    trash_button_.signal_drag_data_received().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>& context, int, int,
               const Gtk::SelectionData& selection, guint, guint time) {
            const bool accepted = selection.get_target() == "text/uri-list";
            if (accepted) {
                std::vector<std::string> uris;
                for (const auto& uri : selection.get_uris()) {
                    uris.push_back(uri);
                }
                trash_uris(uris);
            }
            context->drag_finish(accepted, false, time);
        });

    surface_.pack_start(trash_button_, Gtk::PACK_SHRINK);
}

void DockWindow::rebuild_items() {
    indicators_.clear();
    for (Gtk::Widget* child : items_.get_children()) {
        items_.remove(*child);
        delete child;
    }
    const Palette& palette = Theme::current();
    const int icon_size = effective_icon_size();
    const auto pinned = settings_.strv("dock-pinned");

    const auto windows = wm_->windows();
    displayed_windows_ = windows;

    auto add_item = [&](const std::string& id, const std::string& icon, const std::string& tooltip,
                        bool filled) {
        auto* button = new Gtk::Button();
        button->set_relief(Gtk::RELIEF_NONE);
        button->set_focus_on_click(false);
        button->set_size_request(icon_size + 16, icon_size + 16);
        button->set_tooltip_text(tooltip);
        add_class(*button, "dock-item");
        auto* box = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 3);
        box->set_halign(Gtk::ALIGN_CENTER);
        box->set_valign(Gtk::ALIGN_CENTER);
        auto* image = ui::symbolic("dock-" + icon, icon_size,
                                   filled ? palette.accent : darken(palette.icon, 0.86));
        box->pack_start(*image, Gtk::PACK_SHRINK);
        auto* indicator = new Gtk::Box();
        indicator->set_size_request(6, 3);
        indicator->set_halign(Gtk::ALIGN_CENTER);
        const auto windows_for_id = windows_for(id);
        const bool running = !windows_for_id.empty();
        const bool active =
            std::any_of(windows_for_id.begin(), windows_for_id.end(),
                        [](const wm::WindowInfo& window) { return window.active; });
        if (settings_.boolean("dock-show-indicators") && running) {
            indicators_.emplace_back(indicator, std::vector<unsigned long>{});
            for (const auto& w : windows_for_id) indicators_.back().second.push_back(w.xid);
            add_class(*indicator, "dock-indicator");
            if (active) {
                add_class(*indicator, "active");
            }
            indicator->show();
        } else {
            indicator->set_opacity(0.0);
        }
        box->pack_start(*indicator, Gtk::PACK_SHRINK);
        button->add(*box);
        button->show_all();
        if (!running) {
            indicator->set_opacity(0.0);
        }
        button->signal_clicked().connect([this, id]() { activate_slot(id, false); });
        button->signal_button_press_event().connect([this, id](GdkEventButton* event) {
            if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
                show_slot_menu(id, reinterpret_cast<GdkEvent*>(event));
                return true;
            }
            if (event->type == GDK_BUTTON_PRESS && event->button == 2) {
                activate_slot(id, true);
                return true;
            }
            return false;
        });
        items_.pack_start(*button, Gtk::PACK_EXPAND_WIDGET);
    };

    for (const std::string& id : pinned) {
        if (id == "launcher") {
            add_item("launcher", "launcher", "Aplicaciones", false);
        } else if (id == "files") {
            add_item("files", "folder", "Archivos", false);
        } else if (id == "settings") {
            add_item("settings", "settings", "Centro de Configuración", false);
        } else if (id == "appearance") {
            add_item("appearance", "appearance", "Apariencia", false);
        } else {
            auto app = xdg::find_by_id(id);
            if (app) {
                auto* button = new Gtk::Button();
                button->set_relief(Gtk::RELIEF_NONE);
                button->set_focus_on_click(false);
                button->set_size_request(icon_size + 16, icon_size + 16);
                auto* box = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 3);
                box->set_halign(Gtk::ALIGN_CENTER);
                box->set_valign(Gtk::ALIGN_CENTER);
                box->pack_start(*app_image(xdg::AppEntry{app, id, app->get_name(), "", "", "", "",
                                                         {}, {}},
                                           icon_size),
                                Gtk::PACK_SHRINK);
                auto* indicator = new Gtk::Box();
                indicator->set_size_request(6, 3);
                indicator->set_halign(Gtk::ALIGN_CENTER);
                const auto app_windows = windows_for(id);
                if (settings_.boolean("dock-show-indicators") && !app_windows.empty()) {
                    indicators_.emplace_back(indicator, std::vector<unsigned long>{});
                    for (const auto& w : app_windows) indicators_.back().second.push_back(w.xid);
                    add_class(*indicator, "dock-indicator");
                    if (std::any_of(app_windows.begin(), app_windows.end(),
                                    [](const wm::WindowInfo& window) { return window.active; })) {
                        add_class(*indicator, "active");
                    }
                } else {
                    indicator->set_opacity(0.0);
                }
                box->pack_start(*indicator, Gtk::PACK_SHRINK);
                button->add(*box);
                button->set_tooltip_text(app->get_name());
                add_class(*button, "dock-item");
                button->show_all();
                button->signal_clicked().connect([this, id]() { activate_slot(id, false); });
                button->signal_button_press_event().connect([this, id](GdkEventButton* event) {
                    if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
                        show_slot_menu(id, reinterpret_cast<GdkEvent*>(event));
                        return true;
                    }
                    if (event->type == GDK_BUTTON_PRESS && event->button == 2) {
                        activate_slot(id, true);
                        return true;
                    }
                    return false;
                });
                items_.pack_start(*button, Gtk::PACK_EXPAND_WIDGET);
            }
        }
    }

    if (settings_.boolean("dock-show-running")) {
        for (const auto& window : windows) {
            if (window.skip_tasklist) {
                continue;
            }
            bool matched = false;
            for (const std::string& id : pinned) {
                if (window_matches(window, id)) {
                    matched = true;
                    break;
                }
            }
            if (matched) {
                continue;
            }
            auto* button = new Gtk::Button();
            button->set_relief(Gtk::RELIEF_NONE);
            button->set_focus_on_click(false);
            button->set_size_request(icon_size + 16, icon_size + 16);
            add_class(*button, "dock-item");
            auto* box = new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 3);
            box->set_halign(Gtk::ALIGN_CENTER);
            box->set_valign(Gtk::ALIGN_CENTER);
            Gtk::Widget* image = nullptr;
            if (window.icon) {
                image = ui::pixbuf_image(window.icon->scale_simple(
                    icon_size, icon_size, Gdk::INTERP_BILINEAR));
            } else {
                image = ui::symbolic("launcher", icon_size, palette.icon);
            }
            box->pack_start(*image, Gtk::PACK_SHRINK);
            auto* indicator = new Gtk::Box();
            indicator->set_size_request(6, 3);
            indicator->set_halign(Gtk::ALIGN_CENTER);
            if (settings_.boolean("dock-show-indicators")) {
                indicators_.emplace_back(indicator, std::vector<unsigned long>{window.xid});
                add_class(*indicator, "dock-indicator");
                if (window.active) {
                    add_class(*indicator, "active");
                }
            } else {
                indicator->set_opacity(0.0);
            }
            box->pack_start(*indicator, Gtk::PACK_SHRINK);
            button->add(*box);
            button->set_tooltip_text(window.title);
            button->show_all();
            const unsigned long xid = window.xid;
            button->signal_clicked().connect([this, xid]() {
                toggle_window(xid);
            });
            button->signal_button_press_event().connect(
                [this, window](GdkEventButton* event) {
                    if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
                        auto* menu = ui::menu();
                        const Palette& palette = Theme::current();
                        Gtk::MenuItem* activate =
                            ui::menu_icon_item("launcher", "Activar", palette.icon);
                        const unsigned long xid = window.xid;
                        activate->signal_activate().connect([this, xid]() { wm_->activate(xid); });
                        menu->append(*activate);
                        Gtk::MenuItem* minimize =
                            ui::menu_icon_item("chevron-down", "Minimizar", palette.icon);
                        minimize->signal_activate().connect([this, xid]() { wm_->minimize(xid); });
                        menu->append(*minimize);
                        Gtk::MenuItem* maximize =
                            ui::menu_icon_item("arrow-up", window.maximized ? "Restaurar" : "Maximizar",
                                               palette.icon);
                        maximize->signal_activate().connect([this, xid, window]() {
                            if (window.maximized) {
                                wm_->restore(xid);
                            } else {
                                wm_->maximize(xid);
                            }
                        });
                        menu->append(*maximize);
                        for (const auto& app : xdg::load_applications()) {
                            if (!window_matches(window, app.id)) continue;
                            auto* pin = ui::menu_icon_item("add", "Anclar al dock", palette.icon);
                            pin->signal_activate().connect([this, id = app.id]() {
                                auto pinned = settings_.strv("dock-pinned");
                                if (std::find(pinned.begin(), pinned.end(), id) != pinned.end()) return;
                                pinned.push_back(id);
                                settings_.set_strv("dock-pinned", pinned);
                            });
                            menu->append(*pin);
                            break;
                        }
                        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
                        Gtk::MenuItem* close =
                            ui::menu_icon_item("close", "Cerrar", palette.icon);
                        close->signal_activate().connect([this, xid]() { wm_->close(xid); });
                        menu->append(*close);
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
                        menu->popup_at_pointer(reinterpret_cast<GdkEvent*>(event));
                        return true;
                    }
                    return false;
                });
            items_.pack_start(*button, Gtk::PACK_EXPAND_WIDGET);
        }
    }

    items_.show_all();
    surface_.show_all();
}

int DockWindow::effective_icon_size() const {
    return std::min(settings_.integer("dock-icon-size"),
                    std::max(16, settings_.integer("dock-height") - 30));
}

void DockWindow::apply_geometry() {
    const bool vertical = settings_.str("dock-position") != "bottom";
    const bool full = vertical;
    const auto bounds = dock_bounds();
    const int width = bounds.width;
    const int height = bounds.height;
    const int icon_size = effective_icon_size();
    base_.set_orientation(vertical ? Gtk::ORIENTATION_HORIZONTAL : Gtk::ORIENTATION_VERTICAL);
    surface_.set_orientation(vertical ? Gtk::ORIENTATION_VERTICAL : Gtk::ORIENTATION_HORIZONTAL);
    items_.set_orientation(vertical ? Gtk::ORIENTATION_VERTICAL : Gtk::ORIENTATION_HORIZONTAL);
    items_.set_homogeneous(!full);
    items_.set_hexpand(!vertical);
    items_.set_vexpand(false);
    items_.set_halign(vertical ? Gtk::ALIGN_CENTER : Gtk::ALIGN_FILL);
    items_.set_valign(vertical && full ? Gtk::ALIGN_START : Gtk::ALIGN_CENTER);
    gtk_box_set_child_packing(surface_.gobj(), GTK_WIDGET(items_.gobj()),
                              full ? FALSE : TRUE, full ? FALSE : TRUE, 0, GTK_PACK_START);
    side_spacer_.set_visible(full);
    surface_.set_margin_bottom(vertical ? 0 : 7);
    items_.set_margin_start(vertical ? 0 : 11);
    items_.set_margin_end(vertical ? 0 : 17);
    trash_button_.set_margin_start(vertical ? 0 : 6);
    separator_.set_orientation(vertical ? Gtk::ORIENTATION_HORIZONTAL : Gtk::ORIENTATION_VERTICAL);
    surface_.reorder_child(items_, 0);
    surface_.reorder_child(side_spacer_, 1);
    surface_.reorder_child(separator_, 2);
    surface_.reorder_child(trash_button_, 3);
    if (vertical) {
        ui::add_class(surface_, "dock-side");
    } else {
        ui::remove_class(surface_, "dock-side");
    }
    if (full) ui::add_class(surface_, "dock-side-panel");
    else ui::remove_class(surface_, "dock-side-panel");
    set_size_request(width, height);
    base_.set_size_request(width, height);
    resize(width, height);
    if (auto window = get_window()) window->resize(width, height);
    separator_.set_size_request(vertical ? icon_size - 2 : 1, vertical ? 1 : icon_size - 2);
    trash_button_.set_size_request(vertical ? icon_size + 16 : std::max(icon_size + 16, width * 99 / 432), icon_size + 16);
    if (trash_image_ != nullptr) {
        refresh_trash_icon();
    }
    place();
}

geom::Rect DockWindow::dock_bounds() const {
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    if (monitor.empty()) {
        return {};
    }
    const auto position = settings_.str("dock-position");
    const int thickness = settings_.integer("dock-height");
    if (position != "bottom") {
        const int top = std::min(settings_.integer("panel-height"), monitor.height);
        const int available = std::max(1, monitor.height - top);
        const int length = available;
        return {position == "left" ? monitor.x : monitor.right() - thickness,
                monitor.y + top + (available - length) / 2, thickness, length};
    }
    const int width = settings_.integer("dock-width");
    return {monitor.x + (monitor.width - width) / 2,
            revealed_ ? monitor.bottom() - thickness : monitor.bottom() - 2, width, thickness};
}

void DockWindow::place() {
    const auto bounds = dock_bounds();
    if (!bounds.empty()) move(bounds.x, bounds.y);
}

void DockWindow::update_strut() {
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
    const auto edge = settings_.str("dock-position");
    geom::Strut strut;
    const bool reserve = edge != "bottom" || (!settings_.boolean("dock-autohide") &&
                                               !settings_.boolean("dock-intelligent-hide"));
    if (reserve) {
        strut = geom::make_strut(dock_bounds(), monitor, root, edge);
    }
    x11::update_strut(*window.get(), strut);
}

void DockWindow::refresh_trash_icon() {
    if (trash_image_ == nullptr) {
        return;
    }
    const std::string icon = trash_has_items() ? "dock-trash-full" : "dock-trash";
    trash_image_->set(Icons::symbolic(icon, effective_icon_size(),
                                      darken(Theme::current().icon, 0.86)));
    if (trash_has_items()) {
        add_class(trash_button_, "dock-trash-full");
    } else {
        ui::remove_class(trash_button_, "dock-trash-full");
    }
    trash_button_.set_tooltip_text(trash_has_items() ? "Papelera (contiene archivos)"
                                                     : "Papelera vacía");
}

void DockWindow::refresh_window_state() {
    overlapped_ = window_overlaps_dock();
    const auto windows = wm_->windows();
    const bool same_items = std::equal(windows.begin(), windows.end(),
        displayed_windows_.begin(), displayed_windows_.end(), [](const auto& a, const auto& b) {
            return a.xid == b.xid && a.title == b.title && a.wm_class == b.wm_class &&
                   a.wm_instance == b.wm_instance && a.maximized == b.maximized && a.icon == b.icon;
        });
    if (!same_items) {
        rebuild_items();
        return;
    }
    const auto active = wm_->active_window();
    for (const auto& [indicator, ids] : indicators_) {
        if (active && std::find(ids.begin(), ids.end(), active->xid) != ids.end()) {
            add_class(*indicator, "active");
        } else {
            ui::remove_class(*indicator, "active");
        }
    }
}

void DockWindow::toggle_window(unsigned long xid) {
    for (const auto& window : wm_->windows()) {
        if (window.xid != xid) continue;
        if (window.minimized ||
            (window.workspace >= 0 && window.workspace != wm_->current_workspace())) {
            wm_->activate(xid);
        } else {
            wm_->minimize(xid);
        }
        return;
    }
}

void DockWindow::activate_slot(const std::string& id, bool new_window) {
    if (id == "launcher") {
        open_launcher();
        return;
    }
    if (!new_window && id != "appearance") {
        const auto windows = windows_for(id);
        if (windows.size() == 1) {
            toggle_window(windows.front().xid);
            return;
        }
        if (!windows.empty()) {
            GdkEvent* event = gtk_get_current_event();
            select_window(windows, event);
            if (event) gdk_event_free(event);
            return;
        }
    }
    if (id == "settings") {
        request_settings("general");
        return;
    }
    if (id == "appearance") {
        request_settings("appearance");
        return;
    }
    if (id == "files") {
        const std::string directory = Glib::get_home_dir();
        if (new_window) {
            const std::string desktop_id = applications::file_manager_desktop_id();
            auto app = xdg::find_by_id(desktop_id);
            if (app) {
                try {
                    std::vector<std::string> files = {path_uri(directory)};
                    app->launch_uris(files);
                    return;
                } catch (const Glib::Error&) {
                }
            }
            applications::launch_file_manager_window(directory);
            return;
        }
        applications::launch_file_manager_window(directory);
        return;
    }
    auto app = xdg::find_by_id(id);
    if (!app) {
        return;
    }
    xdg::launch(xdg::AppEntry{app, id, app->get_name(), "", "", "", "", {}, {}});
}

void DockWindow::show_slot_menu(const std::string& id, const GdkEvent* event) {
    auto* menu = ui::menu();
    const Palette& palette = Theme::current();
    const auto windows = windows_for(id);
    if (id == "files") {
        Gtk::MenuItem* home = ui::menu_icon_item("home", "Carpeta personal", palette.icon);
        home->signal_activate().connect([]() {
            xdg::launch_uri(path_uri(Glib::get_home_dir()));
        });
        menu->append(*home);
        Gtk::MenuItem* documents =
            ui::menu_icon_item("documents", "Documentos", palette.icon);
        documents->signal_activate().connect([]() {
            const char* directory = g_get_user_special_dir(G_USER_DIRECTORY_DOCUMENTS);
            if (directory != nullptr) {
                xdg::launch_uri(path_uri(directory));
            }
        });
        menu->append(*documents);
        Gtk::MenuItem* downloads = ui::menu_icon_item("downloads", "Descargas", palette.icon);
        downloads->signal_activate().connect([]() {
            const char* directory = g_get_user_special_dir(G_USER_DIRECTORY_DOWNLOAD);
            if (directory != nullptr) {
                xdg::launch_uri(path_uri(directory));
            }
        });
        menu->append(*downloads);
        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        Gtk::MenuItem* new_window =
            ui::menu_icon_item("add", "Nueva ventana", palette.icon);
        new_window->signal_activate().connect([this]() { activate_slot("files", true); });
        menu->append(*new_window);
    } else if (id == "settings") {
        Gtk::MenuItem* open =
            ui::menu_icon_item("settings", "Abrir Centro de Configuración", palette.icon);
        open->signal_activate().connect([this]() { request_settings("general"); });
        menu->append(*open);
        Gtk::MenuItem* dock = ui::menu_icon_item("appearance", "Configurar dock", palette.icon);
        dock->signal_activate().connect([this]() { request_settings("dock"); });
        menu->append(*dock);
        Gtk::MenuItem* layout =
            ui::menu_icon_item("defaults", "Restaurar distribución", palette.icon);
        layout->signal_activate().connect([this]() {
            ui::confirm(this, "Restaurar dock",
                        "Se restaurará el orden inicial de lanzadores del dock.",
                        "Restaurar", [this]() {
                            settings_.set_strv("dock-pinned", {"launcher", "files", "settings",
                                                               "appearance"});
                            rebuild_items();
                        });
        });
        menu->append(*layout);
    } else if (id == "appearance") {
        Gtk::MenuItem* open = ui::menu_icon_item("appearance", "Abrir Apariencia", palette.icon);
        open->signal_activate().connect([this]() { request_settings("appearance"); });
        menu->append(*open);
        Gtk::MenuItem* dock = ui::menu_icon_item("settings", "Configurar dock", palette.icon);
        dock->signal_activate().connect([this]() { request_settings("dock"); });
        menu->append(*dock);
    } else if (id == "launcher") {
        Gtk::MenuItem* open = ui::menu_icon_item("launcher", "Abrir menú de aplicaciones",
                                                 palette.icon);
        open->signal_activate().connect([this]() { open_launcher(); });
        menu->append(*open);
        Gtk::MenuItem* dock = ui::menu_icon_item("settings", "Configurar dock", palette.icon);
        dock->signal_activate().connect([this]() { request_settings("dock"); });
        menu->append(*dock);
    } else {
        Gtk::MenuItem* activate = ui::menu_icon_item("launcher", "Activar", palette.icon);
        activate->set_sensitive(!windows.empty());
        activate->signal_activate().connect([this, id]() {
            auto found = windows_for(id);
            if (!found.empty()) {
                wm_->activate(found.front().xid);
            }
        });
        menu->append(*activate);
        Gtk::MenuItem* new_window = ui::menu_icon_item("add", "Nueva ventana", palette.icon);
        new_window->signal_activate().connect([this, id]() { activate_slot(id, true); });
        menu->append(*new_window);
        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        Gtk::MenuItem* unpin = ui::menu_icon_item("remove", "Desanclar del dock", palette.icon);
        unpin->signal_activate().connect([this, id]() {
            auto pinned = settings_.strv("dock-pinned");
            pinned.erase(std::remove(pinned.begin(), pinned.end(), id), pinned.end());
            settings_.set_strv("dock-pinned", pinned);
        });
        menu->append(*unpin);
        if (!windows.empty()) {
            menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
            for (const auto& window : windows) {
                Gtk::MenuItem* item = ui::menu_item(window.title, true);
                const unsigned long xid = window.xid;
                item->signal_activate().connect([this, xid]() { wm_->activate(xid); });
                menu->append(*item);
            }
        }
    }
    if (id == "files" || id == "settings" || id == "appearance") {
        menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
        auto* unpin = ui::menu_icon_item("remove", "Desanclar del dock", palette.icon);
        unpin->signal_activate().connect([this, id]() {
            auto pinned = settings_.strv("dock-pinned");
            pinned.erase(std::remove(pinned.begin(), pinned.end(), id), pinned.end());
            settings_.set_strv("dock-pinned", pinned);
        });
        menu->append(*unpin);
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

void DockWindow::open_launcher() {
    if (!launcher_) {
        return;
    }
    if (launcher_->is_open()) {
        launcher_->close_menu();
        return;
    }
    launcher_->open_menu(settings_.integer("dock-height"), settings_.str("dock-position"),
                         settings_.integer("panel-monitor"));
}

void DockWindow::select_window(const std::vector<wm::WindowInfo>& windows,
                               const GdkEvent* event) {
    auto* menu = ui::menu();
    const Palette& palette = Theme::current();
    for (const auto& window : windows) {
        std::string state;
        if (window.active) {
            state = "activa";
        } else if (window.minimized) {
            state = "minimizada";
        }
        std::string label = window.title;
        if (!state.empty()) {
            label += "  (" + state + ")";
        }
        Gtk::MenuItem* item = ui::menu_icon_item("launcher", label, palette.icon);
        const unsigned long xid = window.xid;
        item->signal_activate().connect([this, xid]() { toggle_window(xid); });
        menu->append(*item);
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

void DockWindow::empty_trash() {
    ui::confirm(this, "Vaciar papelera",
                "Los archivos de la papelera se eliminarán de forma permanente.", "Vaciar",
                [this]() {
                    std::error_code error;
                    const std::filesystem::path trash = trash_directory();
                    for (const char* sub : {"files", "info"}) {
                        const std::filesystem::path directory = trash / sub;
                        if (!std::filesystem::is_directory(directory, error)) {
                            continue;
                        }
                        for (const auto& entry :
                             std::filesystem::directory_iterator(directory, error)) {
                            std::filesystem::remove_all(entry.path(), error);
                        }
                    }
                    refresh_trash_icon();
                    log::info("Papelera vaciada");
                });
}

void DockWindow::trash_uris(const std::vector<std::string>& uris) {
    int failures = 0;
    for (const std::string& uri : uris) {
        try {
            auto file = Gio::File::create_for_uri(uri);
            if (!file->trash()) {
                ++failures;
            }
        } catch (const Glib::Error& error) {
            log::warning("No se pudo mover a la papelera: " + std::string(error.what()));
            ++failures;
        }
    }
    refresh_trash_icon();
    if (failures > 0) {
        ui::alert(this, "Papelera",
                  std::to_string(failures) + " archivo(s) no se pudieron mover a la papelera.");
    }
}

void DockWindow::request_settings(const std::string& page) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        std::vector<std::string> argv = {settings_binary(), "--page", page};
        ui::spawn(argv, {});
        return;
    }
    g_dbus_connection_call(bus, "org.desktop.Settings", "/org/desktop/Settings",
                           "org.desktop.Settings", "Activate", g_variant_new("(s)", page.c_str()),
                           nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
                           &settings_call_finished, new SettingsCallData{page});
    g_object_unref(bus);
}

bool DockWindow::window_matches(const wm::WindowInfo& window, const std::string& id) const {
    const std::string wm_class = normalize(window.wm_class);
    const std::string wm_instance = normalize(window.wm_instance);
    if (id == "settings") {
        return wm_class == "stellarsettings" || wm_instance == "stellarsettings" ||
               wm_class == "desktopsettings" || wm_instance == "desktopsettings";
    }
    if (id == "files") {
        const std::string desktop_id = applications::file_manager_desktop_id();
        auto entry = xdg::find_by_id(desktop_id);
        if (entry) {
            const std::string startup = normalize(desktop_entry_string(entry, "StartupWMClass"));
            if (!startup.empty() && (wm_class == startup || wm_instance == startup)) {
                return true;
            }
            const std::string base = normalize(desktop_id.ends_with(".desktop")
                ? desktop_id.substr(0, desktop_id.size() - 8) : desktop_id);
            if (!base.empty() && (wm_class == base || wm_instance == base)) {
                return true;
            }
        }
        return wm_class.find("nautilus") != std::string::npos ||
               wm_class.find("thunar") != std::string::npos ||
               wm_class.find("nemo") != std::string::npos ||
               wm_class.find("caja") != std::string::npos ||
               wm_class.find("dolphin") != std::string::npos ||
               wm_class.find("pcmanfm") != std::string::npos ||
               wm_class.find("files") != std::string::npos;
    }
    auto entry = xdg::find_by_id(id);
    if (!entry) {
        return false;
    }
    const std::string startup = normalize(desktop_entry_string(entry, "StartupWMClass"));
    if (!startup.empty() && (wm_class == startup || wm_instance == startup)) {
        return true;
    }
    const std::string base = normalize(id.ends_with(".desktop") ? id.substr(0, id.size() - 8) : id);
    return !base.empty() && (wm_class == base || wm_instance == base);
}

std::vector<wm::WindowInfo> DockWindow::windows_for(const std::string& id) const {
    std::vector<wm::WindowInfo> out;
    for (const auto& window : wm_->windows()) {
        if (window.skip_tasklist) {
            continue;
        }
        if (window_matches(window, id)) {
            out.push_back(window);
        }
    }
    return out;
}

std::optional<wm::WindowInfo> DockWindow::active_window() const {
    return wm_->active_window();
}

bool DockWindow::fullscreen_window() const {
    for (const auto& window : wm_->windows()) {
        if (window.fullscreen && !window.minimized) {
            return true;
        }
    }
    return false;
}

bool DockWindow::window_overlaps_dock() const {
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    const geom::Rect dock{monitor.x + (monitor.width - settings_.integer("dock-width")) / 2,
                          monitor.y + monitor.height - settings_.integer("dock-height"),
                          settings_.integer("dock-width"), settings_.integer("dock-height")};
    for (const auto& window : wm_->windows()) {
        if (window.skip_tasklist || window.minimized) {
            continue;
        }
        if (geom::intersects(window.geometry, dock)) {
            return true;
        }
    }
    return false;
}

void DockWindow::update_visibility() {
    if (settings_.str("dock-position") != "bottom") {
        autohide_ = false;
        if (slide_connection_.connected()) slide_connection_.disconnect();
        if (!revealed_) {
            revealed_ = true;
            place();
        }
        update_strut();
        return;
    }
    autohide_ = settings_.boolean("dock-autohide");
    const bool intelligent = settings_.boolean("dock-intelligent-hide");
    const bool fullscreen = fullscreen_window();
    const bool overlap = window_overlaps_dock();
    if (revealed_) {
        if (fullscreen && !pointer_near_dock()) {
            conceal(true);
            return;
        }
        if (autohide_ && !pointer_on_dock()) {
            conceal(true);
            return;
        }
        if (intelligent && !autohide_ && overlap && !pointer_on_dock()) {
            conceal(true);
        }
    } else {
        if (pointer_near_dock()) {
            reveal(true);
            return;
        }
        if (!autohide_ && !(intelligent && overlap && !fullscreen)) {
            reveal(true);
        }
    }
    update_strut();
}

void DockWindow::reveal(bool animate) {
    if (revealed_) {
        return;
    }
    revealed_ = true;
    if (slide_connection_.connected()) {
        slide_connection_.disconnect();
    }
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    const int x = monitor.x + (monitor.width - settings_.integer("dock-width")) / 2;
    const int target = monitor.y + monitor.height - settings_.integer("dock-height");
    if (!animate || !settings_.boolean("animations")) {
        move(x, target);
        return;
    }
    int current_y = 0;
    int current_x = 0;
    if (auto window = get_window()) {
        window->get_position(current_x, current_y);
    }
    slide_from_ = current_y;
    slide_to_ = target;
    slide_step_ = 0;
    slide_connection_ = Glib::signal_timeout().connect(
        [this, x]() {
            slide_step_ += 1;
            const double t = std::min(1.0, slide_step_ / 10.0);
            const int y = static_cast<int>(slide_from_ + (slide_to_ - slide_from_) * t);
            move(x, y);
            if (t >= 1.0) {
                slide_connection_.disconnect();
            }
            return true;
        },
        16);
}

void DockWindow::conceal(bool animate) {
    if (!revealed_) {
        return;
    }
    revealed_ = false;
    if (slide_connection_.connected()) {
        slide_connection_.disconnect();
    }
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    const int x = monitor.x + (monitor.width - settings_.integer("dock-width")) / 2;
    const int target = monitor.y + monitor.height - 2;
    if (!animate || !settings_.boolean("animations")) {
        move(x, target);
        update_strut();
        return;
    }
    int current_y = 0;
    int current_x = 0;
    if (auto window = get_window()) {
        window->get_position(current_x, current_y);
    }
    slide_from_ = current_y;
    slide_to_ = target;
    slide_step_ = 0;
    slide_connection_ = Glib::signal_timeout().connect(
        [this, x]() {
            slide_step_ += 1;
            const double t = std::min(1.0, slide_step_ / 10.0);
            const int y = static_cast<int>(slide_from_ + (slide_to_ - slide_from_) * t);
            move(x, y);
            if (t >= 1.0) {
                slide_connection_.disconnect();
                update_strut();
            }
            return true;
        },
        16);
}

bool DockWindow::pointer_near_dock() const {
    int px = 0;
    int py = 0;
    if (!x11::pointer_position(px, py)) {
        return false;
    }
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    return py >= monitor.bottom() - 3;
}

bool DockWindow::pointer_on_dock() const {
    int px = 0;
    int py = 0;
    if (!x11::pointer_position(px, py)) {
        return false;
    }
    int index = settings_.integer("panel-monitor");
    if (index < 0) {
        index = x11::primary_monitor_index();
    }
    const geom::Rect monitor = ui::monitor_rect(index);
    const geom::Rect dock{monitor.x + (monitor.width - settings_.integer("dock-width")) / 2,
                          monitor.y + monitor.height - settings_.integer("dock-height"),
                          settings_.integer("dock-width"), settings_.integer("dock-height") + 8};
    return px >= dock.x && px < dock.right() && py >= dock.y && py < dock.bottom();
}

bool DockWindow::on_enter(GdkEventCrossing*) {
    if (settings_.boolean("dock-autohide") || settings_.boolean("dock-intelligent-hide")) {
        reveal(true);
    }
    return false;
}

bool DockWindow::on_leave(GdkEventCrossing*) {
    return false;
}

bool DockWindow::on_button_press(GdkEventButton* event) {
    if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
        auto* menu = ui::menu();
        Gtk::MenuItem* configure =
            ui::menu_icon_item("settings", "Configurar dock", Theme::current().icon);
        configure->signal_activate().connect([this]() { request_settings("dock"); });
        menu->append(*configure);
        Gtk::MenuItem* restore =
            ui::menu_icon_item("defaults", "Restaurar distribución", Theme::current().icon);
        restore->signal_activate().connect([this]() {
            settings_.set_strv("dock-pinned", {"launcher", "files", "settings", "appearance"});
            rebuild_items();
        });
        menu->append(*restore);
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
        menu->popup_at_pointer(reinterpret_cast<GdkEvent*>(event));
        return true;
    }
    return false;
}

void DockWindow::toggle_launcher() { open_launcher(); }

void DockWindow::open_settings_page(const std::string& page) { request_settings(page); }

void DockWindow::export_dbus(const Glib::RefPtr<Gio::DBus::Connection>& connection) {
    if (!connection) {
        return;
    }
    GError* error = nullptr;
    GDBusNodeInfo* node = g_dbus_node_info_new_for_xml(kDockIntrospection, &error);
    if (node == nullptr || node->interfaces == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        if (node != nullptr) {
            g_dbus_node_info_unref(node);
        }
        return;
    }
    static const GDBusInterfaceVTable vtable = {
        [](GDBusConnection*, const gchar*, const gchar*, const gchar* interface_name,
           const gchar* method_name, GVariant* parameters, GDBusMethodInvocation* invocation,
           gpointer data) {
            auto* dock = static_cast<DockWindow*>(data);
            if (interface_name == nullptr || method_name == nullptr) {
                g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
                                                      G_DBUS_ERROR_UNKNOWN_METHOD,
                                                      "Método no soportado");
                return;
            }
            const std::string method(method_name);
            if (method == "ToggleLauncher") {
                dock->toggle_launcher();
                g_dbus_method_invocation_return_value(
                    invocation, g_variant_new("(b)", dock->launcher_ && dock->launcher_->is_open()));
                return;
            }
            if (method == "OpenSettings") {
                const gchar* page = nullptr;
                g_variant_get(parameters, "(&s)", &page);
                dock->open_settings_page(page != nullptr ? page : "general");
                g_dbus_method_invocation_return_value(invocation, nullptr);
                return;
            }
            g_dbus_method_invocation_return_error(invocation, G_DBUS_ERROR,
                                                  G_DBUS_ERROR_UNKNOWN_METHOD,
                                                  "Método no soportado");
        },
        nullptr, nullptr, {nullptr}};
    g_dbus_connection_register_object(connection->gobj(), "/org/desktop/Dock",
                                      node->interfaces[0], &vtable, this, nullptr, &error);
    if (error != nullptr) {
        g_error_free(error);
    }
    g_dbus_node_info_unref(node);
}

} // namespace desktop::dock
