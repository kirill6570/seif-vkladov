#include "BankWindow.h"
#include "AccountTools.h"
#include "DepositDialog.h"
#include "GuiSupport.h"
#include "OperationsDialog.h"
#include "Operators.h"
#include <exception>
#include <iostream>
#include <sstream>

using namespace std;

namespace {
void pack(GtkWidget* box, GtkWidget* child, bool expand = false) {
    gtk_box_pack_start(GTK_BOX(box), child, expand, expand, 0);
}
}

BankWindow::BankWindow(const filesystem::path& file, const Key& key, filesystem::path screenshots,
                       bool isOperator)
    : store(file, key), exported(file.parent_path() / "selected.bin", key), database(file),
      demoScreens(move(screenshots)), operatorRole(isOperator), sessionKey(key) {
    window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
    gtk_window_set_title(GTK_WINDOW(window), "Сейф вкладов — управление вкладами");
    gtk_window_set_default_size(GTK_WINDOW(window), 1360, 900);
    gtk_window_set_position(GTK_WINDOW(window), GTK_WIN_POS_CENTER);
    g_signal_connect(window, "destroy", G_CALLBACK(+[](GtkWidget*, gpointer) {
                         gtk_main_quit();
                     }),
                     nullptr);

    GtkWidget* root = verticalBox(0);
    gtk_container_add(GTK_CONTAINER(window), root);
    GtkWidget* header = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 24);
    setMargins(header, 24);
    GtkWidget* heading = verticalBox(4);
    pack(heading, textLabel("Сейф вкладов", "brand"));
    pack(heading, textLabel("Вклады и клиенты", "muted"));
    pack(header, heading, true);
    GtkWidget* identity = verticalBox(6);
    bool client = filesystem::exists(file.parent_path() / "client.role");
    pack(identity, textLabel(client         ? "Личный кабинет"
                             : operatorRole ? "Рабочее пространство • Оператор"
                                            : "Рабочее пространство • Администратор",
                             "secure"));
    pack(header, identity);
    pack(header, themeSwitch());
    gtk_style_context_add_class(gtk_widget_get_style_context(header), "topbar");
    pack(root, header);

    GtkWidget* body = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 20);
    pack(root, body, true);
    GtkWidget* sidebar = verticalBox(7);
    gtk_style_context_add_class(gtk_widget_get_style_context(sidebar), "sidebar");
    gtk_widget_set_size_request(sidebar, 225, -1);
    pack(sidebar, textLabel("УПРАВЛЕНИЕ", "muted"));
    createButton = gtk_button_new_with_label("Создать базу");
    pack(sidebar, createButton);
    editButton = gtk_button_new_with_label("Изменить вклад");
    gtk_widget_set_sensitive(editButton, false);
    pack(sidebar, editButton);
    deleteButton = gtk_button_new_with_label("Удалить вклад");
    gtk_widget_set_sensitive(deleteButton, false);
    pack(sidebar, deleteButton);
    searchButton = gtk_button_new_with_label("Найти вклад");
    gtk_widget_set_sensitive(searchButton, false);
    pack(sidebar, searchButton);
    interestButton = gtk_button_new_with_label("Рассчитать доход");
    gtk_widget_set_sensitive(interestButton, false);
    pack(sidebar, interestButton);
    GtkWidget* refreshButton = gtk_button_new_with_label("Обновить список");
    pack(sidebar, refreshButton);
    auto actionButton = [&](const char* title, WindowAction action) {
        GtkWidget* button = gtk_button_new_with_label(title);
        g_object_set_data(G_OBJECT(button), "action", GINT_TO_POINTER(static_cast<int>(action)));
        g_signal_connect(button, "clicked", G_CALLBACK(+[](GtkButton* button, gpointer self) {
                             auto action = static_cast<WindowAction>(
                                 GPOINTER_TO_INT(g_object_get_data(G_OBJECT(button), "action")));
                             static_cast<BankWindow*>(self)->dispatch(action);
                         }),
                         this);
        pack(sidebar, button);
    };
    pack(sidebar, textLabel("ПРЕДСТАВЛЕНИЕ", "muted"));
    actionButton("Сортировка и фильтр", WindowAction::BrowseDeposits);
    actionButton("Сформировать выборку", WindowAction::ExportDeposits);
    actionButton("Открыть выборку", WindowAction::ViewExport);
    actionButton("Все вклады", WindowAction::ViewDatabase);
    actionButton("Сроки вкладов", WindowAction::ShowMaturities);
    actionButton("Проверить целостность", WindowAction::VerifyIntegrity);
    if (!operatorRole)
        actionButton("Операторы и доступ", WindowAction::ManageOperators);
    if ((!operatorRole || client) && filesystem::exists(file.parent_path() / "account.bin")) {
        actionButton("Ключ восстановления", WindowAction::CreateRecoveryKey);
        actionButton("Сменить пароль", WindowAction::ChangePassword);
    }
    actionButton("Выйти", WindowAction::ExitApplication);
    GtkWidget* navigation = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(navigation), GTK_POLICY_NEVER,
                                   GTK_POLICY_AUTOMATIC);
    gtk_container_add(GTK_CONTAINER(navigation), sidebar);
    pack(body, navigation);

    GtkWidget* content = verticalBox(16);
    gtk_widget_set_margin_end(content, 24);
    gtk_widget_set_margin_bottom(content, 24);
    pack(body, content, true);
    GtkWidget* toolbar = gtk_box_new(GTK_ORIENTATION_HORIZONTAL, 16);
    pack(toolbar, textLabel("Банковские вклады", "title"), true);
    addButton = gtk_button_new_with_label("+ Новый вклад");
    gtk_style_context_add_class(gtk_widget_get_style_context(addButton), "suggested-action");
    pack(toolbar, addButton);
    GtkWidget* overview = verticalBox(9);
    gtk_style_context_add_class(gtk_widget_get_style_context(overview), "portfolio-card");
    pack(overview, toolbar);
    pack(content, overview);
    count = textLabel("Записей: 0", "muted");
    pack(overview, count);

    rows = gtk_list_store_new(7, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                              G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
    table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(rows));
    const char* names[] = {"Номер вклада", "Вкладчик", "Продукт", "Открыт",
                           "Сумма, ₽",     "Ставка",   "Срок"};
    for (int i = 0; i < 7; ++i) {
        GtkCellRenderer* renderer = gtk_cell_renderer_text_new();
        GtkTreeViewColumn* column =
            gtk_tree_view_column_new_with_attributes(names[i], renderer, "text", i, nullptr);
        gtk_tree_view_column_set_resizable(column, true);
        gtk_tree_view_append_column(GTK_TREE_VIEW(table), column);
    }
    GtkWidget* scroll = gtk_scrolled_window_new(nullptr, nullptr);
    gtk_scrolled_window_set_policy(GTK_SCROLLED_WINDOW(scroll), GTK_POLICY_AUTOMATIC,
                                   GTK_POLICY_AUTOMATIC);
    gtk_widget_set_size_request(scroll, 880, 380);
    gtk_container_add(GTK_CONTAINER(scroll), table);
    gtk_style_context_add_class(gtk_widget_get_style_context(scroll), "deposit-list");
    pack(content, scroll, true);
    status = textLabel("", "status");
    pack(content, status);

    g_signal_connect(createButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::CreateDatabase);
                     }),
                     this);
    g_signal_connect(addButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::AddDeposit);
                     }),
                     this);
    g_signal_connect(editButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::EditDeposit);
                     }),
                     this);
    g_signal_connect(deleteButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::DeleteDeposit);
                     }),
                     this);
    g_signal_connect(searchButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::SearchDeposit);
                     }),
                     this);
    g_signal_connect(interestButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::CalculateInterest);
                     }),
                     this);
    g_signal_connect(refreshButton, "clicked", G_CALLBACK(+[](GtkButton*, gpointer self) {
                         static_cast<BankWindow*>(self)->dispatch(WindowAction::RefreshDeposits);
                     }),
                     this);
    g_signal_connect(gtk_tree_view_get_selection(GTK_TREE_VIEW(table)), "changed",
                     G_CALLBACK(+[](GtkTreeSelection*, gpointer self) {
                         static_cast<BankWindow*>(self)->updateSelectionButtons();
                     }),
                     this);
    if (filesystem::exists(database)) {
        refresh();
    } else {
        gtk_widget_set_sensitive(addButton, false);
        setStatus("База ещё не создана. Нажмите «Создать базу».");
    }
}

BankWindow::~BankWindow() {
    clearKey(sessionKey);
    g_object_unref(rows);
}

void BankWindow::setStatus(const string& text) {
    gtk_label_set_text(GTK_LABEL(status), text.c_str());
}

void BankWindow::appendRow(const Deposit& deposit) {
    GtkTreeIter row;
    gtk_list_store_append(rows, &row);
    string amount = money(deposit.kopecks);
    string rate = money(deposit.rateBasisPoints) + "%";
    string months = termLabel(deposit.months);
    gtk_list_store_set(rows, &row, 0, deposit.account.c_str(), 1, deposit.owner.c_str(), 2,
                       deposit.product.c_str(), 3, deposit.opened.c_str(), 4, amount.c_str(), 5,
                       rate.c_str(), 6, months.c_str(), -1);
}

void BankWindow::updateSelectionButtons() {
    GtkTreeSelection* selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(table));
    bool selected = !viewingExport && gtk_tree_selection_get_selected(selection, nullptr, nullptr);
    gtk_widget_set_sensitive(editButton, selected);
    gtk_widget_set_sensitive(deleteButton, selected);
}

bool BankWindow::selectedDeposit(Deposit& deposit) {
    GtkTreeModel* model = nullptr;
    GtkTreeIter row;
    GtkTreeSelection* selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(table));
    if (!gtk_tree_selection_get_selected(selection, &model, &row)) {
        setStatus("Выберите вклад в списке.");
        return false;
    }
    gchar* account = nullptr;
    gtk_tree_model_get(model, &row, 0, &account, -1);
    string number = account ? account : "";
    g_free(account);
    if (!store.find(number, deposit)) {
        throw runtime_error("Вклад не найден. Обновите список.");
    }
    return true;
}

void BankWindow::refresh() {
    gtk_list_store_clear(rows);
    size_t total = 0;
    uint64_t sum = 0;
    try {
        total = browseDeposits(viewingExport ? exported : store, browseOptions,
                               [&](const Deposit& deposit) {
                                   appendRow(deposit);
                                   sum += deposit.kopecks;
                               });
    } catch (...) {
        gtk_list_store_clear(rows);
        gtk_label_set_text(GTK_LABEL(count), "Список недоступен");
        gtk_widget_set_sensitive(addButton, false);
        gtk_widget_set_sensitive(searchButton, false);
        gtk_widget_set_sensitive(interestButton, false);
        throw;
    }
    gtk_label_set_text(GTK_LABEL(count),
                       ((viewingExport ? "Выборка  |  " : "Портфель  |  ") + to_string(total) +
                        " записей  •  " + money(sum) + " ₽" +
                        (browseOptions.minimumEnabled ? "  •  Фильтр активен" : ""))
                           .c_str());
    gtk_widget_set_sensitive(createButton, false);
    gtk_widget_set_sensitive(addButton, !viewingExport);
    gtk_widget_set_sensitive(searchButton, true);
    gtk_widget_set_sensitive(interestButton, true);
    updateSelectionButtons();
    setStatus(total ? "Данные актуальны. Выберите вклад для работы."
                    : "По текущему условию записей нет.");
}

void BankWindow::dispatch(WindowAction action) {
    try {
        switch (action) {
        case WindowAction::CreateDatabase:
            store.create();
            refresh();
            break;
        case WindowAction::AddDeposit: {
            Deposit deposit;
            if (requestDeposit(GTK_WINDOW(window), deposit, demoScreens, false,
                               [&](const Deposit& value) {
                                   store.add(value);
                               })) {
                refresh();
                setStatus("Вклад успешно добавлен.");
            }
            break;
        }
        case WindowAction::EditDeposit: {
            Deposit deposit;
            if (selectedDeposit(deposit) &&
                requestDeposit(GTK_WINDOW(window), deposit, {}, true, [&](const Deposit& value) {
                    store.update(value);
                })) {
                refresh();
                setStatus("Изменения сохранены.");
            }
            break;
        }
        case WindowAction::DeleteDeposit: {
            Deposit deposit;
            if (!selectedDeposit(deposit)) {
                break;
            }
            GtkWidget* confirmation = gtk_message_dialog_new(
                GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_QUESTION, GTK_BUTTONS_NONE,
                "Удалить вклад %s?", deposit.account.c_str());
            gtk_message_dialog_format_secondary_text(GTK_MESSAGE_DIALOG(confirmation),
                                                     "Вкладчик: %s. Это действие нельзя отменить.",
                                                     deposit.owner.c_str());
            gtk_dialog_add_buttons(GTK_DIALOG(confirmation), "Отмена", GTK_RESPONSE_CANCEL,
                                   "Удалить", GTK_RESPONSE_ACCEPT, nullptr);
            int response = gtk_dialog_run(GTK_DIALOG(confirmation));
            gtk_widget_destroy(confirmation);
            if (response == GTK_RESPONSE_ACCEPT) {
                store.erase(deposit.account);
                refresh();
                setStatus("Вклад удалён.");
            }
            break;
        }
        case WindowAction::SearchDeposit:
            showSearchDialog(GTK_WINDOW(window), store);
            break;
        case WindowAction::CalculateInterest:
            showInterestDialog(GTK_WINDOW(window), store);
            break;
        case WindowAction::BrowseDeposits:
            if (requestBrowseOptions(GTK_WINDOW(window), browseOptions))
                refresh();
            break;
        case WindowAction::ExportDeposits: {
            BrowseOptions selection;
            selection.minimumEnabled = true;
            if (!requestBrowseOptions(GTK_WINDOW(window), selection))
                break;
            if (filesystem::exists(database.parent_path() / "selected.bin") &&
                !confirm(GTK_WINDOW(window), "Заменить ранее сохранённую выборку?"))
                break;
            size_t saved =
                store.exportMinimum(database.parent_path() / "selected.bin",
                                    selection.minimumEnabled ? selection.minimumKopecks : 0);
            setStatus("Выборка сохранена. Записей: " + to_string(saved));
            break;
        }
        case WindowAction::ViewExport:
            viewingExport = true;
            browseOptions = BrowseOptions{};
            refresh();
            break;
        case WindowAction::ViewDatabase:
            viewingExport = false;
            browseOptions = BrowseOptions{};
            refresh();
            break;
        case WindowAction::ShowMaturities:
            showMaturities(GTK_WINDOW(window), store);
            break;
        case WindowAction::VerifyIntegrity: {
            bool complete = store.verifyIntegrity();
            if (filesystem::exists(database.parent_path() / "selected.bin")) {
                complete = exported.verifyIntegrity() && complete;
            }
            notify(
                GTK_WINDOW(window),
                complete
                    ? "Целостность файлов подтверждена."
                    : "Записи проверены. Файл старого формата получит общую метку при перезаписи.");
            break;
        }
        case WindowAction::CreateRecoveryKey:
            if (!operatorRole || filesystem::exists(database.parent_path() / "client.role"))
                saveRecoveryKey(GTK_WINDOW(window), database.parent_path(), sessionKey);
            break;
        case WindowAction::ManageOperators:
            if (!operatorRole)
                manageOperators(GTK_WINDOW(window), database.parent_path(), sessionKey);
            break;
        case WindowAction::ChangePassword:
            if (operatorRole && !filesystem::exists(database.parent_path() / "client.role"))
                throw runtime_error("Сотруднику пароль меняет администратор.");
            if (changePassword(GTK_WINDOW(window), database.parent_path()))
                gtk_widget_destroy(window);
            break;
        case WindowAction::ExitApplication:
            gtk_widget_destroy(window);
            break;
        case WindowAction::RefreshDeposits:
            refresh();
            break;
        }
    } catch (const exception& error) {
        setStatus(userErrorMessage(error.what()));
        if (demoScreens.empty()) {
            notify(GTK_WINDOW(window), error.what(), true);
        } else {
            demoFailed = true;
        }
    }
}

void BankWindow::runDemo() {
    gtk_button_clicked(GTK_BUTTON(createButton));
    gtk_button_clicked(GTK_BUTTON(addButton));
    store.add({"00000000000000000002", "Петрова Анна Сергеевна", "Надёжный", "2026-11-30", 5000000,
               850, 6});
    store.add({"00000000000000000003", "Сидоров Алексей Игоревич", "Накопительный", "2026-11-30",
               15000000, 1000, 12});
    refresh();
    Deposit restored;
    if (!store.find("00000000000000000001", restored) || restored.kopecks != 10000000) {
        demoFailed = true;
    }
    enum class DemoStep {
        Portfolio,
        Filter,
        Selected
    };

    struct DemoStage {
        BankWindow* app;
        DemoStep stage = DemoStep::Portfolio;
    };

    auto* sequence = new DemoStage{this, DemoStep::Portfolio};
    g_timeout_add(
        1200,
        [](gpointer data) -> gboolean {
            auto* sequence = static_cast<DemoStage*>(data);
            auto* app = sequence->app;
            try {
                switch (sequence->stage) {
                case DemoStep::Portfolio:
                    sequence->stage = DemoStep::Filter;
                    captureWidget(app->window, app->demoScreens / "03-deposits.png");
                    app->browseOptions = {BrowseOrder::Descending, true, 10000000};
                    app->refresh();
                    return G_SOURCE_CONTINUE;
                case DemoStep::Filter:
                    sequence->stage = DemoStep::Selected;
                    captureWidget(app->window, app->demoScreens / "04-filter.png");
                    app->store.exportMinimum(app->database.parent_path() / "selected.bin",
                                             10000000);
                    app->viewingExport = true;
                    app->browseOptions = BrowseOptions{};
                    app->refresh();
                    return G_SOURCE_CONTINUE;
                case DemoStep::Selected:
                    captureWidget(app->window, app->demoScreens / "05-selected.png");
                    break;
                }
            } catch (const exception& error) {
                cerr << error.what() << '\n';
                app->demoFailed = true;
            }
            gtk_widget_destroy(app->window);
            delete sequence;
            return G_SOURCE_REMOVE;
        },
        sequence);
}

int BankWindow::run() {
    gtk_widget_show_all(window);
    if (!demoScreens.empty()) {
        g_timeout_add(
            400,
            [](gpointer self) -> gboolean {
                static_cast<BankWindow*>(self)->runDemo();
                return G_SOURCE_REMOVE;
            },
            this);
    }
    gtk_main();
    return demoFailed ? 1 : 0;
}
