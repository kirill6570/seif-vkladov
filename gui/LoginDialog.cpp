#include "LoginDialog.h"
#include "GuiSupport.h"
#include "Operators.h"
#include "Recovery.h"
#include "SessionLock.h"
#include "CredentialRules.h"
#include "SecretGuard.h"
#include <memory>
#include <exception>
#include <fstream>
#include <vector>
#include <unistd.h>
#include <stdexcept>

using namespace std;

bool requestLogin(GtkWindow* parent, Auth& auth, Key& key, filesystem::path& dataFolder,
                  const filesystem::path& demoScreens, bool* operatorRole,
                  const string& demoPassword) {
    if (operatorRole)
        *operatorRole = false;
    bool setup = !auth.exists();
    bool adminMode = setup || !demoScreens.empty();
    GtkWidget* dialog = gtk_dialog_new_with_buttons(
        setup ? "Сейф вкладов — создание учётной записи" : "Сейф вкладов — вход", parent,
        GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL, setup ? "Создать и войти" : "Войти",
        GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 540, 430);
    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    GtkWidget* primary =
        gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(primary), "suggested-action");
    setMargins(content, 24);
    gtk_box_set_spacing(GTK_BOX(content), 12);
    GtkWidget* brand = textLabel("Сейф вкладов", "brand");
    GtkWidget* subtitle = textLabel("Управление банковскими вкладами", "muted");
    gtk_box_pack_start(GTK_BOX(content), brand, false, false, 0);
    gtk_box_pack_start(GTK_BOX(content), subtitle, false, false, 0);
    GtkWidget* heading =
        textLabel(setup ? "Первичная настройка администратора" : "Вход в приложение", "title");
    gtk_box_pack_start(GTK_BOX(content), heading, false, false, 0);
    GtkWidget* loginLabel = textLabel("Логин");
    gtk_box_pack_start(GTK_BOX(content), loginLabel, false, false, 0);
    GtkWidget* login = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(content), login, false, false, 0);
    GtkWidget* passwordLabel = textLabel("Пароль (от 8 до 16 символов)");
    gtk_box_pack_start(GTK_BOX(content), passwordLabel, false, false, 0);
    GtkWidget* password = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(password), false);
    gtk_entry_set_activates_default(GTK_ENTRY(password), !setup);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_box_pack_start(GTK_BOX(content), password, false, false, 0);
    GtkWidget* repeat = nullptr;
    if (setup) {
        gtk_box_pack_start(GTK_BOX(content), textLabel("Повторите пароль"), false, false, 0);
        repeat = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(repeat), false);
        gtk_entry_set_activates_default(GTK_ENTRY(repeat), true);
        gtk_box_pack_start(GTK_BOX(content), repeat, false, false, 0);
    }
    GtkWidget* registerButton = nullptr;
    GtkWidget* recovery = nullptr;
    GtkWidget* roleButton = nullptr;
    GtkWidget* operatorHelp = nullptr;
    if (!setup) {
        registerButton = gtk_button_new_with_label("Создать отдельную базу");
        gtk_box_pack_start(GTK_BOX(content), registerButton, false, false, 0);
        recovery = gtk_button_new_with_label("Забыли пароль администратора?");
        gtk_box_pack_start(GTK_BOX(content), recovery, false, false, 0);
        g_signal_connect(recovery, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
                             gtk_dialog_response(GTK_DIALOG(data), 1002);
                         }),
                         dialog);
        operatorHelp = gtk_button_new_with_label("Забыли пароль?");
        gtk_box_pack_start(GTK_BOX(content), operatorHelp, false, false, 0);
        g_signal_connect(operatorHelp, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
                             gtk_dialog_response(GTK_DIALOG(data), 1002);
                         }),
                         dialog);
        roleButton = gtk_button_new_with_label("Войти как администратор");
        gtk_box_pack_start(GTK_BOX(content), roleButton, false, false, 0);
        g_signal_connect(roleButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
                             gtk_dialog_response(GTK_DIALOG(data), 1003);
                         }),
                         dialog);
    }
    GtkWidget* showPassword = gtk_check_button_new_with_label("Показать пароль");
    gtk_box_pack_start(GTK_BOX(content), showPassword, false, false, 0);
    if (!setup) {
        for (GtkWidget* widget :
             {showPassword, roleButton, registerButton, recovery, operatorHelp, password,
              passwordLabel, login, loginLabel, heading, subtitle, brand})
            gtk_box_reorder_child(GTK_BOX(content), widget, 0);
    }
    g_object_set_data(G_OBJECT(showPassword), "password-entry", password);
    if (repeat)
        g_object_set_data(G_OBJECT(showPassword), "repeat-entry", repeat);
    g_signal_connect(showPassword, "toggled", G_CALLBACK(+[](GtkToggleButton* toggle, gpointer) {
                         bool visible = gtk_toggle_button_get_active(toggle);
                         auto* passwordEntry =
                             GTK_ENTRY(g_object_get_data(G_OBJECT(toggle), "password-entry"));
                         gtk_entry_set_visibility(passwordEntry, visible);
                         auto* repeatEntry = static_cast<GtkWidget*>(
                             g_object_get_data(G_OBJECT(toggle), "repeat-entry"));
                         if (repeatEntry)
                             gtk_entry_set_visibility(GTK_ENTRY(repeatEntry), visible);
                     }),
                     nullptr);
    GtkWidget* submit = gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(submit), "suggested-action");
    if (registerButton) {
        g_signal_connect(registerButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
                             gtk_dialog_response(GTK_DIALOG(data), 1001);
                         }),
                         dialog);
    }
    gtk_widget_show_all(dialog);
    auto updateRole = [&]() {
        if (!roleButton)
            return;
        gtk_label_set_text(GTK_LABEL(heading),
                           adminMode ? "Вход администратора" : "Вход в приложение");
        gtk_label_set_text(GTK_LABEL(passwordLabel),
                           adminMode ? "Пароль администратора (от 8 до 16 символов)"
                                     : "Пароль (от 8 до 16 символов)");
        gtk_button_set_label(GTK_BUTTON(roleButton),
                             adminMode ? "Вернуться ко входу" : "Войти как администратор");
        gtk_widget_show(registerButton);
        gtk_button_set_label(GTK_BUTTON(registerButton),
                             adminMode ? "Создать отдельную базу" : "Зарегистрироваться");
        gtk_widget_set_visible(recovery, adminMode);
        gtk_widget_set_visible(operatorHelp, !adminMode);
    };
    updateRole();
    if (!demoScreens.empty()) {
        gtk_entry_set_text(GTK_ENTRY(login), "Короткевич Кирилл Олегович");
        gtk_entry_set_text(GTK_ENTRY(password), demoPassword.c_str());

        struct DemoResponse {
            GtkWidget* dialog;
            filesystem::path file;
        };

        auto* response = new DemoResponse{dialog, demoScreens / "01-login.png"};
        g_timeout_add(
            400,
            [](gpointer data) -> gboolean {
                auto* demo = static_cast<DemoResponse*>(data);
                captureWidget(demo->dialog, demo->file);
                gtk_dialog_response(GTK_DIALOG(demo->dialog), GTK_RESPONSE_ACCEPT);
                delete demo;
                return G_SOURCE_REMOVE;
            },
            response);
    }
    while (true) {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        if (response == 1003 && !setup) {
            adminMode = !adminMode;
            gtk_entry_set_text(GTK_ENTRY(password), "");
            updateRole();
            continue;
        }
        if (response == 1002 && !setup) {
            GtkWidget* chooser = gtk_file_chooser_dialog_new(
                "Выберите файл ключа восстановления", GTK_WINDOW(dialog),
                GTK_FILE_CHOOSER_ACTION_OPEN, "Отмена", GTK_RESPONSE_CANCEL, "Открыть",
                GTK_RESPONSE_ACCEPT, nullptr);
            char* chosen = nullptr;
            if (gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT)
                chosen = gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser));
            gtk_widget_destroy(chooser);
            if (!chosen)
                continue;
            filesystem::path recoveryFile(chosen);
            g_free(chosen);
            GtkWidget* reset = gtk_dialog_new_with_buttons(
                "Восстановление доступа", GTK_WINDOW(dialog), GTK_DIALOG_MODAL, "Отмена",
                GTK_RESPONSE_CANCEL, "Восстановить", GTK_RESPONSE_ACCEPT, nullptr);
            auto* box = gtk_dialog_get_content_area(GTK_DIALOG(reset));
            setMargins(box, 20);
            gtk_box_set_spacing(GTK_BOX(box), 8);
            gtk_box_pack_start(GTK_BOX(box), textLabel("Новый пароль (от 8 до 16 символов)"), false,
                               false, 0);
            GtkWidget* first = gtk_entry_new();
            gtk_entry_set_visibility(GTK_ENTRY(first), false);
            gtk_box_pack_start(GTK_BOX(box), first, false, false, 0);
            gtk_box_pack_start(GTK_BOX(box), textLabel("Повторите пароль"), false, false, 0);
            GtkWidget* second = gtk_entry_new();
            gtk_entry_set_visibility(GTK_ENTRY(second), false);
            gtk_box_pack_start(GTK_BOX(box), second, false, false, 0);
            gtk_widget_show_all(reset);
            while (gtk_dialog_run(GTK_DIALOG(reset)) == GTK_RESPONSE_ACCEPT) {
                string secret = gtk_entry_get_text(GTK_ENTRY(first));
                SecretGuard secretGuard(secret);
                try {
                    validateNewPassword(secret);
                    if (secret != gtk_entry_get_text(GTK_ENTRY(second)))
                        throw runtime_error("Пароли не совпадают.");
                    vector<filesystem::path> vaults{dataFolder};
                    auto accounts = dataFolder.parent_path() / "bankvault-accounts";
                    if (filesystem::is_directory(accounts))
                        for (const auto& entry : filesystem::directory_iterator(accounts))
                            if (entry.is_directory())
                                vaults.push_back(entry.path());
                    bool restored = false;
                    for (const auto& vault : vaults) {
                        try {
                            unique_ptr<SessionLock> lock;
                            if (vault != dataFolder)
                                lock = make_unique<SessionLock>(vault);
                            recoverAdmin(vault, recoveryFile, secret);
                            restored = true;
                            break;
                        } catch (const exception&) {
                        }
                    }
                    fill(secret.begin(), secret.end(), '\0');
                    if (!restored)
                        throw runtime_error(
                            "Не удалось восстановить доступ. Проверьте файл ключа и убедитесь, что "
                            "база не открыта. Сотруднику без файла ключа поможет администратор.");
                    notify(GTK_WINDOW(reset), "Пароль восстановлен. Войдите с новым паролем.");
                    break;
                } catch (const exception& error) {
                    fill(secret.begin(), secret.end(), '\0');
                    notify(GTK_WINDOW(reset), error.what(), true);
                }
            }
            gtk_widget_destroy(reset);
            continue;
        }
        if (response == 1001 && !setup && !adminMode) {
            GtkWidget* registration = gtk_dialog_new_with_buttons(
                "Регистрация", GTK_WINDOW(dialog), GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL,
                "Создать аккаунт", GTK_RESPONSE_ACCEPT, nullptr);
            GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(registration));
            setMargins(box, 20);
            gtk_box_set_spacing(GTK_BOX(box), 8);
            gtk_box_pack_start(GTK_BOX(box),
                               textLabel("Создайте логин и пароль для личного кабинета.", "muted"),
                               false, false, 0);
            const char* labels[] = {"Логин", "Пароль (от 8 до 16 символов)", "Повторите пароль"};
            GtkWidget* entries[3];
            for (int i = 0; i < 3; ++i) {
                gtk_box_pack_start(GTK_BOX(box), textLabel(labels[i]), false, false, 0);
                entries[i] = gtk_entry_new();
                if (i > 0)
                    gtk_entry_set_visibility(GTK_ENTRY(entries[i]), false);
                gtk_box_pack_start(GTK_BOX(box), entries[i], false, false, 0);
            }
            gtk_widget_show_all(registration);
            while (gtk_dialog_run(GTK_DIALOG(registration)) == GTK_RESPONSE_ACCEPT) {
                string name = gtk_entry_get_text(GTK_ENTRY(entries[0]));
                string password = gtk_entry_get_text(GTK_ENTRY(entries[1]));
                filesystem::path created;
                try {
                    if (password != gtk_entry_get_text(GTK_ENTRY(entries[2])))
                        throw runtime_error("Пароли не совпадают.");
                    vector<filesystem::path> vaults{dataFolder};
                    auto accounts = dataFolder.parent_path() / "bankvault-accounts";
                    if (filesystem::is_directory(accounts))
                        for (const auto& entry : filesystem::directory_iterator(accounts))
                            if (entry.is_directory())
                                vaults.push_back(entry.path());
                    for (const auto& vault : vaults) {
                        ifstream in(vault / "account.bin", ios::binary);
                        string magic, stored;
                        if ((getline(in, magic) && getline(in, stored) &&
                             (magic == "BAUTH1" || magic == "BAUTH2") && stored == name) ||
                            Operators(vault).exists(name))
                            throw runtime_error("Такой логин уже занят.");
                    }
                    filesystem::create_directories(accounts);
                    string pattern = (accounts / "account-XXXXXX").string();
                    char* directory = mkdtemp(pattern.data());
                    if (!directory)
                        throw runtime_error("Не удалось создать личное хранилище.");
                    created = directory;
                    Auth next(created / "account.bin");
                    next.setup(name, password);
                    ofstream marker(created / "client.role", ios::binary);
                    marker << "CLIENT1\n";
                    marker.close();
                    if (!marker)
                        throw runtime_error("Не удалось сохранить учётную запись.");
                    key = next.login(name, password);
                    dataFolder = created;
                    if (operatorRole)
                        *operatorRole = true;
                    fill(password.begin(), password.end(), '\0');
                    gtk_widget_destroy(registration);
                    gtk_widget_destroy(dialog);
                    return true;
                } catch (const exception& error) {
                    if (!created.empty()) {
                        error_code ignored;
                        filesystem::remove_all(created, ignored);
                    }
                    fill(password.begin(), password.end(), '\0');
                    notify(GTK_WINDOW(registration), error.what(), true);
                }
            }
            gtk_widget_destroy(registration);
            continue;
        }
        if (response == 1001 && !setup && adminMode) {
            if (!confirm(GTK_WINDOW(dialog),
                         "Будет создана новая учётная запись с отдельной пустой базой. "
                         "Существующая запись и её данные сохранятся. Продолжить?"))
                continue;
            auto directory = dataFolder.parent_path() / "bankvault-accounts";
            filesystem::create_directories(directory);
            string pattern = (directory / "account-XXXXXX").string();
            char* created = mkdtemp(pattern.data());
            if (!created) {
                notify(GTK_WINDOW(dialog), "Не удалось создать каталог учётной записи.", true);
                continue;
            }
            filesystem::path original = dataFolder;
            filesystem::path newFolder(created);
            Auth newAuth(newFolder / "account.bin");
            Key newKey{};
            bool createdAccount = requestLogin(GTK_WINDOW(dialog), newAuth, newKey, newFolder);
            if (createdAccount) {
                dataFolder = newFolder;
                key = newKey;
                clearKey(newKey);
                gtk_widget_destroy(dialog);
                return true;
            }
            error_code ignored;
            filesystem::remove(newFolder / ".session.lock", ignored);
            filesystem::remove(newFolder, ignored);
            dataFolder = original;
            continue;
        }
        if (response != GTK_RESPONSE_ACCEPT)
            break;
        try {
            string name = gtk_entry_get_text(GTK_ENTRY(login));
            string secret = gtk_entry_get_text(GTK_ENTRY(password));
            SecretGuard secretGuard(secret);
            if (setup) {
                validateNewLogin(name);
                validateNewPassword(secret);
            }
            if (setup && secret != gtk_entry_get_text(GTK_ENTRY(repeat))) {
                fill(secret.begin(), secret.end(), '\0');
                throw runtime_error("Пароли не совпадают. Проверьте повторный ввод.");
            }
            if (setup) {
                auto parentAccounts = dataFolder.parent_path();
                vector<filesystem::path> existing{parentAccounts / "data" / "account.bin"};
                auto siblingAccounts = parentAccounts / "bankvault-accounts";
                if (dataFolder.parent_path().filename() == "bankvault-accounts") {
                    siblingAccounts = dataFolder.parent_path();
                    existing = {siblingAccounts.parent_path() / "data" / "account.bin"};
                }
                if (filesystem::is_directory(siblingAccounts)) {
                    for (const auto& entry : filesystem::directory_iterator(siblingAccounts))
                        if (entry.is_directory())
                            existing.push_back(entry.path() / "account.bin");
                }
                for (const auto& file : existing) {
                    ifstream in(file, ios::binary);
                    string magic, stored;
                    if (getline(in, magic) && getline(in, stored) &&
                        (magic == "BAUTH1" || magic == "BAUTH2") && stored == name)
                        throw runtime_error("Такой логин уже занят. Выберите другой.");
                }
                auto root = dataFolder.parent_path();
                if (root.filename() == "bankvault-accounts")
                    root = root.parent_path();
                vector<filesystem::path> vaults{root / "data"};
                auto others = root / "bankvault-accounts";
                if (filesystem::is_directory(others))
                    for (const auto& entry : filesystem::directory_iterator(others))
                        if (entry.is_directory())
                            vaults.push_back(entry.path());
                for (const auto& vault : vaults)
                    if (Operators(vault).exists(name))
                        throw runtime_error("Такой логин уже занят. Выберите другой.");
                auth.setup(name, secret);
                setup = false;
            }
            vector<filesystem::path> candidates{dataFolder};
            auto accounts = dataFolder.parent_path() / "bankvault-accounts";
            if (demoScreens.empty() && filesystem::is_directory(accounts)) {
                for (const auto& entry : filesystem::directory_iterator(accounts)) {
                    if (entry.is_directory())
                        candidates.push_back(entry.path());
                }
            }
            bool matched = false;
            bool accountExists = false;
            for (const auto& folder : candidates) {
                bool client = filesystem::exists(folder / "client.role");
                if (adminMode == client)
                    continue;
                ifstream in(folder / "account.bin", ios::binary);
                string magic, storedName;
                if (!getline(in, magic) || !getline(in, storedName) ||
                    (magic != "BAUTH1" && magic != "BAUTH2") || storedName != name)
                    continue;
                accountExists = true;
                try {
                    Auth candidate(folder / "account.bin");
                    key = candidate.login(name, secret);
                    dataFolder = folder;
                    if (operatorRole)
                        *operatorRole = client;
                    matched = true;
                    break;
                } catch (const exception&) {
                }
            }
            if (!matched && !adminMode && demoScreens.empty()) {
                for (const auto& folder : candidates) {
                    try {
                        Operators operators(folder);
                        if (!operators.exists(name))
                            continue;
                        accountExists = true;
                        key = operators.login(name, secret);
                        dataFolder = folder;
                        if (operatorRole)
                            *operatorRole = true;
                        matched = true;
                        break;
                    } catch (const exception&) {
                    }
                }
            }
            if (!matched) {
                fill(secret.begin(), secret.end(), '\0');
                if (!accountExists)
                    throw runtime_error(
                        adminMode
                            ? "Такой администратор не найден. Проверьте логин."
                            : "Такого пользователя нет. Проверьте логин или зарегистрируйтесь.");
                throw runtime_error("Неверный пароль. Проверьте ввод.");
            }
            fill(secret.begin(), secret.end(), '\0');
            gtk_entry_set_text(GTK_ENTRY(password), "");
            gtk_widget_destroy(dialog);
            return true;
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
    gtk_widget_destroy(dialog);
    return false;
}
