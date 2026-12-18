#include "AccountTools.h"
#include "Auth.h"
#include "Operators.h"
#include "Recovery.h"
#include <fstream>
#include "GuiSupport.h"
#include <algorithm>
#include <memory>
#include <ctime>
#include <fcntl.h>
#include <linux/fs.h>
#include <openssl/crypto.h>
#include <stdexcept>
#include <sys/syscall.h>
#include <unistd.h>

using namespace std;

namespace {
struct Secret {
    string value;

    ~Secret() {
        OPENSSL_cleanse(value.data(), value.size());
    }
};

struct SessionKey {
    Key value;

    ~SessionKey() {
        clearKey(value);
    }
};

using Date = unique_ptr<GDate, decltype(&g_date_free)>;

Date maturity(const Deposit& deposit) {
    Date date(g_date_new_dmy(stoi(deposit.opened.substr(8, 2)),
                             static_cast<GDateMonth>(stoi(deposit.opened.substr(5, 2))),
                             stoi(deposit.opened.substr(0, 4))),
              g_date_free);
    g_date_add_months(date.get(), deposit.months);
    return date;
}
}

bool changePassword(GtkWindow* parent, const filesystem::path& folder) {
    GtkWidget* dialog = gtk_dialog_new_with_buttons("Смена пароля", parent, GTK_DIALOG_MODAL,
                                                    "Отмена", GTK_RESPONSE_CANCEL, "Сменить пароль",
                                                    GTK_RESPONSE_ACCEPT, nullptr);
    auto* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(content, 20);
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    gtk_box_set_spacing(GTK_BOX(content), 8);
    GtkWidget* entries[4];
    const char* labels[] = {"Логин", "Текущий пароль", "Новый пароль", "Повторите новый пароль"};
    for (int i = 0; i < 4; ++i) {
        gtk_container_add(GTK_CONTAINER(content), textLabel(labels[i]));
        entries[i] = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(entries[i]), i == 0);
        gtk_container_add(GTK_CONTAINER(content), entries[i]);
    }
    gtk_widget_show_all(dialog);
    while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        Secret old{gtk_entry_get_text(GTK_ENTRY(entries[1]))};
        Secret next{gtk_entry_get_text(GTK_ENTRY(entries[2]))};
        try {
            if (next.value != gtk_entry_get_text(GTK_ENTRY(entries[3])))
                throw runtime_error("Новые пароли не совпадают.");
            if (next.value == old.value)
                throw runtime_error("Введите другой пароль.");
            Auth auth(folder / "account.bin");
            auth.changePassword(gtk_entry_get_text(GTK_ENTRY(entries[0])), old.value, next.value);
            gtk_widget_destroy(dialog);
            notify(parent, "Пароль изменён. Войдите с новым паролем. Доступ операторов сохранён.");
            return true;
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
    gtk_widget_destroy(dialog);
    return false;
}

void showMaturities(GtkWindow* parent, const BankStore& store) {
    vector<Deposit> deposits;
    store.each([&](const Deposit& deposit) {
        deposits.push_back(deposit);
    });
    showMaturities(parent, deposits);
}

void showMaturities(GtkWindow* parent, const vector<Deposit>& deposits) {
    GtkWidget* dialog = gtk_dialog_new_with_buttons("Сроки вкладов", parent, GTK_DIALOG_MODAL,
                                                    "Закрыть", GTK_RESPONSE_CLOSE, nullptr);
    auto* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(content, 20);
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    gtk_box_set_spacing(GTK_BOX(content), 10);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 750, 480);
    auto* range = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(range), "Ближайшие 7 дней");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(range), "Ближайшие 30 дней");
    gtk_combo_box_set_active(GTK_COMBO_BOX(range), 0);
    gtk_box_pack_start(GTK_BOX(content), range, false, false, 0);
    auto* model = gtk_list_store_new(3, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    auto* table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(model));
    g_object_unref(model);
    const char* columns[] = {"Окончание", "Номер вклада", "Вкладчик"};
    for (int i = 0; i < 3; ++i) {
        auto* column = gtk_tree_view_column_new_with_attributes(
            columns[i], gtk_cell_renderer_text_new(), "text", i, nullptr);
        gtk_tree_view_append_column(GTK_TREE_VIEW(table), column);
    }
    auto* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_container_add(GTK_CONTAINER(scroll), table);
    gtk_box_pack_start(GTK_BOX(content), scroll, true, true, 0);

    struct Row {
        int days;
        string date;
        string number;
        string owner;
    };

    vector<Row> rows;
    Date today(g_date_new(), g_date_free);
    g_date_set_time_t(today.get(), time(nullptr));
    try {
        for (const Deposit& deposit : deposits) {
            if (deposit.months == 0)
                continue;
            auto end = maturity(deposit);
            int days = g_date_days_between(today.get(), end.get());
            if (days < 0 || days > 30)
                continue;
            char formatted[24];
            g_date_strftime(formatted, sizeof formatted, "%d.%m.%Y", end.get());
            rows.push_back({days, formatted, "•••• " + deposit.account.substr(16), deposit.owner});
        }
    } catch (...) {
        gtk_widget_destroy(dialog);
        throw;
    }
    stable_sort(rows.begin(), rows.end(), [](const Row& a, const Row& b) {
        return a.days < b.days;
    });
    auto* status = textLabel("", "status");
    gtk_box_pack_start(GTK_BOX(content), status, false, false, 0);

    struct View {
        GtkListStore* model;
        GtkWidget* status;
        const vector<Row>* rows;
    };

    View view{model, status, &rows};
    auto update = +[](GtkComboBox* box, gpointer data) {
        auto& view = *static_cast<View*>(data);
        gtk_list_store_clear(view.model);
        int limit = gtk_combo_box_get_active(box) == 0 ? 7 : 30;
        int count = 0;
        for (const auto& row : *view.rows) {
            if (row.days > limit)
                break;
            GtkTreeIter iter;
            gtk_list_store_append(view.model, &iter);
            gtk_list_store_set(view.model, &iter, 0, row.date.c_str(), 1, row.number.c_str(), 2,
                               row.owner.c_str(), -1);
            ++count;
        }
        gtk_label_set_text(GTK_LABEL(view.status), count
                                                       ? ("Вкладов: " + to_string(count)).c_str()
                                                       : "В этом периоде вклады не заканчиваются.");
    };
    g_signal_connect(range, "changed", G_CALLBACK(update), &view);
    update(GTK_COMBO_BOX(range), &view);
    g_signal_connect(
        table, "row-activated",
        G_CALLBACK(+[](GtkTreeView* table, GtkTreePath* path, GtkTreeViewColumn*, gpointer data) {
            GtkTreeIter iter;
            GtkTreeModel* model = gtk_tree_view_get_model(table);
            if (!gtk_tree_model_get_iter(model, &iter, path))
                return;
            gchar* date = nullptr;
            gchar* number = nullptr;
            gchar* owner = nullptr;
            gtk_tree_model_get(model, &iter, 0, &date, 1, &number, 2, &owner, -1);
            string details = string(owner) + "\nВклад " + number + "\nОкончание: " + date;
            g_free(date);
            g_free(number);
            g_free(owner);
            notify(GTK_WINDOW(data), details);
        }),
        dialog);
    gtk_widget_show_all(dialog);
    gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
}

void manageOperators(GtkWindow* parent, const filesystem::path& folder, const Key& key) {
    Operators operators(folder);
    GtkWidget* dialog = gtk_dialog_new_with_buttons("Операторы и доступ", parent, GTK_DIALOG_MODAL,
                                                    "Закрыть", GTK_RESPONSE_CLOSE, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 560, 430);
    auto* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(content, 20);
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    gtk_box_set_spacing(GTK_BOX(content), 8);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Учётные записи операторов", "title"), false,
                       false, 0);
    GtkWidget* accounts = gtk_combo_box_text_new_with_entry();
    gtk_box_pack_start(GTK_BOX(content),
                       textLabel("Логин оператора: выберите существующий или введите новый"), false,
                       false, 0);
    gtk_box_pack_start(GTK_BOX(content), accounts, false, false, 0);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Новый пароль (от 8 до 16 символов)"), false,
                       false, 0);
    GtkWidget* password = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(password), false);
    gtk_box_pack_start(GTK_BOX(content), password, false, false, 0);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Повторите пароль"), false, false, 0);
    GtkWidget* repeat = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(repeat), false);
    gtk_box_pack_start(GTK_BOX(content), repeat, false, false, 0);
    gtk_box_pack_start(
        GTK_BOX(content),
        textLabel(
            "Операторы работают с общей базой. Если пароль забыт, администратор задаёт новый.",
            "muted"),
        false, false, 0);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Создать оператора", 1001);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Сбросить пароль", 1002);
    gtk_dialog_add_button(GTK_DIALOG(dialog), "Удалить оператора", 1003);
    auto reload = [&]() {
        gtk_combo_box_text_remove_all(GTK_COMBO_BOX_TEXT(accounts));
        for (const auto& name : operators.list())
            gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(accounts), name.c_str());
    };
    reload();
    gtk_widget_show_all(dialog);
    while (true) {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        if (response != 1001 && response != 1002 && response != 1003)
            break;
        string name = gtk_entry_get_text(GTK_ENTRY(gtk_bin_get_child(GTK_BIN(accounts))));
        Secret secret{gtk_entry_get_text(GTK_ENTRY(password))};
        try {
            if (response == 1003) {
                if (!confirm(GTK_WINDOW(dialog),
                             "Удалить доступ этого оператора? Вклады останутся в общей базе."))
                    continue;
                operators.remove(name);
            } else {
                if (secret.value != gtk_entry_get_text(GTK_ENTRY(repeat)))
                    throw runtime_error("Пароли не совпадают.");
                if (response == 1001) {
                    auto base = folder.parent_path();
                    if (base.filename() == "bankvault-accounts")
                        base = base.parent_path();
                    vector<filesystem::path> folders{base / "data"};
                    auto others = base / "bankvault-accounts";
                    if (filesystem::is_directory(others))
                        for (const auto& e : filesystem::directory_iterator(others))
                            if (e.is_directory())
                                folders.push_back(e.path());
                    for (const auto& f : folders) {
                        ifstream in(f / "account.bin", ios::binary);
                        string magic, admin;
                        if ((getline(in, magic) && getline(in, admin) &&
                             (magic == "BAUTH1" || magic == "BAUTH2") && admin == name) ||
                            Operators(f).exists(name))
                            throw runtime_error("Такой логин уже занят.");
                    }
                }
                operators.setPassword(name, secret.value, key, response == 1002);
            }
            gtk_entry_set_text(GTK_ENTRY(password), "");
            gtk_entry_set_text(GTK_ENTRY(repeat), "");
            reload();
            notify(GTK_WINDOW(dialog), response == 1001   ? "Оператор создан."
                                       : response == 1002 ? "Пароль оператора изменён."
                                                          : "Доступ оператора удалён.");
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
    gtk_widget_destroy(dialog);
}

void saveRecoveryKey(GtkWindow* parent, const filesystem::path& folder, const Key& key) {
    GtkWidget* dialog = gtk_file_chooser_dialog_new(
        "Сохранить ключ восстановления", parent, GTK_FILE_CHOOSER_ACTION_SAVE, "Отмена",
        GTK_RESPONSE_CANCEL, "Сохранить", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(dialog), "BankVault-recovery.key");
    if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        char* selected = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(dialog));
        try {
            filesystem::path target(selected ? selected : "");
            if (target.empty())
                throw runtime_error("Выберите файл для сохранения.");
            if (filesystem::weakly_canonical(target.parent_path()) ==
                filesystem::weakly_canonical(folder))
                throw runtime_error(
                    "Сохраните ключ вне папки базы, например на отдельный носитель.");
            createRecovery(folder, target, key);
            notify(parent,
                   "Ключ сохранён. Храните его отдельно и никому не передавайте: с ним можно "
                   "восстановить доступ к базе. Старый ключ восстановления больше не действует.");
        } catch (const exception& error) {
            notify(parent, error.what(), true);
        }
        g_free(selected);
    }
    gtk_widget_destroy(dialog);
}
