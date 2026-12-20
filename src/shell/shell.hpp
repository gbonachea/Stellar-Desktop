#pragma once

#include <gdkmm/pixbuf.h>
#include <giomm/mount.h>
#include <glibmm/refptr.h>
#include <gtkmm/drawingarea.h>
#include <gtkmm/iconview.h>
#include <gtkmm/liststore.h>
#include <gtkmm/overlay.h>
#include <gtkmm/window.h>

#include <map>
#include <memory>
#include <string>
#include <utility>
#include <vector>

#include "desktop/common/settings.hpp"

namespace desktop::shell {

/// One full-screen desktop surface per monitor: wallpaper, optional file icons
/// and the desktop context menu.
class DesktopWindow : public Gtk::Window {
public:
    explicit DesktopWindow(int monitor_index);
    ~DesktopWindow() override;

    int monitor_index() const { return monitor_index_; }
    void apply_geometry();
    void refresh_wallpaper();
    void reload_items();

private:
    struct Item {
        std::string uri;
        std::string path;
        std::string key;
        std::string name;
        std::string type;
        Glib::RefPtr<Gdk::Pixbuf> icon;
        double modified{0.0};
        bool directory{false};
        bool trash{false};
    };

    class Columns : public Gtk::TreeModel::ColumnRecord {
    public:
        Columns() {
            add(pixbuf);
            add(name);
            add(key);
        }
        Gtk::TreeModelColumn<Glib::RefPtr<Gdk::Pixbuf>> pixbuf;
        Gtk::TreeModelColumn<Glib::ustring> name;
        Gtk::TreeModelColumn<Glib::ustring> key;
    };

    bool on_draw_wallpaper(const Cairo::RefPtr<Cairo::Context>& context);
    void on_map_surface();
    void build_background_menu();
    void build_item_menu(const Gtk::TreeModel::Path& path);
    void open_item(const Item& item);
    void open_terminal_here();
    void create_folder();

    void collect_items();
    void sort_items();
    void populate_model();
    void update_icon_visibility();
    void update_icon_inset();
    void align_icons();
    void apply_sort();
    void save_positions();
    std::pair<int, int> position_for(const std::string& key) const;

    void copy_selection(bool cut);
    void paste_clipboard();
    void rename_item(const Item& item);
    void trash_selection();
    void show_properties(const Item& item);
    void copy_or_move_uris(const std::vector<std::string>& uris, bool move);
    void handle_drop(const std::vector<std::string>& uris, bool move);

    std::vector<Item> selected_items() const;
    std::vector<std::string> selected_uris() const;

    void open_settings(const std::string& page);
    void choose_wallpaper();
    void set_wallpaper_mode(const std::string& mode);

    int monitor_index_{0};
    Settings settings_;
    Gtk::Overlay overlay_;
    Gtk::DrawingArea wallpaper_;
    Gtk::IconView icon_view_;
    Columns columns_;
    Glib::RefPtr<Gtk::ListStore> model_;
    std::vector<Item> items_;
    std::map<std::string, std::pair<int, int>> positions_;

    Glib::RefPtr<Gdk::Pixbuf> pixbuf_;
    std::string loaded_path_;
    std::string loaded_mode_;
    std::string loaded_color_;

    std::vector<std::string> cut_uris_;
    bool cut_active_{false};
    sigc::connection trash_watch_;
};

/// Owns one DesktopWindow per connected monitor and keeps them in sync with
/// monitor hotplug events and wallpaper settings.
class DesktopShell {
public:
    DesktopShell();
    ~DesktopShell();

    void present();

private:
    void rebuild();

    Settings settings_;
    std::vector<std::unique_ptr<DesktopWindow>> windows_;
};

} // namespace desktop::shell
