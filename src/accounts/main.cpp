#include "desktop/common/paths.hpp"
#include "desktop/common/settings.hpp"
#include "desktop/common/theme.hpp"
#include "desktop/common/ui.hpp"

#include <gtkmm.h>
#include <crypt.h>
#include <unistd.h>

#include <algorithm>
#include <cstring>
#include <functional>
#include <memory>
#include <stdexcept>

namespace {

constexpr auto service = "org.freedesktop.Accounts";
constexpr auto manager = "/org/freedesktop/Accounts";
constexpr auto user_interface = "org.freedesktop.Accounts.User";

using Variant = std::shared_ptr<GVariant>;
Variant args(GVariant* value) {
    return {g_variant_ref_sink(value), g_variant_unref};
}

std::runtime_error bus_error(GError* error) {
    std::string message = error ? error->message : "Operación no disponible";
    g_clear_error(&error);
    return std::runtime_error(message);
}

Variant call(GDBusConnection* bus, const std::string& path, const char* interface,
             const std::string& method, GVariant* parameters, bool interactive = false) {
    GError* error = nullptr;
    auto* reply = g_dbus_connection_call_sync(bus, service, path.c_str(), interface, method.c_str(),
        parameters, nullptr, interactive ? G_DBUS_CALL_FLAGS_ALLOW_INTERACTIVE_AUTHORIZATION
                                         : G_DBUS_CALL_FLAGS_NONE,
        interactive ? G_MAXINT : 10000, nullptr, &error);
    if (!reply) throw bus_error(error);
    return {reply, g_variant_unref};
}

struct Account {
    std::string path, login, name;
    guint64 uid;
    bool admin, locked;
};

std::vector<Account> list_accounts(GDBusConnection* bus) {
    auto reply = call(bus, manager, service, "ListCachedUsers", nullptr);
    Variant paths(g_variant_get_child_value(reply.get(), 0), g_variant_unref);
    std::vector<Account> result;
    GVariantIter iter;
    g_variant_iter_init(&iter, paths.get());
    const char* path;
    while (g_variant_iter_next(&iter, "&o", &path)) {
        auto props = call(bus, path, "org.freedesktop.DBus.Properties", "GetAll",
                          g_variant_new("(s)", user_interface));
        Variant dict(g_variant_get_child_value(props.get(), 0), g_variant_unref);
        gboolean system = TRUE, local = FALSE, locked = TRUE;
        guint64 uid = 0;
        gint role = 0;
        const char *login = "", *name = "";
        g_variant_lookup(dict.get(), "SystemAccount", "b", &system);
        g_variant_lookup(dict.get(), "LocalAccount", "b", &local);
        g_variant_lookup(dict.get(), "Uid", "t", &uid);
        if (system || !local || !uid) continue;
        g_variant_lookup(dict.get(), "AccountType", "i", &role);
        g_variant_lookup(dict.get(), "UserName", "&s", &login);
        g_variant_lookup(dict.get(), "RealName", "&s", &name);
        g_variant_lookup(dict.get(), "Locked", "b", &locked);
        result.push_back({path, login, name, uid, role == 1, locked != FALSE});
    }
    std::sort(result.begin(), result.end(), [](const Account& a, const Account& b) {
        return a.login < b.login;
    });
    return result;
}

bool protected_account(const Account& account, const std::vector<Account>& accounts) {
    return account.uid == getuid() || (account.admin &&
        std::none_of(accounts.begin(), accounts.end(), [&](const Account& other) {
            return other.uid != account.uid && other.admin && !other.locked;
        }));
}

using Operation = std::function<void(GDBusConnection*)>;
struct Job {
    Operation operation;
    std::vector<Account> accounts;
    std::string error;
    bool wrote = false;
    std::function<void(const Job&)> finished;
};

class AccountsWindow : public Gtk::Window {
public:
    AccountsWindow() {
        set_title("Cuentas de usuario");
        set_icon_name("system-users");
        set_default_size(760, 460);
        root_.set_border_width(20);
        add(root_);
        auto* header = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 8));
        root_.pack_start(*header, false, false);
        header->pack_start(*desktop::ui::label("Cuentas de usuario", "settings-title"), true, true);
        header->pack_start(reload_, false, false);
        root_.pack_start(body_, true, true);
        auto* left = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 8));
        left->set_size_request(250, -1);
        left->pack_start(*desktop::ui::label("Elegir una cuenta para cambiarla", "settings-row-description"), false, false);
        auto* list = Gtk::manage(new Gtk::ScrolledWindow());
        list->set_policy(Gtk::POLICY_NEVER, Gtk::POLICY_AUTOMATIC);
        users_.set_selection_mode(Gtk::SELECTION_SINGLE);
        users_.get_style_context()->add_class("settings-sidebar");
        list->add(users_);
        left->pack_start(*list, true, true);
        left->pack_start(create_, false, false);
        body_.pack_start(*left, false, false);
        body_.pack_start(pages_, true, true);
        auto* welcome = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 10));
        welcome->set_valign(Gtk::ALIGN_CENTER);
        welcome->set_halign(Gtk::ALIGN_CENTER);
        welcome->pack_start(*avatar("system-users", 52), false, false);
        welcome->pack_start(*desktop::ui::label("Selecciona una cuenta", "settings-section-title"), false, false);
        pages_.add(*welcome, "choose");
        auto* profile = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 12));
        profile->get_style_context()->add_class("settings-card");
        pages_.add(*profile, "profile");
        auto* identity = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 14));
        auto* labels = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 3));
        identity->pack_start(*avatar("avatar-default", 56), false, false);
        title_.get_style_context()->add_class("settings-title");
        title_.set_ellipsize(Pango::ELLIPSIZE_END);
        details_.set_line_wrap(true);
        details_.get_style_context()->add_class("settings-subtitle");
        labels->pack_start(title_, false, false);
        labels->pack_start(details_, false, false);
        identity->pack_start(*labels, true, true);
        profile->pack_start(*identity, false, false);
        profile->pack_start(*Gtk::manage(new Gtk::Separator()), false, false);
        heading_.get_style_context()->add_class("settings-section-title");
        heading_.set_halign(Gtk::ALIGN_START);
        profile->pack_start(heading_, false, false);
        for (auto* button : {&rename_, &password_, &role_, &remove_}) {
            button->set_halign(Gtk::ALIGN_START);
            button->set_relief(Gtk::RELIEF_NONE);
            profile->pack_start(*button, false, false);
        }
        remove_.get_style_context()->add_class("danger-button");
        root_.pack_start(message_, false, false);
        message_.set_line_wrap(true);
        message_.set_selectable(true);
        users_.signal_row_selected().connect([this](Gtk::ListBoxRow*) { update(); });
        reload_.signal_clicked().connect([this] { run(); });
        create_.signal_clicked().connect([this] { edit(true); });
        rename_.signal_clicked().connect([this] { edit(false); });
        password_.signal_clicked().connect([this] { change_password(); });
        role_.signal_clicked().connect([this] { change_role_or_remove(false); });
        remove_.signal_clicked().connect([this] { change_role_or_remove(true); });
        signal_delete_event().connect([this](GdkEventAny*) { return busy_; }, false);
        show_all_children();
        run();
    }

private:
    static Gtk::Image* avatar(const char* icon, int size) {
        auto* image = Gtk::manage(new Gtk::Image());
        image->set_from_icon_name(icon, Gtk::ICON_SIZE_DIALOG);
        image->set_pixel_size(size);
        return image;
    }

    int selected_index() const {
        const auto* row = users_.get_selected_row();
        return row ? row->get_index() : -1;
    }

    void populate(const std::vector<Account>& accounts) {
        const int index = selected_index();
        const std::string previous = index >= 0 && index < static_cast<int>(accounts_.size()) ? accounts_.at(index).path : "";
        for (auto* row : users_.get_children()) users_.remove(*row);
        accounts_ = accounts;
        for (const auto& a : accounts_) {
            auto* row = Gtk::manage(new Gtk::ListBoxRow());
            auto* card = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_HORIZONTAL, 10));
            card->set_margin_top(6);
            card->set_margin_bottom(6);
            card->set_margin_start(4);
            card->set_margin_end(4);
            card->pack_start(*avatar("avatar-default", 32), false, false);
            auto* text = Gtk::manage(new Gtk::Box(Gtk::ORIENTATION_VERTICAL, 2));
            auto* name = desktop::ui::label(a.name.empty() ? a.login : a.name, "settings-row-label");
            name->set_max_width_chars(20);
            text->pack_start(*name, false, false);
            auto* type = desktop::ui::label(std::string(a.admin ? "Administrador" : "Estándar") +
                                                (a.uid == getuid() ? " · Tu cuenta" : ""),
                                            "settings-subtitle");
            type->set_max_width_chars(20);
            text->pack_start(*type, false, false);
            card->pack_start(*text, true, true);
            row->add(*card);
            users_.append(*row);
            row->show_all();
            if (a.path == previous) users_.select_row(*row);
        }
        if (!users_.get_selected_row() && users_.get_row_at_index(0))
            users_.select_row(*users_.get_row_at_index(0));
    }

    void run(Operation operation = {}, std::string success = {}) {
        busy_ = true;
        update();
        message_.set_text(operation ? "Esperando la respuesta del sistema…" : "Consultando AccountsService…");
        auto* job = new Job;
        job->operation = std::move(operation);
        job->finished = [this, success](const Job& result) {
            populate(result.accounts);
            busy_ = false;
            available_ = result.error.empty();
            update();
            std::string status = result.wrote ? success : "";
            if (!result.error.empty())
                status += "\nAccountsService: " + result.error + "\nPulsa Actualizar para volver a consultar las cuentas.";
            else if (accounts_.empty()) status += " No hay cuentas locales de usuario.";
            message_.set_text(status);
        };
        GTask* task = g_task_new(nullptr, nullptr, [](GObject*, GAsyncResult* res, gpointer) {
            auto* work = static_cast<Job*>(g_task_get_task_data(G_TASK(res)));
            work->finished(*work);
        }, nullptr);
        g_task_set_task_data(task, job, [](gpointer p) { delete static_cast<Job*>(p); });
        g_task_run_in_thread(task, [](GTask* t, gpointer, gpointer data, GCancellable*) {
            auto& work = *static_cast<Job*>(data);
            try {
                GError* error = nullptr;
                std::shared_ptr<GDBusConnection> bus(g_bus_get_sync(G_BUS_TYPE_SYSTEM, nullptr, &error),
                                                     g_object_unref);
                if (!bus) throw bus_error(error);
                if (work.operation) {
                    work.operation(bus.get());
                    work.wrote = true;
                }
                work.accounts = list_accounts(bus.get());
            } catch (const std::exception& e) {
                work.error = e.what();
            }
            g_task_return_boolean(t, TRUE);
        });
        g_object_unref(task);
    }

    void update() {
        const int index = selected_index();
        const bool selected = index >= 0 && static_cast<size_t>(index) < accounts_.size();
        const bool editable = !busy_ && available_ && selected;
        users_.set_sensitive(!busy_ && available_);
        reload_.set_sensitive(!busy_);
        create_.set_sensitive(!busy_);
        rename_.set_sensitive(editable);
        password_.set_sensitive(editable);
        role_.set_sensitive(editable && (!accounts_[index].admin || !protected_account(accounts_[index], accounts_)));
        remove_.set_sensitive(editable && !protected_account(accounts_[index], accounts_));
        pages_.set_visible_child(selected ? "profile" : "choose");
        if (!selected) {
            password_.set_label("Cambiar la contraseña");
            role_.set_label("Cambiar el tipo de cuenta");
            details_.set_text("");
            return;
        }
        const auto& a = accounts_[index];
        password_.set_label(a.locked ? "Crear una contraseña" : "Cambiar la contraseña");
        role_.set_label(a.admin ? "Cambiar a cuenta estándar" : "Cambiar a cuenta de administrador");
        title_.set_text(a.name.empty() ? a.login : a.name);
        details_.set_text(std::string(a.admin ? "Administrador" : "Estándar") +
                          (a.uid == getuid() ? " · Tu cuenta" : "") +
                          (a.locked ? " · Contraseña deshabilitada" : "") +
                          "\n" + a.login);
        heading_.set_text("Realizar cambios en la cuenta de " + (a.name.empty() ? a.login : a.name));
    }

    void submit(const Account& account, std::string method, Variant parameters, std::string success) {
        run([account, method, parameters](GDBusConnection* bus) {
            const auto current = list_accounts(bus);
            const auto found = std::find_if(current.begin(), current.end(), [&](const Account& a) {
                return a.path == account.path && a.login == account.login && a.uid == account.uid;
            });
            if (found == current.end()) throw std::runtime_error("La cuenta ha cambiado.");
            const bool deleting = method == "DeleteUser";
            if ((deleting || (method == "SetAccountType" && found->admin)) &&
                protected_account(*found, current))
                throw std::runtime_error("Esta acción dejaría desprotegida la cuenta actual o administradora.");
            call(bus, deleting ? manager : account.path, deleting ? service : user_interface,
                 method, parameters.get(), true);
        }, std::move(success));
    }

    static void field(Gtk::Dialog& dialog, const char* label, Gtk::Widget& widget) {
        auto* box = dialog.get_content_area();
        box->set_border_width(12);
        box->set_spacing(6);
        box->pack_start(*Gtk::manage(new Gtk::Label(label, Gtk::ALIGN_START)), false, false);
        box->pack_start(widget, false, false);
    }

    static bool accept(Gtk::Dialog& dialog, const char* action) {
        dialog.add_button("Cancelar", Gtk::RESPONSE_CANCEL);
        dialog.add_button(action, Gtk::RESPONSE_OK);
        dialog.set_default_response(Gtk::RESPONSE_CANCEL);
        dialog.show_all_children();
        return dialog.run() == Gtk::RESPONSE_OK;
    }

    void edit(bool creating) {
        Gtk::Dialog dialog(creating ? "Crear cuenta local" : "Cambiar nombre completo", *this, true);
        Gtk::Entry login, name;
        Gtk::CheckButton admin("Conceder permisos de administrador");
        if (creating) field(dialog, "Usuario de inicio de sesión", login);
        else name.set_text(accounts_.at(selected_index()).name);
        field(dialog, "Nombre completo", name);
        if (creating) dialog.get_content_area()->pack_start(admin);
        if (!accept(dialog, creating ? "Crear cuenta" : "Guardar nombre")) return;
        if (creating && login.get_text().empty()) {
            message_.set_text("Introduce un nombre de usuario para crear la cuenta.");
            return;
        }
        if (creating) {
            auto parameters = args(g_variant_new("(ssi)", login.get_text().c_str(), name.get_text().c_str(),
                                                 admin.get_active() ? 1 : 0));
            run([parameters](GDBusConnection* bus) {
                call(bus, manager, service, "CreateUser", parameters.get(), true);
            }, "Cuenta creada. Selecciónala y establece su contraseña.");
        } else {
            submit(accounts_.at(selected_index()), "SetRealName",
                   args(g_variant_new("(s)", name.get_text().c_str())), "Nombre actualizado.");
        }
    }

    void change_password() {
        const auto account = accounts_.at(selected_index());
        Gtk::Dialog dialog("Contraseña de " + account.login, *this, true);
        Gtk::Entry first, repeat;
        first.set_visibility(false);
        repeat.set_visibility(false);
        field(dialog, "Nueva contraseña", first);
        field(dialog, "Repetir contraseña", repeat);
        if (!accept(dialog, "Cambiar contraseña")) return;
        const char* secret = gtk_entry_get_text(first.gobj());
        if (!*secret || std::strcmp(secret, gtk_entry_get_text(repeat.gobj())) != 0) {
            message_.set_text("Introduce dos contraseñas no vacías e iguales.");
            return;
        }
        char salt[CRYPT_GENSALT_OUTPUT_SIZE];
        crypt_data state{};
        const char* hash = crypt_gensalt_rn(nullptr, 0, nullptr, 0, salt, sizeof salt)
            ? crypt_r(secret, salt, &state) : nullptr;
        first.set_text("");
        repeat.set_text("");
        Variant parameters;
        if (hash && hash[0] != '*') parameters = args(g_variant_new("(ss)", hash, ""));
        explicit_bzero(&state, sizeof state);
        if (!parameters) {
            message_.set_text("No se pudo cifrar la contraseña con el algoritmo del sistema.");
            return;
        }
        submit(account, "SetPassword", parameters, "Contraseña actualizada.");
    }

    void change_role_or_remove(bool deleting) {
        const auto account = accounts_.at(selected_index());
        const auto prompt = deleting ? "¿Eliminar la cuenta " + account.login + "? Se conservará su carpeta personal."
            : "¿Cambiar " + account.login + " a cuenta " + (account.admin ? "estándar?" : "administradora?");
        Gtk::MessageDialog dialog(*this, prompt, false, Gtk::MESSAGE_QUESTION, Gtk::BUTTONS_NONE, true);
        if (!accept(dialog, deleting ? "Eliminar cuenta" : "Cambiar permisos")) return;
        if (deleting)
            submit(account, "DeleteUser", args(g_variant_new("(xb)", static_cast<gint64>(account.uid), FALSE)),
                   "Cuenta eliminada. Se conservaron los archivos.");
        else
            submit(account, "SetAccountType", args(g_variant_new("(i)", account.admin ? 0 : 1)),
                   "Permisos actualizados.");
    }

    Gtk::Box root_{Gtk::ORIENTATION_VERTICAL, 12};
    Gtk::Box body_{Gtk::ORIENTATION_HORIZONTAL, 16};
    Gtk::ListBox users_;
    Gtk::Stack pages_;
    Gtk::Label title_{"", Gtk::ALIGN_START}, details_{"", Gtk::ALIGN_START}, message_{"", Gtk::ALIGN_START};
    Gtk::Label heading_{"", Gtk::ALIGN_START};
    Gtk::Button create_{"Crear una cuenta nueva"}, rename_{"Cambiar el nombre de la cuenta"}, password_{"Cambiar la contraseña"},
        role_{"Cambiar el tipo de cuenta"}, remove_{"Eliminar la cuenta"}, reload_{"Actualizar"};
    std::vector<Account> accounts_;
    bool busy_ = false, available_ = false;
};
} // namespace

int main(int argc, char** argv) {
    desktop::paths::prepare_environment();
    auto app = Gtk::Application::create(argc, argv, "org.desktop.Accounts");
    desktop::Settings settings;
    desktop::Theme::apply(settings);
    AccountsWindow window;
    return app->run(window);
}
