#include "DesktopSession.h"
#include "DepositDialog.h"
#include "GuiSupport.h"
#include "BrowseOperations.h"
#include "AccountTools.h"
#include "CredentialRules.h"
#include "SecretGuard.h"
#include "SecurityDialogs.h"
#include "SecurityTools.h"
#include <gtk/gtk.h>
#include <fcntl.h>
#include <unistd.h>
#include <openssl/crypto.h>
#include <fstream>
#include <algorithm>
#include <memory>
#include <functional>
#include <stdexcept>

using namespace std;
namespace fs = filesystem;

namespace {
struct Window {
    GtkWidget* window = nullptr;
    GtkWidget* table = nullptr;
    GtkWidget* count = nullptr;
#ifdef BANKVAULT_OFFLINE
    GtkWidget* createButton = nullptr;
    vector<GtkWidget*> recordButtons;

    void setupDatabaseControls(GtkBox* buttons) {
        if (admin)
            return;
        createButton = gtk_button_new_with_label("Создать базу");
        gtk_style_context_add_class(gtk_widget_get_style_context(createButton), "create-db");
        gtk_box_pack_start(buttons, createButton, false, false, 0);
        g_signal_connect(createButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer data) {
                             static_cast<Window*>(data)->action(23);
                         }),
                         this);
    }

    bool waitingForDatabase() {
        if (admin)
            return false;
        const bool pending = client->needsDatabase();
        if (createButton) {
            gtk_widget_set_sensitive(createButton, pending);
            gtk_widget_set_tooltip_text(createButton,
                                        pending ? "Создать пустую базу вкладов"
                                                : "База уже создана. Ваши записи сохранятся.");
        }
        for (auto* button : recordButtons)
            gtk_widget_set_sensitive(button, !pending);
        if (!pending)
            return false;
        gtk_list_store_clear(rows);
        deposits.clear();
        visibleAccounts.clear();
        if (count)
            gtk_label_set_text(GTK_LABEL(count), "Нажмите «Создать базу», чтобы начать работу.");
        return true;
    }
#endif
    GtkListStore* rows = nullptr;
    unique_ptr<DesktopSession> client;
    bool admin = false;
    vector<Deposit> deposits;
    BrowseOptions browseOptions;
    bool viewingExport = false;
    bool showNumbers = false, locking = false, exiting = false;
    GtkWidget* revealButton = nullptr;
    vector<string> visibleAccounts;
    chrono::steady_clock::time_point lastActivity = chrono::steady_clock::now();

    void lockSession() {
        if (locking || exiting)
            return;
        locking = true;
        client->lock();
        showNumbers = false;
        vector<GtkWidget*> hidden;
        GList* tops = gtk_window_list_toplevels();
        for (GList* item = tops; item; item = item->next) {
            auto* w = GTK_WIDGET(item->data);
            if (gtk_widget_get_visible(w)) {
                g_object_ref(w);
                hidden.push_back(w);
                gtk_widget_hide(w);
            }
        }
        g_list_free(tops);
        bool unlocked = false;
        while (!unlocked) {
            auto secret =
                askSecret(nullptr, "Сеанс заблокирован",
                          "Для продолжения введите пароль. Учётная запись: " + client->username());
            if (!secret)
                break;
            SecretGuard guard(*secret);
            try {
                try {
                    client->unlock(*secret);
                } catch (const exception& e) {
                    if (string(e.what()).find("MFA_REQUIRED:") != 0)
                        throw;
                    auto code =
                        askSecret(nullptr, "Подтверждение входа",
                                  "Введите новый код из приложения-аутентификатора.", false, true);
                    if (!code)
                        continue;
                    SecretGuard codeGuard(*code);
                    client->unlock(*secret, *code);
                }
                unlocked = true;
            } catch (const exception& e) {
                notify(nullptr, e.what(), true);
            }
        }
        if (unlocked) {
            for (auto* w : hidden)
                gtk_widget_show(w);
            if (revealButton)
                gtk_button_set_label(GTK_BUTTON(revealButton), "Показать номера");
            lastActivity = chrono::steady_clock::now();
            locking = false;
            refresh();
        } else {
            exiting = true;
            for (auto* w : hidden)
                if (GTK_IS_DIALOG(w))
                    gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CANCEL);
            gtk_widget_destroy(window);
        }
        for (auto* w : hidden)
            g_object_unref(w);
    }

    void configureMfa() {
        if (!confirmIdentity(*client, GTK_WINDOW(window)))
            return;
        if (client->mfaEnabled()) {
            if (!confirm(GTK_WINDOW(window), "Отключить второй фактор? Для подтверждения "
                                             "потребуется новый одноразовый код."))
                return;
            auto code = askSecret(GTK_WINDOW(window), "Отключение второго фактора",
                                  "Введите новый шестизначный код.", false, true);
            if (!code)
                return;
            SecretGuard guard(*code);
            client->disableMfa(*code);
            notify(GTK_WINDOW(window), "Второй фактор отключён.");
            lockSession();
            return;
        }
        notify(GTK_WINDOW(window), "Сначала сохраните новый ключ восстановления. Он понадобится, "
                                   "если доступ к приложению-аутентификатору будет утрачен.");
        if (!saveRecovery())
            return;
        string secret = client->beginMfa();
        SecretGuard guard(secret);
        GtkWidget* dialog = gtk_dialog_new_with_buttons(
            "Настройка второго фактора", GTK_WINDOW(window), GTK_DIALOG_MODAL, "Отмена",
            GTK_RESPONSE_CANCEL, "Включить", GTK_RESPONSE_ACCEPT, nullptr);
        gtk_window_set_default_size(GTK_WINDOW(dialog), 540, 1);
        auto* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
        setMargins(box, 22);
        gtk_box_set_spacing(GTK_BOX(box), 12);
        auto* explanation = textLabel(
            "Установите на телефон приложение для одноразовых кодов. Добавьте в нём учётную запись "
            "и введите ключ, показанный ниже. Затем введите шестизначный код из приложения.");
        gtk_label_set_line_wrap(GTK_LABEL(explanation), true);
        gtk_label_set_max_width_chars(GTK_LABEL(explanation), 48);
        gtk_box_pack_start(GTK_BOX(box), explanation, false, false, 0);
        auto* seed = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(seed), secret.c_str());
        gtk_editable_set_editable(GTK_EDITABLE(seed), false);
        gtk_box_pack_start(GTK_BOX(box), seed, false, false, 0);
        auto* code = gtk_entry_new();
        gtk_entry_set_placeholder_text(GTK_ENTRY(code), "Шестизначный код");
        gtk_entry_set_max_length(GTK_ENTRY(code), 6);
        gtk_entry_set_input_purpose(GTK_ENTRY(code), GTK_INPUT_PURPOSE_DIGITS);
        gtk_box_pack_start(GTK_BOX(box), code, false, false, 0);
        gtk_widget_show_all(dialog);
        while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
            try {
                client->finishMfa(gtk_entry_get_text(GTK_ENTRY(code)));
                notify(GTK_WINDOW(dialog),
                       "Второй фактор включён. При следующем входе потребуется новый код.");
                break;
            } catch (const exception& e) {
                notify(GTK_WINDOW(dialog), e.what(), true);
            }
        }
        gtk_entry_set_text(GTK_ENTRY(seed), "");
        gtk_entry_set_text(GTK_ENTRY(code), "");
        gtk_widget_destroy(dialog);
    }

    void backup(bool restoring) {
        if (!confirmIdentity(*client, GTK_WINDOW(window)))
            return;
        if (restoring &&
            !confirm(
                GTK_WINDOW(window),
                "Восстановление заменит все текущие клиентские учётные записи и вклады содержимым "
                "копии. Текущий администратор и его второй фактор сохранятся. Продолжить?"))
            return;
        auto* chooser = gtk_file_chooser_dialog_new(
            restoring ? "Открыть резервную копию" : "Сохранить резервную копию", GTK_WINDOW(window),
            restoring ? GTK_FILE_CHOOSER_ACTION_OPEN : GTK_FILE_CHOOSER_ACTION_SAVE, "Отмена",
            GTK_RESPONSE_CANCEL, restoring ? "Открыть" : "Сохранить", GTK_RESPONSE_ACCEPT, nullptr);
        if (!restoring) {
            gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser), "Сейф вкладов.bvbackup");
            gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(chooser), true);
        }
        char* raw = gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT
                        ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser))
                        : nullptr;
        gtk_widget_destroy(chooser);
        if (!raw)
            return;
        fs::path path(raw);
        g_free(raw);
        auto secret = askSecret(
            GTK_WINDOW(window), restoring ? "Пароль резервной копии" : "Защита резервной копии",
            restoring ? "Введите пароль, заданный при создании копии."
                      : "Задайте отдельный пароль копии: от 8 до 16 символов, с буквами и цифрами. "
                        "Без него восстановление невозможно.",
            !restoring);
        if (!secret)
            return;
        SecretGuard guard(*secret);
        if (restoring) {
            client->restoreBackup(security::read(path), *secret);
            viewingExport = false;
            browseOptions = {};
            notify(GTK_WINDOW(window),
                   "Резервная копия проверена и восстановлена. Войдите повторно.");
            lockSession();
        } else {
            auto bytes = client->backup(*secret);
            security::write(path, bytes);
            notify(GTK_WINDOW(window),
                   "Зашифрованная резервная копия сохранена. Храните пароль отдельно от файла.");
        }
    }

    void statementPdf() {
        Deposit d = selected();
        string text = client->statement(d.account);
        auto* chooser = gtk_file_chooser_dialog_new(
            "Сохранить выписку", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_SAVE, "Отмена",
            GTK_RESPONSE_CANCEL, "Сохранить", GTK_RESPONSE_ACCEPT, nullptr);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser), "Выписка по вкладу.pdf");
        gtk_file_chooser_set_do_overwrite_confirmation(GTK_FILE_CHOOSER(chooser), true);
        char* raw = gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT
                        ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser))
                        : nullptr;
        gtk_widget_destroy(chooser);
        if (!raw)
            return;
        fs::path path(raw);
        g_free(raw);
        exportStatementPdf(path, text);
        fs::permissions(path, fs::perms::owner_read | fs::perms::owner_write);
        notify(GTK_WINDOW(window), "Выписка сохранена в PDF.");
    }

    bool saveRecovery() {
        GtkWidget* chooser = gtk_file_chooser_dialog_new(
            "Сохранить ключ восстановления", GTK_WINDOW(window), GTK_FILE_CHOOSER_ACTION_SAVE,
            "Отмена", GTK_RESPONSE_CANCEL, "Сохранить", GTK_RESPONSE_ACCEPT, nullptr);
        gtk_file_chooser_set_current_name(GTK_FILE_CHOOSER(chooser), "Ключ восстановления.key");
        char* path = gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT
                         ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser))
                         : nullptr;
        gtk_widget_destroy(chooser);
        if (!path)
            return false;
        int fd = open(path, O_CREAT | O_EXCL | O_WRONLY | O_CLOEXEC, 0600);
        if (fd < 0) {
            g_free(path);
            throw runtime_error("Выберите новое имя для файла ключа.");
        }
        try {
            string token = client->createRecovery();
            SecretGuard tokenGuard(token);
            bool ok = write(fd, token.data(), token.size()) == static_cast<ssize_t>(token.size()) &&
                      fsync(fd) == 0;
            OPENSSL_cleanse(token.data(), token.size());
            if (close(fd) != 0)
                ok = false;
            fd = -1;
            if (!ok)
                throw runtime_error("Не удалось сохранить ключ. Создайте его заново.");
            notify(GTK_WINDOW(window),
                   "Ключ сохранён. Храните его отдельно и никому не передавайте.");
        } catch (...) {
            if (fd >= 0)
                close(fd);
            unlink(path);
            g_free(path);
            throw;
        }
        g_free(path);
        return true;
    }

    void changePassword() {
        bool changed = false;
        GtkWidget* dialog = gtk_dialog_new_with_buttons(
            "Смена пароля", GTK_WINDOW(window), GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL,
            "Сохранить", GTK_RESPONSE_ACCEPT, nullptr);
        GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
        setMargins(box, 20);
        gtk_box_set_spacing(GTK_BOX(box), 10);
        gtk_box_pack_start(GTK_BOX(box), textLabel("Новый пароль (8–16 символов, буквы и цифры)"),
                           false, false, 0);
        GtkWidget* first = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(first), false);
        gtk_box_pack_start(GTK_BOX(box), first, false, false, 0);
        gtk_box_pack_start(GTK_BOX(box), textLabel("Повторите пароль"), false, false, 0);
        GtkWidget* second = gtk_entry_new();
        gtk_entry_set_visibility(GTK_ENTRY(second), false);
        gtk_box_pack_start(GTK_BOX(box), second, false, false, 0);
        gtk_entry_set_max_length(GTK_ENTRY(first), 16);
        gtk_entry_set_max_length(GTK_ENTRY(second), 16);
        GtkWidget* reveal = gtk_check_button_new_with_label("Показать пароль");
        g_object_set_data(G_OBJECT(reveal), "first", first);
        g_object_set_data(G_OBJECT(reveal), "second", second);
        g_signal_connect(reveal, "toggled", G_CALLBACK(+[](GtkToggleButton* button, gpointer) {
                             bool visible = gtk_toggle_button_get_active(button);
                             gtk_entry_set_visibility(
                                 GTK_ENTRY(g_object_get_data(G_OBJECT(button), "first")), visible);
                             gtk_entry_set_visibility(
                                 GTK_ENTRY(g_object_get_data(G_OBJECT(button), "second")), visible);
                         }),
                         nullptr);
        gtk_box_pack_start(GTK_BOX(box), reveal, false, false, 0);
        gtk_widget_show_all(dialog);
        while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
            string value = gtk_entry_get_text(GTK_ENTRY(first));
            SecretGuard valueGuard(value);
            try {
                validateNewPassword(value);
                if (value != gtk_entry_get_text(GTK_ENTRY(second)))
                    throw runtime_error("Пароли не совпадают.");
                client->changePassword(value);
                OPENSSL_cleanse(value.data(), value.size());
                notify(GTK_WINDOW(dialog), "Пароль изменён.");
                changed = true;
                break;
            } catch (const exception& e) {
                OPENSSL_cleanse(value.data(), value.size());
                notify(GTK_WINDOW(dialog), e.what(), true);
            }
        }
        gtk_widget_destroy(dialog);
        if (changed)
            lockSession();
    }

    void search() {
        GtkWidget* dialog = gtk_dialog_new_with_buttons(
            "Найти вклад", GTK_WINDOW(window), GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL,
            "Найти", GTK_RESPONSE_ACCEPT, nullptr);
        GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
        setMargins(box, 20);
        gtk_box_pack_start(GTK_BOX(box), textLabel("Номер вклада (20 цифр)"), false, false, 8);
        GtkWidget* entry = gtk_entry_new();
        gtk_box_pack_start(GTK_BOX(box), entry, false, false, 8);
        gtk_widget_show_all(dialog);
        if (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
            string account = gtk_entry_get_text(GTK_ENTRY(entry));
            bool found = false;
            try {
                Deposit d;
                if (client->find(account, d)) {
                    notify(GTK_WINDOW(dialog), d.owner + "\nВклад " + d.account +
                                                   "\nСумма: " + money(d.kopecks) + " ₽");
                    found = true;
                }
            } catch (...) {
                gtk_widget_destroy(dialog);
                throw;
            }
            if (!found)
                notify(GTK_WINDOW(dialog), "Вклад не найден.");
        }
        gtk_widget_destroy(dialog);
    }

    void refresh() {
#ifdef BANKVAULT_OFFLINE
        if (waitingForDatabase())
            return;
#endif
        deposits = viewingExport ? client->selected() : client->list();
        if (browseOptions.order != BrowseOrder::Original) {
            bool descending = browseOptions.order == BrowseOrder::Descending;
            stable_sort(deposits.begin(), deposits.end(),
                        [descending](const Deposit& a, const Deposit& b) {
                            if (a.kopecks == b.kopecks)
                                return a.account < b.account;
                            return descending ? a.kopecks > b.kopecks : a.kopecks < b.kopecks;
                        });
        }
        gtk_list_store_clear(rows);
        visibleAccounts.clear();
        size_t shown = 0;
        for (const auto& d : deposits) {
            if (browseOptions.minimumEnabled && d.kopecks < browseOptions.minimumKopecks)
                continue;
            ++shown;
            visibleAccounts.push_back(d.account);
            GtkTreeIter iter;
            gtk_list_store_append(rows, &iter);
            string amount = money(d.kopecks), rate = money(d.rateBasisPoints) + "%",
                   months = termLabel(d.months);
            string displayedAccount =
                showNumbers ? d.account : string("•••• •••• •••• •••• ") + d.account.substr(16);
            gtk_list_store_set(rows, &iter, 0, displayedAccount.c_str(), 1, d.owner.c_str(), 2,
                               d.product.c_str(), 3, d.opened.c_str(), 4, amount.c_str(), 5,
                               rate.c_str(), 6, months.c_str(), -1);
        }
        if (count && shown == 0) {
            const bool filtered = viewingExport || browseOptions.minimumEnabled;
            gtk_label_set_text(GTK_LABEL(count),
                               filtered ? "По заданному условию вклады не найдены" : "База пуста");
            return;
        }
        if (count)
            gtk_label_set_text(GTK_LABEL(count), ((viewingExport ? "Выборка • " : "Портфель • ") +
                                                  string("показано записей: ") + to_string(shown))
                                                     .c_str());
    }

    Deposit selected() {
        GtkTreeModel* model = nullptr;
        GtkTreeIter iter;
        if (!gtk_tree_selection_get_selected(gtk_tree_view_get_selection(GTK_TREE_VIEW(table)),
                                             &model, &iter))
            throw runtime_error("Выберите вклад.");
        GtkTreePath* path = gtk_tree_model_get_path(model, &iter);
        int* indices = gtk_tree_path_get_indices(path);
        int index = indices ? indices[0] : -1;
        gtk_tree_path_free(path);
        if (index < 0 || static_cast<size_t>(index) >= visibleAccounts.size())
            throw runtime_error("Обновите список вкладов.");
        string account = visibleAccounts[index];
        for (const auto& d : deposits)
            if (d.account == account)
                return d;
        throw runtime_error("Вклад не найден. Обновите список.");
    }

    void action(int action) {
        if (exiting || locking)
            return;
        lastActivity = chrono::steady_clock::now();
        try {
#ifdef BANKVAULT_OFFLINE
            if (action == 23) {
                client->createDatabase();
                refresh();
                notify(GTK_WINDOW(window), "База создана");
                return;
            }
#endif
            if (action == 14) {
                client->revealNumbers(!showNumbers);
                showNumbers = !showNumbers;
                if (revealButton)
                    gtk_button_set_label(GTK_BUTTON(revealButton),
                                         showNumbers ? "Скрыть номера" : "Показать номера");
                refresh();
                return;
            }
            if (action == 15) {
                showSecurityText(GTK_WINDOW(window), "История операций по вкладам",
                                 client->history());
                return;
            }
            if (action == 16) {
                showSecurityText(GTK_WINDOW(window), "Журнал безопасности", client->journal());
                return;
            }
            if (action == 17) {
                configureMfa();
                return;
            }
            if (action == 18 || action == 19) {
                backup(action == 19);
                return;
            }
            if (action == 20) {
                if (confirm(GTK_WINDOW(window),
                            "Сменить ключ шифрования? Программа перешифрует все вклады и выборки. "
                            "После завершения потребуется повторный вход.") &&
                    confirmIdentity(*client, GTK_WINDOW(window))) {
                    client->rotateKey();
                    notify(GTK_WINDOW(window), "Ключ изменён, целостность данных проверена.");
                    lockSession();
                }
                return;
            }
            if (action == 21) {
                statementPdf();
                return;
            }
            if (action == 22) {
                lockSession();
                return;
            }
            if (action == 0) {
                refresh();
                return;
            }
            if (action == 4) {
                saveRecovery();
                return;
            }
            if (action == 7) {
                changePassword();
                return;
            }
            if (action == 5) {
                if (requestBrowseOptions(GTK_WINDOW(window), browseOptions))
                    refresh();
                return;
            }
            if (action == 6) {
                Deposit d = selected();
                notify(GTK_WINDOW(window),
                       d.months ? "Доход за срок: " + money(projectedInterest(d)) + " ₽"
                                : "Оценка за месяц: " + money(projectedInterest(d)) +
                                      " ₽\nПри неизменной сумме и ставке за 1/12 года.");
                return;
            }
            if (action == 8) {
                BrowseOptions selection;
                selection.minimumEnabled = true;
                if (requestBrowseOptions(GTK_WINDOW(window), selection) &&
                    confirm(GTK_WINDOW(window),
                            "Сохранить выборку? Предыдущая выборка будет заменена.")) {
                    size_t n = client->exportMinimum(
                        selection.minimumEnabled ? selection.minimumKopecks : 0);
                    notify(GTK_WINDOW(window),
                           n == 0 ? "По заданному условию вклады не найдены"
                                  : "Во второй файл сохранено записей: " + to_string(n));
                }
                return;
            }
            if (action == 9) {
                client->selected();
                viewingExport = true;
                browseOptions = {};
                refresh();
                return;
            }
            if (action == 10) {
                viewingExport = false;
                browseOptions = {};
                refresh();
                return;
            }
            if (action == 11) {
                client->verify();
                notify(GTK_WINDOW(window), "Целостность базы подтверждена.");
                return;
            }
            if (action == 12) {
                search();
                return;
            }
            if (action == 13) {
                showMaturities(GTK_WINDOW(window), client->list());
                return;
            }
            if (viewingExport)
                throw runtime_error("Для изменения выберите «Вклады и счета».");
            if (admin)
                throw runtime_error("Изменение вкладов доступно в личном кабинете владельца.");
            if (action == 1) {
                Deposit d;
                requestDeposit(GTK_WINDOW(window), d, {}, false, [&](const Deposit& value) {
                    client->add(value);
                });
            } else if (action == 2) {
                Deposit d = selected();
                requestDeposit(GTK_WINDOW(window), d, {}, true, [&](const Deposit& value) {
                    string preview =
                        "Сохранить изменения вклада?\n\nСумма: " + money(d.kopecks) + " → " +
                        money(value.kopecks) + " ₽\nСтавка: " + money(d.rateBasisPoints) + " → " +
                        money(value.rateBasisPoints) + "%\nСрок: " + termLabel(d.months) + " → " +
                        termLabel(value.months) + "\nПродукт: " + d.product + " → " +
                        value.product + "\nДата: " + d.opened + " → " + value.opened +
                        "\nВкладчик: " + d.owner + " → " + value.owner;
                    if (!confirm(GTK_WINDOW(window), preview) ||
                        !confirmIdentity(*client, GTK_WINDOW(window)))
                        throw runtime_error(
                            "Изменение отменено. Введённые данные сохранены в форме.");
                    client->update(value);
                });
            } else if (action == 3) {
                Deposit d = selected();
                if (confirm(GTK_WINDOW(window), "Удалить вклад " + d.account +
                                                    "?\nВкладчик: " + d.owner +
                                                    "\nСумма: " + money(d.kopecks) + " ₽") &&
                    confirmIdentity(*client, GTK_WINDOW(window)))
                    client->erase(d.account);
            }
            if (!exiting)
                refresh();
        } catch (const exception& e) {
            if (exiting)
                return;
            if (client->isLocked() || string(e.what()).find("MFA_REQUIRED:") == 0)
                lockSession();
            else
                notify(GTK_WINDOW(window), e.what(), true);
        }
    }
};

unique_ptr<DesktopSession> login(DesktopSource storage, bool& isAdmin) {
    DesktopSession probe(storage, "", "");
    bool setup = !probe.hasAdmin();
    GtkWidget* dialog = gtk_dialog_new_with_buttons(
        "Сейф вкладов (BankVault) — вход", nullptr, GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL,
        setup ? "Создать администратора" : "Войти", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 540, 430);
    GtkWidget* box = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    setMargins(box, 24);
    gtk_box_set_spacing(GTK_BOX(box), 12);
    gtk_style_context_add_class(gtk_widget_get_style_context(box), "dialog-card");
    gtk_box_pack_start(GTK_BOX(box), textLabel("Сейф вкладов", "brand"), false, false, 0);
    GtkWidget* heading =
        textLabel(setup ? "Первичная настройка администратора" : "Вход в приложение", "title");
    gtk_box_pack_start(GTK_BOX(box), heading, false, false, 0);
    GtkWidget* adminNotice =
        textLabel(setup ? "Создайте личный пароль администратора. Обычные пользователи будут "
                          "регистрироваться отдельно."
                        : "Введите отдельные логин и личный пароль администратора. Учётная запись "
                          "пользователя здесь не подойдёт.",
                  "muted");
    gtk_label_set_line_wrap(GTK_LABEL(adminNotice), true);
    gtk_label_set_max_width_chars(GTK_LABEL(adminNotice), 44);
    gtk_box_pack_start(GTK_BOX(box), adminNotice, false, false, 0);
    gtk_box_pack_start(GTK_BOX(box), textLabel("Логин (фамилия, имя, отчество)"), false, false, 0);
    GtkWidget* name = gtk_entry_new();
    gtk_box_pack_start(GTK_BOX(box), name, false, false, 0);
    gtk_entry_set_max_length(GTK_ENTRY(name), 60);
    gtk_entry_set_placeholder_text(GTK_ENTRY(name), "Введите фамилию, имя и отчество");
    GtkWidget* loginHint = textLabel(
        "Фамилия, имя и отчество с заглавных букв, через один пробел. Без цифр и других знаков.",
        "muted");
    gtk_label_set_line_wrap(GTK_LABEL(loginHint), true);
    gtk_label_set_max_width_chars(GTK_LABEL(loginHint), 44);
    gtk_box_pack_start(GTK_BOX(box), loginHint, false, false, 0);
    GtkWidget* passwordLabel =
        textLabel(setup ? "Пароль (8–16 символов, буквы и цифры)" : "Пароль");
    gtk_box_pack_start(GTK_BOX(box), passwordLabel, false, false, 0);
    GtkWidget* secret = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(secret), false);
    gtk_box_pack_start(GTK_BOX(box), secret, false, false, 0);
    gtk_entry_set_max_length(GTK_ENTRY(secret), setup ? 16 : 256);
    GtkWidget* repeatLabel = textLabel("Повторите пароль");
    GtkWidget* repeat = gtk_entry_new();
    gtk_entry_set_visibility(GTK_ENTRY(repeat), false);
    gtk_entry_set_max_length(GTK_ENTRY(repeat), 16);
    gtk_box_pack_start(GTK_BOX(box), repeatLabel, false, false, 0);
    gtk_box_pack_start(GTK_BOX(box), repeat, false, false, 0);
    GtkWidget* showPassword = gtk_check_button_new_with_label("Показать пароль");
    g_object_set_data(G_OBJECT(showPassword), "first-entry", secret);
    g_object_set_data(G_OBJECT(showPassword), "second-entry", repeat);
    g_signal_connect(
        showPassword, "toggled", G_CALLBACK(+[](GtkToggleButton* toggle, gpointer) {
            bool visible = gtk_toggle_button_get_active(toggle);
            gtk_entry_set_visibility(GTK_ENTRY(g_object_get_data(G_OBJECT(toggle), "first-entry")),
                                     visible);
            gtk_entry_set_visibility(GTK_ENTRY(g_object_get_data(G_OBJECT(toggle), "second-entry")),
                                     visible);
        }),
        nullptr);
    GtkWidget* forgot = nullptr;
    GtkWidget* registration = nullptr;
    if (!setup) {
        forgot = gtk_button_new_with_label("Забыли пароль?");
        registration = gtk_button_new_with_label("Зарегистрироваться");
        gtk_box_pack_start(GTK_BOX(box), forgot, false, false, 0);
        gtk_box_pack_start(GTK_BOX(box), registration, false, false, 0);
        g_signal_connect(forgot, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                             gtk_dialog_response(GTK_DIALOG(d), 102);
                         }),
                         dialog);
        g_signal_connect(registration, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                             gtk_dialog_response(GTK_DIALOG(d), 101);
                         }),
                         dialog);
    }
    gtk_box_pack_start(GTK_BOX(box), showPassword, false, false, 0);
    GtkWidget* role = gtk_toggle_button_new_with_label("Войти как администратор");
    gtk_box_pack_start(GTK_BOX(box), role, false, false, 0);
    GtkWidget* back = gtk_button_new_with_label("Вернуться ко входу");
    gtk_box_pack_start(GTK_BOX(box), back, false, false, 0);
    g_signal_connect(back, "clicked", G_CALLBACK(+[](GtkButton*, gpointer d) {
                         gtk_dialog_response(GTK_DIALOG(d), 103);
                     }),
                     dialog);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    for (GtkWidget* entry : {name, secret, repeat})
        gtk_entry_set_activates_default(GTK_ENTRY(entry), true);
    gtk_widget_show_all(dialog);
    gtk_widget_set_visible(repeatLabel, setup);
    gtk_widget_set_visible(repeat, setup);
    gtk_widget_set_visible(role, !setup);
    gtk_widget_set_visible(loginHint, setup);
    gtk_widget_hide(back);
    gtk_window_resize(GTK_WINDOW(dialog), 540, 1);
    bool registering = false, recovering = false;
    function<void()> refreshRole = [&]() {
        bool adminMode = setup || gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(role));
        gtk_label_set_text(GTK_LABEL(heading),
                           setup         ? "Первичная настройка администратора"
                           : registering ? "Регистрация"
                           : recovering  ? (adminMode ? "Восстановление доступа администратора"
                                                      : "Восстановление доступа")
                           : adminMode   ? "Вход администратора"
                                         : "Вход в приложение");
        gtk_label_set_text(GTK_LABEL(passwordLabel),
                           recovering    ? "Новый пароль (8–16 символов, буквы и цифры)"
                           : setup       ? "Пароль администратора (8–16 символов, буквы и цифры)"
                           : registering ? "Пароль (8–16 символов, буквы и цифры)"
                           : adminMode   ? "Пароль администратора"
                                         : "Пароль");
        gtk_button_set_label(GTK_BUTTON(role),
                             adminMode ? "Войти как пользователь" : "Войти как администратор");
        gtk_widget_set_visible(adminNotice, adminMode && !registering);
        if (registration)
            gtk_widget_set_visible(registration, !adminMode && !registering && !recovering);
    };
    function<void()> changeRole = [&]() {
        refreshRole();
        gtk_entry_set_text(GTK_ENTRY(secret), "");
        gtk_entry_set_text(GTK_ENTRY(repeat), "");
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(showPassword), false);
        gtk_window_resize(GTK_WINDOW(dialog), 540, 1);
        gtk_widget_grab_focus(secret);
    };
    g_signal_connect(role, "toggled", G_CALLBACK(+[](GtkToggleButton*, gpointer data) {
                         (*static_cast<function<void()>*>(data))();
                     }),
                     &changeRole);
    auto setMode = [&](bool registrationMode, bool recoveryMode) {
        registering = registrationMode;
        recovering = recoveryMode;
        if (registering)
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(role), false);
        refreshRole();
        gtk_button_set_label(
            GTK_BUTTON(gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT)),
            setup         ? "Создать администратора"
            : registering ? "Создать учётную запись"
            : recovering  ? "Восстановить доступ"
                          : "Войти");
        gtk_widget_set_visible(loginHint, setup || registering);
        gtk_widget_set_visible(repeatLabel, setup || registering || recovering);
        gtk_widget_set_visible(repeat, setup || registering || recovering);
        gtk_widget_set_visible(role, !setup && !registering);
        gtk_widget_set_visible(back, !setup && (registering || recovering));
        if (forgot)
            gtk_widget_set_visible(forgot, !registering && !recovering);
        gtk_entry_set_text(GTK_ENTRY(secret), "");
        gtk_entry_set_text(GTK_ENTRY(repeat), "");
        gtk_entry_set_max_length(GTK_ENTRY(secret), setup || registering || recovering ? 16 : 256);
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(showPassword), false);
        gtk_window_resize(GTK_WINDOW(dialog), 540, 1);
        gtk_widget_grab_focus(name);
    };
    refreshRole();
    unique_ptr<DesktopSession> result;
    while (true) {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        if (response == 103) {
            setMode(false, false);
            continue;
        }
        if (response != GTK_RESPONSE_ACCEPT && response != 101 && response != 102)
            break;
        if (response == 101 && !registering) {
            setMode(true, false);
            continue;
        }
        if (response == 102 && !recovering) {
            setMode(false, true);
            continue;
        }
        if (recovering)
            response = 102;
        try {
            string username = gtk_entry_get_text(GTK_ENTRY(name)),
                   password = gtk_entry_get_text(GTK_ENTRY(secret));
            SecretGuard passwordGuard(password);
            if (response == 102) {
                validateNewPassword(password);
                if (password != gtk_entry_get_text(GTK_ENTRY(repeat)))
                    throw runtime_error("Пароли не совпадают.");
                GtkWidget* chooser = gtk_file_chooser_dialog_new(
                    "Выберите ключ восстановления", GTK_WINDOW(dialog),
                    GTK_FILE_CHOOSER_ACTION_OPEN, "Отмена", GTK_RESPONSE_CANCEL, "Открыть",
                    GTK_RESPONSE_ACCEPT, nullptr);
                char* path = gtk_dialog_run(GTK_DIALOG(chooser)) == GTK_RESPONSE_ACCEPT
                                 ? gtk_file_chooser_get_filename(GTK_FILE_CHOOSER(chooser))
                                 : nullptr;
                gtk_widget_destroy(chooser);
                if (!path)
                    continue;
                ifstream file(path, ios::binary);
                g_free(path);
                string token(32, '\0');
                file.read(token.data(), token.size());
                SecretGuard tokenGuard(token);
                if (!file || file.peek() != EOF)
                    throw runtime_error("Некорректный файл ключа.");
                DesktopSession recovery(storage, username, password,
                                        gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(role)));
                recovery.restorePassword(token);
                OPENSSL_cleanse(token.data(), token.size());
                notify(GTK_WINDOW(dialog), "Пароль изменён. Теперь можно войти.");
                setMode(false, false);
                continue;
            }
            if (setup || registering) {
                validateNewLogin(username);
                validateNewPassword(password);
            }
            if ((setup || registering) && password != gtk_entry_get_text(GTK_ENTRY(repeat)))
                throw runtime_error("Пароли не совпадают.");
            isAdmin =
                setup || (!registering && gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(role)));
            auto next = make_unique<DesktopSession>(storage, username, password, isAdmin);
            if (setup)
                next->setupAdmin();
            else if (registering)
                next->registerClient();
            authenticateWithCode(*next, GTK_WINDOW(dialog));
            result = move(next);
            break;
        } catch (const exception& e) {
            notify(GTK_WINDOW(dialog), e.what(), true);
        }
    }
    gtk_entry_set_text(GTK_ENTRY(secret), "");
    gtk_entry_set_text(GTK_ENTRY(repeat), "");
    gtk_widget_destroy(dialog);
    return result;
}
}

int main(int argc, char** argv) {
#ifdef BANKVAULT_OFFLINE
    if (argc > 2 || (argc == 2 && string(argv[1]) != "--demo"))
        return 1;
#else
    if (argc != 2)
        return 1;
#endif
    if (!gtk_init_check(nullptr, nullptr))
        return 1;
    installAppearance();
    gtk_window_set_default_icon_from_file("assets/bankvault.svg", nullptr);
    try {
#ifdef BANKVAULT_OFFLINE
        LocalVault vault(LocalVault::profile(argc == 2));
        DesktopSource storage = vault.store();
#else
        const filesystem::path storage = argv[1];
#endif
        Window state;
        state.client = login(storage, state.admin);
        if (!state.client)
            return 0;
        state.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
        gtk_window_set_title(GTK_WINDOW(state.window),
                             "Сейф вкладов (BankVault) — управление вкладами");
        gtk_window_set_default_size(GTK_WINDOW(state.window), 1360, 900);
        gtk_window_set_position(GTK_WINDOW(state.window), GTK_WIN_POS_CENTER);
        g_signal_connect(state.window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {
                             gtk_main_quit();
                         }),
                         nullptr);
        GtkWidget* root = verticalBox(0);
        gtk_container_add(GTK_CONTAINER(state.window), root);
        GtkWidget* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
        setMargins(header, 24);
        gtk_style_context_add_class(gtk_widget_get_style_context(header), "topbar");
        GtkWidget* branding = verticalBox(4);
        gtk_box_pack_start(GTK_BOX(branding), textLabel("Сейф вкладов", "brand"), false, false, 0);
        gtk_box_pack_start(GTK_BOX(branding), textLabel("Вклады и клиенты", "muted"), false, false,
                           0);
        gtk_box_pack_start(GTK_BOX(header), branding, true, true, 0);
        gtk_box_pack_start(
            GTK_BOX(header),
            textLabel(state.admin ? "Рабочее пространство • Администратор" : "Личный кабинет",
                      "secure"),
            false, false, 0);
        gtk_box_pack_start(GTK_BOX(header), themeSwitch(), false, false, 0);
        gtk_box_pack_start(GTK_BOX(root), header, false, false, 0);
        GtkWidget* body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
        gtk_box_pack_start(GTK_BOX(root), body, true, true, 0);
        GtkWidget* buttons = verticalBox(7);
        gtk_widget_set_size_request(buttons, 225, -1);
        gtk_style_context_add_class(gtk_widget_get_style_context(buttons), "sidebar");
        auto addButton = [&](const char* label, int action) {
            GtkWidget* button = gtk_button_new_with_label(label);
            g_object_set_data(G_OBJECT(button), "action", GINT_TO_POINTER(action));
            g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer data) {
                                 static_cast<Window*>(data)->action(GPOINTER_TO_INT(
                                     g_object_get_data(G_OBJECT(button), "action")));
                             }),
                             &state);
            gtk_box_pack_start(GTK_BOX(buttons), button, false, false, 0);
            if (action == 14)
                state.revealButton = button;
#ifdef BANKVAULT_OFFLINE
            if (action != 0 && action != 4 && action != 7 && action != 17 && action != 22)
                state.recordButtons.push_back(button);
#endif
        };
        gtk_box_pack_start(GTK_BOX(buttons), textLabel("УПРАВЛЕНИЕ", "muted"), false, false, 0);
#ifdef BANKVAULT_OFFLINE
        state.setupDatabaseControls(GTK_BOX(buttons));
#endif
        if (!state.admin) {
            addButton("Добавить вклад", 1);
            addButton("Изменить вклад", 2);
            addButton("Удалить вклад", 3);
        }
        addButton("Найти вклад", 12);
        addButton("Обновить список", 0);
        gtk_box_pack_start(GTK_BOX(buttons), textLabel("ПРЕДСТАВЛЕНИЕ", "muted"), false, false, 0);
        addButton("Сортировка и фильтр", 5);
        addButton("Рассчитать доход", 6);
        addButton("Сформировать выборку", 8);
        addButton("Открыть выборку", 9);
        addButton("Вклады и счета", 10);
        addButton("Сроки вкладов", 13);
        addButton("Показать номера", 14);
        addButton("История операций", 15);
        addButton("Выписка в PDF", 21);
        gtk_box_pack_start(GTK_BOX(buttons), textLabel("БЕЗОПАСНОСТЬ", "muted"), false, false, 0);
        addButton("Ключ восстановления", 4);
        addButton("Сменить пароль", 7);
        addButton("Проверить целостность", 11);
        addButton("Второй фактор входа", 17);
        addButton("Заблокировать", 22);
        if (state.admin) {
            addButton("Журнал безопасности", 16);
            addButton("Создать резервную копию", 18);
            addButton("Восстановить копию", 19);
            addButton("Сменить ключ шифрования", 20);
        }
        GtkWidget* navigation = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(navigation), GTK_POLICY_NEVER,
                                       GTK_POLICY_AUTOMATIC);
        gtk_container_add(GTK_CONTAINER(navigation), buttons);
        gtk_box_pack_start(GTK_BOX(body), navigation, false, false, 0);
        GtkWidget* content = verticalBox(16);
        gtk_widget_set_margin_end(content, 24);
        gtk_widget_set_margin_bottom(content, 24);
        gtk_box_pack_start(GTK_BOX(body), content, true, true, 0);
        GtkWidget* overview = verticalBox(9);
        gtk_style_context_add_class(gtk_widget_get_style_context(overview), "portfolio-card");
        gtk_box_pack_start(GTK_BOX(overview), textLabel("Вклады и счета", "title"), false, false,
                           0);
        state.count = textLabel("", "muted");
        gtk_box_pack_start(GTK_BOX(overview), state.count, false, false, 0);
        gtk_box_pack_start(GTK_BOX(content), overview, false, false, 0);
        state.rows = gtk_list_store_new(7, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                        G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
        state.table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(state.rows));
        const char* titles[] = {"Номер",    "Вкладчик", "Продукт", "Открыт",
                                "Сумма, ₽", "Ставка",   "Срок"};
        for (int i = 0; i < 7; ++i)
            gtk_tree_view_append_column(
                GTK_TREE_VIEW(state.table),
                gtk_tree_view_column_new_with_attributes(titles[i], gtk_cell_renderer_text_new(),
                                                         "text", i, nullptr));
        GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
        gtk_container_add(GTK_CONTAINER(scroll), state.table);
        gtk_style_context_add_class(gtk_widget_get_style_context(scroll), "deposit-list");
        gtk_box_pack_start(GTK_BOX(content), scroll, true, true, 0);
        state.refresh();
        gtk_widget_show_all(state.window);
        gdk_event_handler_set(
            +[](GdkEvent* event, gpointer data) {
                auto* s = static_cast<Window*>(data);
                if (event->type == GDK_KEY_PRESS || event->type == GDK_BUTTON_PRESS ||
                    event->type == GDK_MOTION_NOTIFY || event->type == GDK_SCROLL ||
                    event->type == GDK_TOUCH_BEGIN)
                    s->lastActivity = chrono::steady_clock::now();
                gtk_main_do_event(event);
            },
            &state, nullptr);
        guint idleTimer = g_timeout_add_seconds(
            1,
            +[](gpointer data) -> gboolean {
                auto* s = static_cast<Window*>(data);
                if (s->exiting)
                    return G_SOURCE_CONTINUE;
                if (!s->locking &&
                    chrono::steady_clock::now() - s->lastActivity >= chrono::minutes(5))
                    s->lockSession();
                return G_SOURCE_CONTINUE;
            },
            &state);
        gtk_main();
        g_source_remove(idleTimer);
        state.client->lock();
        gdk_event_handler_set(
            +[](GdkEvent* event, gpointer) {
                gtk_main_do_event(event);
            },
            nullptr, nullptr);
        g_object_unref(state.rows);
    } catch (const exception& e) {
        notify(nullptr, e.what(), true);
        return 1;
    }
    return 0;
}
