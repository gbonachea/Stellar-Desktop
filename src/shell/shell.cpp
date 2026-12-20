#include "shell.hpp"

#include "desktop/common/icons.hpp"
#include "desktop/common/log.hpp"
#include "desktop/common/paths.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"
#include "desktop/common/xdg.hpp"
#include "platform/x11/x11.hpp"
#include "services/applications/applications_service.hpp"

#include <gdk/gdk.h>
#include <gdkmm/display.h>
#include <gdkmm/general.h>
#include <giomm/appinfo.h>
#include <giomm/file.h>
#include <giomm/fileenumerator.h>
#include <giomm/fileinfo.h>
#include <giomm/volumemonitor.h>
#include <glibmm/fileutils.h>
#include <glibmm/main.h>
#include <glibmm/miscutils.h>
#include <gtk/gtk.h>
#include <gtkmm/checkbutton.h>
#include <gtkmm/clipboard.h>
#include <gtkmm/checkmenuitem.h>
#include <gtkmm/dialog.h>
#include <gtkmm/entry.h>
#include <gtkmm/filechooserdialog.h>
#include <gtkmm/filefilter.h>
#include <gtkmm/label.h>
#include <gtkmm/separatormenuitem.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <map>
#include <set>
#include <sstream>

namespace desktop::shell {

namespace {

struct ClipboardPayload {
    std::vector<std::string> uris;
};

void clipboard_get(GtkClipboard*, GtkSelectionData* data, guint info, gpointer user_data) {
    auto* payload = static_cast<ClipboardPayload*>(user_data);
    if (payload == nullptr) {
        return;
    }
    if (info == 0) {
        std::vector<char*> raw;
        raw.reserve(payload->uris.size() + 1);
        for (const std::string& uri : payload->uris) {
            raw.push_back(const_cast<char*>(uri.c_str()));
        }
        raw.push_back(nullptr);
        gtk_selection_data_set_uris(data, raw.data());
        return;
    }
    std::string text;
    for (const std::string& uri : payload->uris) {
        if (!text.empty()) {
            text += '\n';
        }
        text += uri;
    }
    gtk_selection_data_set_text(data, text.c_str(), -1);
}

void clipboard_clear(GtkClipboard*, gpointer user_data) {
    delete static_cast<ClipboardPayload*>(user_data);
}

std::string lower(std::string value) {
    std::transform(value.begin(), value.end(), value.begin(),
                   [](unsigned char c) { return static_cast<char>(std::tolower(c)); });
    return value;
}

std::string uri_for_path(const std::string& path) {
    try {
        return Gio::File::create_for_path(path)->get_uri();
    } catch (const Glib::Error&) {
        return {};
    }
}

std::string unique_destination(const std::string& directory, const std::string& name) {
    std::filesystem::path candidate = std::filesystem::path(directory) / name;
    std::error_code error;
    if (!std::filesystem::exists(candidate, error)) {
        return candidate.string();
    }
    const std::string stem = candidate.stem().string();
    const std::string extension = candidate.extension().string();
    for (int index = 1; index < 1000; ++index) {
        const std::string suffix = index == 1 ? " (copia)" : " (copia " + std::to_string(index) + ")";
        std::filesystem::path alternative =
            std::filesystem::path(directory) / (stem + suffix + extension);
        if (!std::filesystem::exists(alternative, error)) {
            return alternative.string();
        }
    }
    return (std::filesystem::path(directory) / name).string();
}

bool copy_recursive(const Glib::RefPtr<Gio::File>& source, const Glib::RefPtr<Gio::File>& target) {
    try {
        const Gio::FileType type = source->query_file_type(Gio::FILE_QUERY_INFO_NONE);
        if (type == Gio::FILE_TYPE_DIRECTORY) {
            target->make_directory();
            auto enumerator = source->enumerate_children("standard::name");
            while (auto info = enumerator->next_file()) {
                const std::string name = info->get_name();
                if (!copy_recursive(source->get_child(name), target->get_child(name))) {
                    return false;
                }
            }
            return true;
        }
        return source->copy(target, Gio::FILE_COPY_NONE);
    } catch (const Glib::Error& error) {
        log::warning("Copia fallida: " + std::string(error.what()));
        return false;
    }
}

std::map<std::string, std::string> settings_dict(const Settings& settings, const char* key) {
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

void set_settings_dict(Settings& settings, const char* key,
                       const std::map<std::string, std::string>& values) {
    GVariantBuilder builder;
    g_variant_builder_init(&builder, G_VARIANT_TYPE("a{ss}"));
    for (const auto& [name, value] : values) {
        g_variant_builder_add(&builder, "{ss}", name.c_str(), value.c_str());
    }
    GVariant* variant = g_variant_ref_sink(g_variant_builder_end(&builder));
    settings.gio()->set_value(key, Glib::VariantBase(variant, false));
}

std::string monitor_wallpaper(const Settings& settings, int monitor_index) {
    const std::string connector = x11::monitor_connector_name(monitor_index);
    if (!connector.empty()) {
        const auto map = settings_dict(settings, "wallpaper-per-monitor");
        const auto found = map.find(connector);
        if (found != map.end() && !found->second.empty() &&
            Glib::file_test(found->second, Glib::FILE_TEST_EXISTS)) {
            return found->second;
        }
    }
    const std::string configured = settings.str("wallpaper-path");
    if (!configured.empty() && Glib::file_test(configured, Glib::FILE_TEST_EXISTS)) {
        return configured;
    }
    return paths::default_wallpaper();
}

std::string file_type_label(Gio::FileType type) {
    switch (type) {
    case Gio::FILE_TYPE_DIRECTORY:
        return "Carpeta";
    case Gio::FILE_TYPE_REGULAR:
        return "Archivo";
    case Gio::FILE_TYPE_SYMBOLIC_LINK:
        return "Enlace simbólico";
    case Gio::FILE_TYPE_SPECIAL:
        return "Archivo especial";
    default:
        return "Desconocido";
    }
}

} // namespace

DesktopWindow::DesktopWindow(int monitor_index) : monitor_index_(monitor_index) {
    set_title("Stellar Desktop");
    set_decorated(false);
    set_type_hint(Gdk::WINDOW_TYPE_HINT_DESKTOP);
    set_skip_taskbar_hint(true);
    set_skip_pager_hint(true);
    set_accept_focus(true);
    // Sticky state is applied from on_map_surface(): GtkWindow::stick() is only
    // meaningful once the window exists on screen, and the WM re-sticks it after
    // every map/workspace change anyway.
    if (auto screen = get_screen()) {
        auto visual = screen->get_rgba_visual();
        if (visual) {
            gtk_widget_set_visual(GTK_WIDGET(gobj()), visual->gobj());
        }
    }
    ui::add_class(*this, "desktop-window");

    overlay_.add(wallpaper_);
    overlay_.add_overlay(icon_view_);
    overlay_.set_overlay_pass_through(icon_view_, false);
    add(overlay_);

    wallpaper_.signal_draw().connect(sigc::mem_fun(*this, &DesktopWindow::on_draw_wallpaper));
    wallpaper_.add_events(Gdk::BUTTON_PRESS_MASK);
    wallpaper_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type == GDK_BUTTON_PRESS && event->button == 3) {
            build_background_menu();
            return true;
        }
        return false;
    });

    icon_view_.set_halign(Gtk::ALIGN_FILL);
    icon_view_.set_valign(Gtk::ALIGN_FILL);
    icon_view_.set_margin_start(20);
    icon_view_.set_no_show_all(true);
    icon_view_.set_margin_end(20);
    icon_view_.set_margin_bottom(18);
    icon_view_.set_selection_mode(Gtk::SELECTION_MULTIPLE);
    icon_view_.set_activate_on_single_click(settings_.str("desktop-click-policy") == "single");
    icon_view_.set_item_width(settings_.integer("desktop-icon-size") + 48);
    icon_view_.set_spacing(settings_.integer("desktop-grid-spacing"));
    icon_view_.set_row_spacing(settings_.integer("desktop-grid-spacing"));
    icon_view_.set_column_spacing(settings_.integer("desktop-grid-spacing"));
    icon_view_.set_tooltip_column(1);
    ui::add_class(icon_view_, "desktop-icon-view");
    model_ = Gtk::ListStore::create(columns_);
    icon_view_.set_model(model_);
    icon_view_.set_pixbuf_column(columns_.pixbuf);
    icon_view_.set_text_column(columns_.name);
    icon_view_.set_tooltip_column(1);

    icon_view_.signal_item_activated().connect([this](const Gtk::TreeModel::Path& path) {
        auto iter = model_->get_iter(path);
        if (!iter) {
            return;
        }
        const Glib::ustring key = (*iter)[columns_.key];
        for (const auto& item : items_) {
            if (item.key == key) {
                open_item(item);
                return;
            }
        }
    });
    icon_view_.signal_button_press_event().connect([this](GdkEventButton* event) {
        if (event->type != GDK_BUTTON_PRESS) {
            return false;
        }
        Gtk::TreeModel::Path path;
        const bool has_item = icon_view_.get_item_at_pos(static_cast<int>(event->x),
                                                        static_cast<int>(event->y), path);
        if (event->button == 3) {
            if (has_item) {
                if (!icon_view_.path_is_selected(path)) {
                    icon_view_.unselect_all();
                    icon_view_.select_path(path);
                }
                build_item_menu(path);
            } else {
                icon_view_.unselect_all();
                build_background_menu();
            }
            return true;
        }
        return false;
    });

    icon_view_.signal_key_press_event().connect([this](GdkEventKey* event) -> bool {
        const bool control = (event->state & GDK_CONTROL_MASK) != 0;
        if (event->keyval == GDK_KEY_Delete && !control) {
            trash_selection();
            return true;
        }
        if (event->keyval == GDK_KEY_F2) {
            auto selection = selected_items();
            if (selection.size() == 1) {
                rename_item(selection.front());
            }
            return true;
        }
        if (control && (event->keyval == GDK_KEY_c || event->keyval == GDK_KEY_x)) {
            copy_selection(event->keyval == GDK_KEY_x);
            return true;
        }
        if (control && event->keyval == GDK_KEY_v) {
            paste_clipboard();
            return true;
        }
        if (event->keyval == GDK_KEY_Return) {
            auto selection = selected_items();
            if (selection.size() == 1) {
                open_item(selection.front());
            }
            return true;
        }
        return false;
    });

    icon_view_.drag_source_set({Gtk::TargetEntry("text/uri-list")}, Gdk::MODIFIER_MASK,
                               Gdk::ACTION_COPY | Gdk::ACTION_MOVE);
    icon_view_.signal_drag_data_get().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>&, Gtk::SelectionData& data, guint, guint) {
            const auto uris = selected_uris();
            std::vector<Glib::ustring> values(uris.begin(), uris.end());
            data.set_uris(values);
        });
    icon_view_.drag_dest_set({Gtk::TargetEntry("text/uri-list")}, Gtk::DEST_DEFAULT_ALL,
                             Gdk::ACTION_COPY | Gdk::ACTION_MOVE);
    icon_view_.signal_drag_data_received().connect(
        [this](const Glib::RefPtr<Gdk::DragContext>& context, int, int,
               const Gtk::SelectionData& data, guint, guint time) {
            const bool accepted = data.get_target() == "text/uri-list";
            if (accepted) {
                std::vector<std::string> uris;
                for (const auto& uri : data.get_uris()) {
                    uris.push_back(uri);
                }
                const bool move = context->get_suggested_action() == Gdk::ACTION_MOVE;
                handle_drop(uris, move);
            }
            context->drag_finish(accepted, false, time);
        });

    signal_map().connect(sigc::mem_fun(*this, &DesktopWindow::on_map_surface));

    settings_.signal_changed().connect([this](const Glib::ustring& key) {
        if (key == "wallpaper-path" || key == "wallpaper-mode" || key == "wallpaper-color" ||
            key == "wallpaper-per-monitor") {
            refresh_wallpaper();
            wallpaper_.queue_draw();
        } else if (key == "panel-height" || key == "panel-monitor") {
            update_icon_inset();
        } else if (key == "desktop-show-icons") {
            update_icon_visibility();
        } else if (key == "desktop-show-special") {
            reload_items();
        } else if (key == "desktop-icon-size" || key == "desktop-grid-spacing") {
            icon_view_.set_item_width(settings_.integer("desktop-icon-size") + 48);
            icon_view_.set_spacing(settings_.integer("desktop-grid-spacing"));
            icon_view_.set_row_spacing(settings_.integer("desktop-grid-spacing"));
            icon_view_.set_column_spacing(settings_.integer("desktop-grid-spacing"));
            reload_items();
        } else if (key == "desktop-sort") {
            apply_sort();
        } else if (key == "desktop-positions") {
            reload_items();
        } else if (key == "desktop-click-policy") {
            icon_view_.set_activate_on_single_click(settings_.str("desktop-click-policy") == "single");
        } else if (key == "theme" || key == "accent-color" || key == "font-family" ||
                   key == "font-size" || key == "icon-theme") {
            reload_items();
        }
    });

    auto monitor = Gio::VolumeMonitor::get();
    if (monitor) {
        monitor->signal_mount_added().connect([this](const Glib::RefPtr<Gio::Mount>&) { reload_items(); });
        monitor->signal_mount_removed().connect([this](const Glib::RefPtr<Gio::Mount>&) { reload_items(); });
    }
    trash_watch_ = Glib::signal_timeout().connect(
        [this]() {
            reload_items();
            return true;
        },
        8000);

    apply_geometry();
    refresh_wallpaper();
    reload_items();
    update_icon_visibility();
    show_all();
}

DesktopWindow::~DesktopWindow() {
    if (trash_watch_.connected()) {
        trash_watch_.disconnect();
    }
}

void DesktopWindow::on_map_surface() {
    gtk_window_stick(GTK_WINDOW(gobj()));
    if (auto window = get_window()) {
        x11::set_desktop_properties(*window.get());
    }
    apply_geometry();
}

void DesktopWindow::apply_geometry() {
    update_icon_inset();
    const geom::Rect rect = ui::monitor_rect(monitor_index_);
    if (rect.empty()) {
        return;
    }
    move(rect.x, rect.y);
    set_default_size(rect.width, rect.height);
    resize(rect.width, rect.height);
    if (auto window = get_window()) {
        x11::set_desktop_properties(*window.get());
    }
}

void DesktopWindow::update_icon_inset() {
    const auto display = Gdk::Display::get_default();
    int panel_monitor = settings_.integer("panel-monitor");
    if (!display || panel_monitor < 0 || panel_monitor >= display->get_n_monitors()) {
        panel_monitor = x11::primary_monitor_index();
    }
    const int panel_height = panel_monitor == monitor_index_ ? settings_.integer("panel-height") : 0;
    icon_view_.set_margin_top(panel_height + 18);
}

void DesktopWindow::refresh_wallpaper() {
    loaded_path_ = monitor_wallpaper(settings_, monitor_index_);
    loaded_mode_ = settings_.str("wallpaper-mode");
    loaded_color_ = settings_.str("wallpaper-color");
    pixbuf_.reset();
    if (loaded_mode_ == "solid") {
        return;
    }
    if (!loaded_path_.empty() && Glib::file_test(loaded_path_, Glib::FILE_TEST_EXISTS)) {
        try {
            pixbuf_ = Gdk::Pixbuf::create_from_file(loaded_path_);
        } catch (const Glib::Error& error) {
            log::warning("No se pudo cargar el fondo: " + std::string(error.what()));
        }
    }
}

bool DesktopWindow::on_draw_wallpaper(const Cairo::RefPtr<Cairo::Context>& cr) {
    const Gdk::RGBA color(loaded_color_.empty() ? "#292B40" : loaded_color_);
    cr->set_source_rgba(color.get_red(), color.get_green(), color.get_blue(), 1.0);
    cr->paint();
    if (!pixbuf_) {
        return false;
    }
    const int width = get_allocated_width();
    const int height = get_allocated_height();
    if (width <= 0 || height <= 0) {
        return false;
    }
    const int sw = pixbuf_->get_width();
    const int sh = pixbuf_->get_height();
    if (loaded_mode_ == "center") {
        Gdk::Cairo::set_source_pixbuf(cr, pixbuf_, (width - sw) / 2, (height - sh) / 2);
        cr->paint();
        return false;
    }
    if (loaded_mode_ == "tile") {
        for (int y = 0; y < height; y += sh) {
            for (int x = 0; x < width; x += sw) {
                Gdk::Cairo::set_source_pixbuf(cr, pixbuf_, x, y);
                cr->paint();
            }
        }
        return false;
    }
    const geom::Rect target{0, 0, width, height};
    const geom::Rect rect =
        loaded_mode_ == "fit" ? geom::contain(target, sw, sh) : geom::cover(target, sw, sh);
    const double sx = static_cast<double>(rect.width) / sw;
    const double sy = static_cast<double>(rect.height) / sh;
    cr->save();
    cr->rectangle(0, 0, width, height);
    cr->clip();
    cr->translate(rect.x, rect.y);
    cr->scale(sx, sy);
    Gdk::Cairo::set_source_pixbuf(cr, pixbuf_, 0, 0);
    cr->paint();
    cr->restore();
    return false;
}

void DesktopWindow::update_icon_visibility() {
    const bool visible = settings_.boolean("desktop-show-icons");
    icon_view_.set_visible(visible);
    set_accept_focus(visible);
    if (visible) {
        icon_view_.show_all();
    }
}

void DesktopWindow::collect_items() {
    items_.clear();
    const int size = settings_.integer("desktop-icon-size");
    const Palette& palette = Theme::current();

    auto add_special = [&](const std::string& uri, const std::string& icon,
                           const std::string& name) {
        Item item;
        item.uri = uri;
        item.key = uri;
        item.name = name;
        item.directory = true;
        auto pixbuf = Icons::symbolic(icon, size, palette.icon);
        if (pixbuf) {
            item.icon = pixbuf;
        }
        items_.push_back(std::move(item));
    };

    if (settings_.boolean("desktop-show-special")) {
        add_special("compute:///", "computer", "Este PC");
        const std::string home = Glib::get_home_dir();
        add_special(uri_for_path(home), "home", "Carpeta de usuario");
        add_special("trash:///", "trash-empty", "Papelera");
        items_.back().trash = true;
    }
}

std::pair<int, int> DesktopWindow::position_for(const std::string& key) const {
    const auto found = positions_.find(key);
    if (found != positions_.end()) {
        return found->second;
    }
    return {-1, -1};
}

void DesktopWindow::sort_items() {
    const std::string mode = settings_.str("desktop-sort");
    auto compare = [&](const Item& a, const Item& b) {
        if (mode == "modified") {
            if (a.modified != b.modified) {
                return a.modified > b.modified;
            }
        } else if (mode == "type") {
            if (a.directory != b.directory) {
                return a.directory;
            }
            if (a.type != b.type) {
                return a.type < b.type;
            }
        }
        return lower(a.name) < lower(b.name);
    };
    std::stable_sort(items_.begin(), items_.end(), compare);

    if (!positions_.empty()) {
        std::stable_sort(items_.begin(), items_.end(), [&](const Item& a, const Item& b) {
            const auto pa = position_for(a.key);
            const auto pb = position_for(b.key);
            const bool ha = pa.first >= 0;
            const bool hb = pb.first >= 0;
            if (ha != hb) {
                return ha;
            }
            if (ha && hb) {
                if (pa.second != pb.second) {
                    return pa.second < pb.second;
                }
                return pa.first < pb.first;
            }
            return false;
        });
    }
}

void DesktopWindow::populate_model() {
    model_->clear();
    for (const auto& item : items_) {
        auto row = *model_->append();
        row[columns_.pixbuf] = item.icon;
        row[columns_.name] = item.name;
        row[columns_.key] = item.key;
    }
}

void DesktopWindow::reload_items() {
    positions_.clear();
    Glib::VariantBase value;
    settings_.gio()->get_value("desktop-positions", value);
    if (value) {
        GVariantIter* iterator = g_variant_iter_new(value.gobj());
        const char* name = nullptr;
        const char* entry = nullptr;
        while (g_variant_iter_next(iterator, "{&s&s}", &name, &entry)) {
            if (name == nullptr || entry == nullptr) {
                continue;
            }
            int column = 0;
            int row = 0;
            if (std::sscanf(entry, "%d,%d", &column, &row) == 2) {
                positions_[name] = {column, row};
            }
        }
        g_variant_iter_free(iterator);
    }
    collect_items();
    sort_items();
    populate_model();
}

void DesktopWindow::apply_sort() {
    save_positions();
    sort_items();
    populate_model();
}

void DesktopWindow::align_icons() {
    const int height = std::max(1, get_allocated_height() - 36);
    const int cell = settings_.integer("desktop-icon-size") + 48 +
                     settings_.integer("desktop-grid-spacing");
    const int rows = std::max(1, height / std::max(1, cell));
    std::map<std::string, std::pair<int, int>> aligned;
    int index = 0;
    for (const auto& item : items_) {
        aligned[item.key] = {index / rows, index % rows};
        ++index;
    }
    positions_ = aligned;
    save_positions();
    sort_items();
    populate_model();
}

void DesktopWindow::save_positions() {
    if (items_.empty() && positions_.empty()) {
        return;
    }
    std::map<std::string, std::string> encoded;
    for (const auto& [key, position] : positions_) {
        encoded[key] = std::to_string(position.first) + "," + std::to_string(position.second);
    }
    // Persist the current visual ordering as the default grid when no explicit
    // positions have been assigned yet.
    int column = 0;
    int row = 0;
    int index = 0;
    const int height = std::max(1, get_allocated_height() - 36);
    const int cell = settings_.integer("desktop-icon-size") + 48 +
                     settings_.integer("desktop-grid-spacing");
    const int rows = std::max(1, height / std::max(1, cell));
    for (const auto& item : items_) {
        if (encoded.find(item.key) == encoded.end()) {
            column = index / rows;
            row = index % rows;
            encoded[item.key] = std::to_string(column) + "," + std::to_string(row);
        }
        ++index;
    }
    set_settings_dict(settings_, "desktop-positions", encoded);
}

std::vector<DesktopWindow::Item> DesktopWindow::selected_items() const {
    std::vector<Item> selection;
    for (const auto& path : icon_view_.get_selected_items()) {
        auto iter = model_->get_iter(path);
        if (!iter) {
            continue;
        }
        const Glib::ustring key = (*iter)[columns_.key];
        for (const auto& item : items_) {
            if (item.key == key) {
                selection.push_back(item);
                break;
            }
        }
    }
    return selection;
}

std::vector<std::string> DesktopWindow::selected_uris() const {
    std::vector<std::string> uris;
    for (const auto& item : selected_items()) {
        if (!item.uri.empty()) {
            uris.push_back(item.uri);
        }
    }
    return uris;
}

void DesktopWindow::open_item(const Item& item) {
    if (item.uri.empty()) {
        return;
    }
    if (item.uri == "compute:///") {
        GFile* target = g_file_new_for_uri(item.uri.c_str());
        GFileInfo* info = g_file_query_info(target, G_FILE_ATTRIBUTE_STANDARD_TYPE,
                                            G_FILE_QUERY_INFO_NONE, nullptr, nullptr);
        const bool available = info != nullptr;
        if (info) g_object_unref(info);
        g_object_unref(target);
        if ((available && applications::open_file_manager_uri(item.uri)) ||
            applications::open_file_manager_uri("file:///")) return;
    } else if (applications::open_file_manager_uri(item.uri)) {
        return;
    }
    {
        ui::alert(this, "Escritorio", "No se pudo abrir «" + item.name + "».");
    }
}

void DesktopWindow::build_background_menu() {
    auto* menu = ui::menu();
    const Palette& palette = Theme::current();
    Gtk::MenuItem* terminal =
        ui::menu_icon_item("settings", "Abrir terminal aquí", palette.icon);
    terminal->signal_activate().connect([this]() { open_terminal_here(); });
    menu->append(*terminal);

    Gtk::MenuItem* folder = ui::menu_icon_item("add", "Nueva carpeta", palette.icon);
    folder->signal_activate().connect([this]() { create_folder(); });
    menu->append(*folder);

    Gtk::MenuItem* paste = ui::menu_icon_item("defaults", "Pegar", palette.icon);
    auto clipboard = Gtk::Clipboard::get(GDK_SELECTION_CLIPBOARD);
    paste->set_sensitive(clipboard &&
                         (clipboard->wait_is_uris_available() || clipboard->wait_is_text_available()));
    paste->signal_activate().connect([this]() { paste_clipboard(); });
    menu->append(*paste);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::CheckMenuItem* icons =
        Gtk::manage(new Gtk::CheckMenuItem("Mostrar iconos del escritorio"));
    icons->set_active(settings_.boolean("desktop-show-icons"));
    icons->signal_toggled().connect([this, icons]() {
        settings_.set_bool("desktop-show-icons", icons->get_active());
    });
    menu->append(*icons);

    Gtk::MenuItem* sort = ui::menu_icon_item("defaults", "Ordenar iconos", palette.icon);
    auto* sort_menu = ui::menu();
    const std::vector<std::pair<std::string, std::string>> sort_options = {
        {"name", "Por nombre"}, {"modified", "Por fecha"}, {"type", "Por tipo"}};
    for (const auto& [value, label] : sort_options) {
        Gtk::CheckMenuItem* option = Gtk::manage(new Gtk::CheckMenuItem(label));
        option->set_active(settings_.str("desktop-sort") == value);
        option->signal_toggled().connect([this, option, value]() {
            if (option->get_active()) {
                settings_.set_str("desktop-sort", value);
            }
        });
        sort_menu->append(*option);
    }
    Gtk::MenuItem* align = ui::menu_icon_item("workspaces", "Alinear en cuadrícula", palette.icon);
    align->signal_activate().connect([this]() { align_icons(); });
    sort_menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    sort_menu->append(*align);
    sort_menu->show_all();
    sort->set_submenu(*sort_menu);
    menu->append(*sort);

    Gtk::MenuItem* alignment =
        ui::menu_icon_item("workspaces", "Alinear en cuadrícula", palette.icon);
    alignment->signal_activate().connect([this]() { align_icons(); });
    menu->append(*alignment);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::MenuItem* wallpaper =
        ui::menu_icon_item("appearance", "Cambiar fondo", palette.icon);
    wallpaper->signal_activate().connect([this]() { choose_wallpaper(); });
    menu->append(*wallpaper);

    Gtk::MenuItem* mode = ui::menu_icon_item("display", "Ajuste del fondo", palette.icon);
    auto* mode_menu = ui::menu();
    const std::vector<std::pair<std::string, std::string>> modes = {
        {"zoom", "Rellenar"}, {"fit", "Ajustar"}, {"center", "Centrar"},
        {"tile", "Mosaico"}, {"solid", "Color sólido"}};
    for (const auto& [value, label] : modes) {
        Gtk::CheckMenuItem* option = Gtk::manage(new Gtk::CheckMenuItem(label));
        option->set_active(settings_.str("wallpaper-mode") == value);
        option->signal_toggled().connect([this, option, value]() {
            if (option->get_active()) {
                set_wallpaper_mode(value);
            }
        });
        mode_menu->append(*option);
    }
    mode_menu->show_all();
    mode->set_submenu(*mode_menu);
    menu->append(*mode);

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::MenuItem* display =
        ui::menu_icon_item("display", "Configuración de pantalla", palette.icon);
    display->signal_activate().connect([this]() { open_settings("display"); });
    menu->append(*display);

    Gtk::MenuItem* desktop =
        ui::menu_icon_item("settings", "Configuración del escritorio", palette.icon);
    desktop->signal_activate().connect([this]() { open_settings("desktop"); });
    menu->append(*desktop);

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
    menu->popup_at_pointer(nullptr);
}

void DesktopWindow::build_item_menu(const Gtk::TreeModel::Path& path) {
    auto iter = model_->get_iter(path);
    if (!iter) {
        return;
    }
    const Glib::ustring key = (*iter)[columns_.key];
    const Item* found = nullptr;
    for (const auto& item : items_) {
        if (item.key == key) {
            found = &item;
            break;
        }
    }
    if (found == nullptr) {
        return;
    }
    const Item item = *found;
    const Palette& palette = Theme::current();
    auto* menu = ui::menu();

    Gtk::MenuItem* open = ui::menu_icon_item("launcher", item.directory ? "Abrir carpeta" : "Abrir",
                                             palette.icon);
    open->signal_activate().connect([this, item]() { open_item(item); });
    menu->append(*open);

    if (!item.path.empty()) {
        Gtk::MenuItem* rename = ui::menu_icon_item("defaults", "Renombrar", palette.icon);
        rename->signal_activate().connect([this, item]() { rename_item(item); });
        menu->append(*rename);
    }

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::MenuItem* copy = ui::menu_icon_item("documents", "Copiar", palette.icon);
    copy->signal_activate().connect([this]() { copy_selection(false); });
    menu->append(*copy);
    Gtk::MenuItem* cut = ui::menu_icon_item("remove", "Cortar", palette.icon);
    cut->signal_activate().connect([this]() { copy_selection(true); });
    menu->append(*cut);

    if (!item.directory && !item.path.empty()) {
        Gtk::MenuItem* trash = ui::menu_icon_item("trash-full", "Mover a la papelera",
                                                  palette.icon);
        trash->signal_activate().connect([this, item]() {
            try {
                auto file = Gio::File::create_for_path(item.path);
                if (file && file->trash()) {
                    reload_items();
                }
            } catch (const Glib::Error& error) {
                ui::alert(this, "Papelera", "No se pudo mover a la papelera: " +
                                                std::string(error.what()));
            }
        });
        menu->append(*trash);
    }

    menu->append(*Gtk::manage(new Gtk::SeparatorMenuItem()));
    Gtk::MenuItem* properties = ui::menu_icon_item("info", "Propiedades", palette.icon);
    properties->signal_activate().connect([this, item]() { show_properties(item); });
    menu->append(*properties);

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
    menu->popup_at_pointer(nullptr);
}

void DesktopWindow::open_terminal_here() {
    const std::string desktop_id = applications::terminal_desktop_id();
    auto app = xdg::find_by_id(desktop_id);
    if (app) {
        xdg::launch_in_directory(
            xdg::AppEntry{app, desktop_id, app->get_name(), "", "", "", "", {}, {}},
            paths::user_desktop_dir());
        return;
    }
    ui::alert(this, "Terminal",
              "No se detectó un emulador de terminal compatible instalado.");
}

void DesktopWindow::create_folder() {
    const std::filesystem::path desktop = paths::user_desktop_dir();
    std::error_code error;
    std::filesystem::create_directories(desktop, error);
    std::filesystem::path candidate = desktop / "Nueva carpeta";
    int suffix = 1;
    while (std::filesystem::exists(candidate, error)) {
        candidate = desktop / ("Nueva carpeta " + std::to_string(++suffix));
    }
    std::filesystem::create_directory(candidate, error);
    if (error) {
        ui::alert(this, "Escritorio", "No se pudo crear la carpeta: " + error.message());
        return;
    }
    reload_items();
}

void DesktopWindow::copy_selection(bool cut) {
    auto uris = selected_uris();
    if (uris.empty()) {
        return;
    }
    cut_uris_ = cut ? uris : std::vector<std::string>();
    cut_active_ = cut;
    GtkTargetEntry targets[] = {
        {const_cast<gchar*>("text/uri-list"), 0, 0},
        {const_cast<gchar*>("UTF8_STRING"), 0, 1},
        {const_cast<gchar*>("text/plain;charset=utf-8"), 0, 1},
    };
    auto clipboard = Gtk::Clipboard::get(GDK_SELECTION_CLIPBOARD);
    auto* payload = new ClipboardPayload{uris};
    gtk_clipboard_set_with_data(clipboard->gobj(), targets, 3, &clipboard_get, &clipboard_clear,
                                payload);
    gtk_clipboard_set_can_store(clipboard->gobj(), nullptr, 0);
}

void DesktopWindow::paste_clipboard() {
    auto clipboard = Gtk::Clipboard::get(GDK_SELECTION_CLIPBOARD);
    if (!clipboard) {
        return;
    }
    std::vector<std::string> uris;
    if (clipboard->wait_is_uris_available()) {
        for (const auto& uri : clipboard->wait_for_uris()) {
            uris.push_back(uri);
        }
    } else if (clipboard->wait_is_text_available()) {
        std::string text = clipboard->wait_for_text();
        std::string line;
        for (std::istringstream stream(text); std::getline(stream, line);) {
            if (line.empty()) {
                continue;
            }
            if (line.rfind("file:", 0) == 0) {
                uris.push_back(line);
            } else if (line.rfind("/", 0) == 0) {
                uris.push_back(uri_for_path(line));
            }
        }
    }
    if (uris.empty()) {
        return;
    }
    const bool move = cut_active_ && uris == cut_uris_;
    handle_drop(uris, move);
    if (move) {
        cut_active_ = false;
        cut_uris_.clear();
    }
}

void DesktopWindow::handle_drop(const std::vector<std::string>& uris, bool move) {
    const std::string desktop = paths::user_desktop_dir();
    std::error_code error;
    std::filesystem::create_directories(desktop, error);
    int failures = 0;
    for (const std::string& uri : uris) {
        if (uri.empty() || uri.rfind("trash:", 0) == 0 || uri.rfind("computer:", 0) == 0) {
            continue;
        }
        try {
            auto source = Gio::File::create_for_uri(uri);
            const std::string name = source->get_basename();
            if (name.empty()) {
                continue;
            }
            const std::string destination_path = unique_destination(desktop, name);
            auto destination = Gio::File::create_for_path(destination_path);
            bool ok = false;
            if (move) {
                ok = source->move(destination, Gio::FILE_COPY_NONE);
            } else {
                ok = copy_recursive(source, destination);
            }
            if (!ok) {
                ++failures;
            }
        } catch (const Glib::Error& exception) {
            log::warning("Operación de escritorio fallida: " + std::string(exception.what()));
            ++failures;
        }
    }
    reload_items();
    if (failures > 0) {
        ui::alert(this, "Escritorio", std::to_string(failures) +
                                        " elemento(s) no se pudieron procesar.");
    }
}

void DesktopWindow::rename_item(const Item& item) {
    if (item.path.empty()) {
        return;
    }
    Gtk::Dialog dialog("Renombrar", *this, true);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Renombrar", Gtk::RESPONSE_OK);
    auto* entry = Gtk::manage(new Gtk::Entry());
    entry->set_text(item.name);
    entry->select_region(0, entry->get_text_length());
    dialog.get_content_area()->pack_start(*entry, Gtk::PACK_SHRINK);
    dialog.get_content_area()->set_spacing(8);
    dialog.get_content_area()->set_border_width(12);
    dialog.show_all();
    if (dialog.run() == Gtk::RESPONSE_OK) {
        try {
            auto file = Gio::File::create_for_path(item.path);
            file->set_display_name(entry->get_text());
            reload_items();
        } catch (const Glib::Error& error) {
            ui::alert(this, "Renombrar", "No se pudo renombrar: " + std::string(error.what()));
        }
    }
}

void DesktopWindow::trash_selection() {
    int failures = 0;
    for (const auto& item : selected_items()) {
        if (item.path.empty() || item.trash) {
            continue;
        }
        try {
            auto file = Gio::File::create_for_path(item.path);
            if (!file->trash()) {
                ++failures;
            }
        } catch (const Glib::Error& error) {
            log::warning("No se pudo mover a la papelera: " + std::string(error.what()));
            ++failures;
        }
    }
    reload_items();
    if (failures > 0) {
        ui::alert(this, "Papelera", std::to_string(failures) +
                                        " elemento(s) no se pudieron mover a la papelera.");
    }
}

void DesktopWindow::show_properties(const Item& item) {
    Gtk::Dialog dialog("Propiedades", *this, true);
    dialog.add_button("Cerrar", Gtk::RESPONSE_CLOSE);
    auto* box = dialog.get_content_area();
    box->set_spacing(8);
    box->set_border_width(16);
    box->pack_start(*ui::label(item.name, "heading-text"), Gtk::PACK_SHRINK);
    std::string type = item.directory ? "Carpeta" : "Archivo";
    std::string size;
    std::string modified;
    if (!item.path.empty()) {
        try {
            auto file = Gio::File::create_for_path(item.path);
            auto info = file->query_info("standard::*,time::*");
            type = file_type_label(info->get_file_type());
            size = g_format_size_full(static_cast<guint64>(info->get_size()),
                                      G_FORMAT_SIZE_IEC_UNITS);
            const guint64 modified_seconds = info->get_attribute_uint64("time::modified");
            if (modified_seconds > 0) {
                GDateTime* date = g_date_time_new_from_unix_local(
                    static_cast<gint64>(modified_seconds));
                if (date != nullptr) {
                    char* formatted = g_date_time_format(date, "%d/%m/%Y %H:%M");
                    modified = formatted != nullptr ? formatted : std::string();
                    g_free(formatted);
                    g_date_time_unref(date);
                }
            }
        } catch (const Glib::Error& error) {
            type = "No disponible (" + std::string(error.what()) + ")";
        }
    }
    auto add_row = [&](const std::string& key, const std::string& value) {
        auto* row = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 12));
        auto* key_label = ui::label(key, "secondary-text");
        key_label->set_size_request(120, -1);
        row->pack_start(*key_label, Gtk::PACK_SHRINK);
        row->pack_start(*ui::label(value, "body-text"), Gtk::PACK_EXPAND_WIDGET);
        box->pack_start(*row, Gtk::PACK_SHRINK);
    };
    add_row("Tipo", type);
    if (!size.empty()) {
        add_row("Tamaño", size);
    }
    if (!modified.empty()) {
        add_row("Modificado", modified);
    }
    if (!item.uri.empty()) {
        add_row("Ubicación", item.uri);
    }
    dialog.show_all();
    dialog.run();
}

void DesktopWindow::open_settings(const std::string& page) {
    GError* error = nullptr;
    GDBusConnection* bus = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
    if (bus == nullptr) {
        if (error != nullptr) {
            g_error_free(error);
        }
        const char* bin = g_find_program_in_path("stellar-settings");
        std::vector<std::string> argv = {bin ? bin : "stellar-settings", "--page", page};
        ui::spawn(argv, {});
        return;
    }
    g_dbus_connection_call(bus, "org.desktop.Settings", "/org/desktop/Settings",
                           "org.desktop.Settings", "Activate",
                           g_variant_new("(s)", page.c_str()), nullptr, G_DBUS_CALL_FLAGS_NONE,
                           5000, nullptr,
                           [](GObject* source, GAsyncResult* result, gpointer data) {
                               std::unique_ptr<std::string> page_ptr(
                                   static_cast<std::string*>(data));
                               GError* call_error = nullptr;
                               GVariant* reply = g_dbus_connection_call_finish(
                                   G_DBUS_CONNECTION(source), result, &call_error);
                               if (reply != nullptr) {
                                   g_variant_unref(reply);
                               }
                               if (call_error != nullptr) {
                                   g_error_free(call_error);
                                   const char* bin = g_find_program_in_path("stellar-settings");
                                   std::vector<std::string> argv = {
                                       bin ? bin : "stellar-settings", "--page", *page_ptr};
                                   ui::spawn(argv, {});
                               }
                           },
                           new std::string(page));
    g_object_unref(bus);
}

void DesktopWindow::choose_wallpaper() {
    Gtk::FileChooserDialog dialog(*this, "Cambiar fondo", Gtk::FILE_CHOOSER_ACTION_OPEN);
    dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
    dialog.add_button("Aplicar", Gtk::RESPONSE_ACCEPT);
    auto filter = Gtk::FileFilter::create();
    filter->set_name("Imágenes");
    filter->add_pixbuf_formats();
    dialog.add_filter(filter);
    auto* only_monitor = Gtk::manage(new Gtk::CheckButton("Aplicar solo a este monitor"));
    dialog.set_extra_widget(*only_monitor);
    if (dialog.run() == Gtk::RESPONSE_ACCEPT) {
        const std::string path = dialog.get_filename();
        if (path.empty()) {
            return;
        }
        if (only_monitor->get_active()) {
            const std::string connector = x11::monitor_connector_name(monitor_index_);
            if (!connector.empty()) {
                auto map = settings_dict(settings_, "wallpaper-per-monitor");
                map[connector] = path;
                set_settings_dict(settings_, "wallpaper-per-monitor", map);
                refresh_wallpaper();
                wallpaper_.queue_draw();
                return;
            }
        }
        auto map = settings_dict(settings_, "wallpaper-per-monitor");
        const std::string connector = x11::monitor_connector_name(monitor_index_);
        if (!connector.empty() && map.erase(connector) > 0) {
            set_settings_dict(settings_, "wallpaper-per-monitor", map);
        }
        settings_.set_str("wallpaper-path", path);
    }
}

void DesktopWindow::set_wallpaper_mode(const std::string& mode) {
    settings_.set_str("wallpaper-mode", mode);
}

DesktopShell::DesktopShell() {
    rebuild();
    if (auto display = Gdk::Display::get_default()) {
        display->signal_monitor_added().connect(
            [this](const Glib::RefPtr<Gdk::Monitor>&) { rebuild(); });
        display->signal_monitor_removed().connect(
            [this](const Glib::RefPtr<Gdk::Monitor>&) { rebuild(); });
    }
}

DesktopShell::~DesktopShell() = default;

void DesktopShell::rebuild() {
    windows_.clear();
    auto display = Gdk::Display::get_default();
    if (!display) {
        return;
    }
    const int count = std::max(1, display->get_n_monitors());
    for (int index = 0; index < count; ++index) {
        windows_.push_back(std::make_unique<DesktopWindow>(index));
    }
    present();
}

void DesktopShell::present() {
    for (auto& window : windows_) {
        window->show_all();
        window->present();
    }
}

} // namespace desktop::shell
