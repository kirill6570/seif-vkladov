#include "CredentialRules.h"
#define main service_gui_program_main
#include "../gui/ServiceGui.cpp"
#undef main
#include "Crypto.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <sys/stat.h>
#include <iostream>
#include <cstdlib>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = string("Ab7") + temporaryDemoPassword().substr(0, 5);
const std::string testSecret2 = temporaryDemoPassword();
}

using namespace std;
namespace fs = filesystem;
fs::path lockShot;

struct Credentials {
    const char* name;
    const char* password;
    bool admin;
};

struct Registration {
    int step = 0;
    bool invalidRejected = false;
    bool spacingRejected = false;
    bool passwordRejected = false;
    bool visibilityChecked = false;
    bool localized = true;
    fs::path capture;
};

struct Capture {
    Credentials credentials;
    fs::path directory;
    bool prepared = false;
    bool authenticated = false;
    int frames = 0;
};

void captureStable(GtkWidget* widget, const fs::path& file) {
    GtkAllocation allocation;
    gtk_widget_get_allocation(widget, &allocation);
    gtk_widget_size_allocate(widget, &allocation);
    int width = gtk_widget_get_allocated_width(widget),
        height = gtk_widget_get_allocated_height(widget);
    cairo_surface_t* surface = cairo_image_surface_create(CAIRO_FORMAT_ARGB32, width, height);
    cairo_t* context = cairo_create(surface);
    gtk_widget_draw(widget, context);
    cairo_destroy(context);
    GdkPixbuf* image = gdk_pixbuf_get_from_surface(surface, 0, 0, width, height);
    cairo_surface_destroy(surface);
    if (!image || !gdk_pixbuf_save(image, file.c_str(), "png", nullptr, nullptr))
        throw runtime_error("Ошибка снимка окна.");
    g_object_unref(image);
}

void captureScreen(GtkWidget* widget, const fs::path& file) {
    int width = gtk_widget_get_allocated_width(widget),
        height = gtk_widget_get_allocated_height(widget);
    GdkPixbuf* image =
        gdk_pixbuf_get_from_window(gtk_widget_get_window(widget), 0, 0, width, height);
    if (!image || !gdk_pixbuf_save(image, file.c_str(), "png", nullptr, nullptr))
        throw runtime_error("Ошибка снимка окна.");
    g_object_unref(image);
}

gboolean captureDialog(gpointer data) {
    auto* destination = static_cast<fs::path*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* widget = GTK_WIDGET(it->data);
        if (GTK_IS_DIALOG(widget) && gtk_widget_get_visible(widget)) {
            captureStable(widget, *destination);
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CANCEL);
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

void findWidgets(GtkWidget* widget, vector<GtkWidget*>& entries, GtkWidget*& role) {
    if (GTK_IS_ENTRY(widget))
        entries.push_back(widget);
    if (GTK_IS_TOGGLE_BUTTON(widget) && gtk_button_get_label(GTK_BUTTON(widget)) &&
        (string(gtk_button_get_label(GTK_BUTTON(widget))) == "Войти как администратор" ||
         string(gtk_button_get_label(GTK_BUTTON(widget))) == "Войти как пользователь"))
        role = widget;
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* it = children; it; it = it->next)
            findWidgets(GTK_WIDGET(it->data), entries, role);
        g_list_free(children);
    }
}

gboolean submitLogin(gpointer data) {
    auto* credentials = static_cast<Credentials*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* dialog = GTK_WIDGET(it->data);
        if (!GTK_IS_DIALOG(dialog) || !gtk_widget_get_visible(dialog))
            continue;
        vector<GtkWidget*> entries;
        GtkWidget* role = nullptr;
        findWidgets(dialog, entries, role);
        if (entries.size() < 2 || !role)
            continue;
        gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(role), credentials->admin);
        gtk_entry_set_text(GTK_ENTRY(entries[0]), credentials->name);
        gtk_entry_set_text(GTK_ENTRY(entries[1]), credentials->password);
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

gboolean setupAdmin(gpointer) {
    GList* windows = gtk_window_list_toplevels();
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* dialog = GTK_WIDGET(it->data);
        if (!GTK_IS_DIALOG(dialog) || !gtk_widget_get_visible(dialog))
            continue;
        vector<GtkWidget*> entries;
        GtkWidget* role = nullptr;
        findWidgets(dialog, entries, role);
        if (entries.size() < 3)
            continue;
        gtk_entry_set_text(GTK_ENTRY(entries[0]), "Сидоров Сергей Сергеевич");
        gtk_entry_set_text(GTK_ENTRY(entries[1]), testSecret0.c_str());
        gtk_entry_set_text(GTK_ENTRY(entries[2]), testSecret0.c_str());
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

gboolean registerClient(gpointer data) {
    auto* registration = static_cast<Registration*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* dialog = GTK_WIDGET(it->data);
        if (GTK_IS_MESSAGE_DIALOG(dialog) && gtk_widget_get_visible(dialog)) {
            gchar* message = nullptr;
            g_object_get(dialog, "text", &message, nullptr);
            if (message && string(message).find("Цифры") != string::npos)
                registration->invalidRejected = true;
            if (message && string(message).find("количество пробелов") != string::npos)
                registration->spacingRejected = true;
            if (message && string(message).find("от 8 до 16") != string::npos)
                registration->passwordRejected = true;
            GtkWidget* close =
                gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
            registration->localized = registration->localized && close &&
                                      string(gtk_button_get_label(GTK_BUTTON(close))) == "Закрыть";
            g_free(message);
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CLOSE);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
    }
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* dialog = GTK_WIDGET(it->data);
        if (!GTK_IS_DIALOG(dialog) || !gtk_widget_get_visible(dialog))
            continue;
        vector<GtkWidget*> entries;
        GtkWidget* role = nullptr;
        findWidgets(dialog, entries, role);
        if (entries.size() < 3 || !role)
            continue;
        if (registration->step++ == 0) {
            gtk_dialog_response(GTK_DIALOG(dialog), 101);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
        if (registration->step == 2) {
            if (!registration->capture.empty())
                captureStable(dialog, registration->capture);
            gtk_entry_set_text(GTK_ENTRY(entries[0]), "Кирилл12");
            gtk_entry_set_text(GTK_ENTRY(entries[1]), testSecret1.c_str());
            gtk_entry_set_text(GTK_ENTRY(entries[2]), testSecret1.c_str());
            gtk_dialog_response(GTK_DIALOG(dialog), 101);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
        if (registration->step == 3 || registration->step == 4) {
            gtk_entry_set_text(GTK_ENTRY(entries[0]), registration->step == 3
                                                          ? "Иванов  Иван Иванович"
                                                          : "Иванов Иван Иванович");
            gtk_entry_set_text(GTK_ENTRY(entries[1]),
                               registration->step == 4 ? "Short12" : testSecret1.c_str());
            gtk_entry_set_text(GTK_ENTRY(entries[2]),
                               registration->step == 4 ? "Short12" : testSecret1.c_str());
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
        GtkWidget* reveal = nullptr;
        auto findReveal = [&](auto&& self, GtkWidget* widget) -> void {
            if (GTK_IS_CHECK_BUTTON(widget) &&
                string(gtk_button_get_label(GTK_BUTTON(widget))) == "Показать пароль")
                reveal = widget;
            if (!GTK_IS_CONTAINER(widget))
                return;
            GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
            for (GList* child = children; child; child = child->next)
                self(self, GTK_WIDGET(child->data));
            g_list_free(children);
        };
        findReveal(findReveal, dialog);
        if (reveal) {
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(reveal), true);
            registration->visibilityChecked = gtk_entry_get_visibility(GTK_ENTRY(entries[1])) &&
                                              gtk_entry_get_visibility(GTK_ENTRY(entries[2]));
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(reveal), false);
            registration->visibilityChecked = registration->visibilityChecked &&
                                              !gtk_entry_get_visibility(GTK_ENTRY(entries[1])) &&
                                              !gtk_entry_get_visibility(GTK_ENTRY(entries[2]));
        }
        gtk_entry_set_text(GTK_ENTRY(entries[0]), "Иванов Иван Иванович");
        gtk_entry_set_text(GTK_ENTRY(entries[1]), testSecret1.c_str());
        gtk_entry_set_text(GTK_ENTRY(entries[2]), testSecret1.c_str());
        gtk_dialog_response(GTK_DIALOG(dialog), 101);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

struct ActionDriver {
    const char* password;
    bool filled = false, preview = false, passwordEntered = false, deleting = false;
};

gboolean confirmAction(gpointer data) {
    auto* driver = static_cast<ActionDriver*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        auto* w = GTK_WIDGET(item->data);
        if (!GTK_IS_DIALOG(w) || !gtk_widget_get_visible(w))
            continue;
        if (GTK_IS_MESSAGE_DIALOG(w)) {
            gchar* raw = nullptr;
            g_object_get(w, "text", &raw, nullptr);
            string message = raw ? raw : "";
            g_free(raw);
            if (message.find("Сохранить изменения вклада?") == 0) {
                driver->preview = message.find("→") != string::npos;
                gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_YES);
            } else if (message.find("Удалить вклад") == 0) {
                driver->deleting = true;
                gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_YES);
            } else
                gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CLOSE);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
    }
    for (GList* item = windows; item; item = item->next) {
        auto* w = GTK_WIDGET(item->data);
        if (!GTK_IS_DIALOG(w) || !gtk_widget_get_visible(w))
            continue;
        string title =
            gtk_window_get_title(GTK_WINDOW(w)) ? gtk_window_get_title(GTK_WINDOW(w)) : "";
        vector<GtkWidget*> entries;
        GtkWidget* role = nullptr;
        findWidgets(w, entries, role);
        if (title == "Подтверждение действия" && !entries.empty()) {
            gtk_entry_set_text(GTK_ENTRY(entries[0]), driver->password);
            driver->passwordEntered = true;
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_ACCEPT);
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }
        if (!driver->filled && title.find("Изменение") != string::npos && entries.size() == 5) {
            reverse(entries.begin(), entries.end());
            gtk_entry_set_text(GTK_ENTRY(entries[3]), "200,00");
            driver->filled = true;
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_ACCEPT);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

gboolean unlockSession(gpointer data) {
    const char* password = static_cast<const char*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        auto* w = GTK_WIDGET(item->data);
        if (!GTK_IS_DIALOG(w) || !gtk_widget_get_visible(w))
            continue;
        string title =
            gtk_window_get_title(GTK_WINDOW(w)) ? gtk_window_get_title(GTK_WINDOW(w)) : "";
        if (title != "Сеанс заблокирован")
            continue;
        vector<GtkWidget*> entries;
        GtkWidget* role = nullptr;
        findWidgets(w, entries, role);
        if (entries.size() == 1) {
            if (!lockShot.empty())
                captureStable(w, lockShot);
            gtk_entry_set_text(GTK_ENTRY(entries[0]), password);
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_ACCEPT);
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

gboolean captureFlow(gpointer data) {
    auto* capture = static_cast<Capture*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* it = windows; it; it = it->next) {
        GtkWidget* widget = GTK_WIDGET(it->data);
        if (!gtk_widget_get_visible(widget) || !GTK_IS_WINDOW(widget))
            continue;
        if (!capture->authenticated && GTK_IS_DIALOG(widget)) {
            vector<GtkWidget*> entries;
            GtkWidget* role = nullptr;
            findWidgets(widget, entries, role);
            if (entries.size() < 2 || !role)
                continue;
            if (!capture->prepared) {
                gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(role), capture->credentials.admin);
                gtk_entry_set_text(GTK_ENTRY(entries[0]), capture->credentials.name);
                gtk_entry_set_text(GTK_ENTRY(entries[1]), capture->credentials.password);
                capture->prepared = true;
                g_list_free(windows);
                return G_SOURCE_CONTINUE;
            }
            captureStable(widget, capture->directory / (capture->credentials.admin
                                                            ? "server-admin-login.png"
                                                            : "server-client-login.png"));
            capture->authenticated = true;
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_ACCEPT);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
        if (capture->authenticated && !GTK_IS_DIALOG(widget)) {
            if (capture->frames++ < 2) {
                gtk_widget_queue_draw(widget);
                g_list_free(windows);
                return G_SOURCE_CONTINUE;
            }
            captureScreen(widget,
                          capture->directory / (capture->credentials.admin ? "server-admin.png"
                                                                           : "server-client.png"));
            gtk_widget_destroy(widget);
            g_list_free(windows);
            return G_SOURCE_REMOVE;
        }
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

int main(int argc, char** argv) {
    if (argc != 2 && argc != 3)
        return 1;
    if (!gtk_init_check(nullptr, nullptr))
        return 77;
    installAppearance();
    char name[] = "/tmp/bank-gui-XXXXXX";
    char* temp = mkdtemp(name);
    if (!temp)
        return 1;
    fs::path dir(temp), key = dir / "key", sock = dir / "sock", data = dir / "data";
    pid_t server = -1;
    try {
        string bytes = randomBytes(32);
        int fd = open(key.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0 || write(fd, bytes.data(), bytes.size()) != static_cast<ssize_t>(bytes.size()))
            throw runtime_error("Ошибка ключа.");
        close(fd);
        const char* externalSocket = getenv("BANKVAULT_TEST_SOCKET");
        if (externalSocket && *externalSocket)
            sock = externalSocket;
        else {
            server = fork();
            if (server == 0) {
                execl(argv[1], argv[1], data.c_str(), key.c_str(), sock.c_str(), nullptr);
                _exit(127);
            }
            if (server < 0)
                throw runtime_error("Ошибка запуска сервера.");
        }
        for (int i = 0; i < 100 && !fs::exists(sock); ++i)
            usleep(20000);
        bool setupRole = false;
        g_timeout_add(100, setupAdmin, nullptr);
        auto createdAdmin = login(sock, setupRole);
        if (!createdAdmin || !setupRole)
            throw runtime_error("Ошибка настройки администратора через окно.");
        ServiceClient admin(sock, "Сидоров Сергей Сергеевич", testSecret0.c_str(), true);
        ServiceClient alice(sock, "Иванов Иван Иванович", testSecret1.c_str()),
            bob(sock, "Петров Пётр Петрович", testSecret2.c_str());
        Registration registration;
        bool clientRole = true;
        if (argc == 3) {
            fs::create_directories(argv[2]);
            registration.capture = fs::path(argv[2]) / "server-registration.png";
        }
        g_timeout_add(100, registerClient, &registration);
        auto createdClient = login(sock, clientRole);
        if (!createdClient || clientRole || !registration.invalidRejected ||
            !registration.spacingRejected || !registration.passwordRejected ||
            !registration.visibilityChecked || !registration.localized)
            throw runtime_error("Ошибка проверки логина и регистрации через окно.");
        bob.registerClient();
        alice.add({"00000000000000000001", "Иванов Иван Иванович", "Долгосрочный", "2026-12-01",
                   10000, 100, 12});
        bob.add({"00000000000000000002", "Петров Пётр Петрович", "Долгосрочный", "2026-12-01",
                 20000, 100, 12});
        Credentials values[]{{"Иванов Иван Иванович", testSecret1.c_str(), false},
                             {"Сидоров Сергей Сергеевич", testSecret0.c_str(), true}};
        for (auto& credential : values) {
            bool isAdmin = false;
            g_timeout_add(100, submitLogin, &credential);
            auto client = login(sock, isAdmin);
            if (!client || isAdmin != credential.admin ||
                client->list().size() != (credential.admin ? 2u : 1u))
                throw runtime_error("Ошибка входа через окно.");
            Window state;
            state.client = move(client);
            state.admin = isAdmin;
            state.rows =
                gtk_list_store_new(7, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING,
                                   G_TYPE_STRING, G_TYPE_STRING, G_TYPE_STRING);
            state.refresh();
            if (gtk_tree_model_iter_n_children(GTK_TREE_MODEL(state.rows), nullptr) !=
                (credential.admin ? 2 : 1))
                throw runtime_error("Окно показывает неверное число вкладов.");
            state.table = gtk_tree_view_new_with_model(GTK_TREE_MODEL(state.rows));
            g_object_ref_sink(state.table);
            auto* selection = gtk_tree_view_get_selection(GTK_TREE_VIEW(state.table));
            GtkTreePath* selectedPath = gtk_tree_path_new_from_indices(0, -1);
            gtk_tree_selection_select_path(selection, selectedPath);
            gtk_tree_path_free(selectedPath);
            Deposit selected = state.selected();
            GtkTreeIter first;
            gtk_tree_model_get_iter_first(GTK_TREE_MODEL(state.rows), &first);
            gchar* masked = nullptr;
            gtk_tree_model_get(GTK_TREE_MODEL(state.rows), &first, 0, &masked, -1);
            bool isMasked = masked && string(masked).find("••••") != string::npos &&
                            string(masked).find(selected.account) == string::npos;
            g_free(masked);
            if (!isMasked)
                throw runtime_error("Номер вклада не скрыт по умолчанию.");
            state.client->revealNumbers(true);
            state.showNumbers = true;
            state.refresh();
            gtk_tree_model_get_iter_first(GTK_TREE_MODEL(state.rows), &first);
            gchar* full = nullptr;
            gtk_tree_model_get(GTK_TREE_MODEL(state.rows), &first, 0, &full, -1);
            bool revealed = full && string(full) == selected.account;
            g_free(full);
            if (!revealed)
                throw runtime_error("Номер не раскрывается.");
            auto statement = state.client->statement(selected.account);
            auto pdf = dir / (credential.admin ? "admin.pdf" : "client.pdf");
            exportStatementPdf(pdf, statement);
            if (argc == 3 && credential.admin)
                fs::copy_file(pdf, fs::path(argv[2]) / "Выписка.pdf",
                              fs::copy_options::overwrite_existing);
            if (security::read(pdf).find("%PDF-") != 0)
                throw runtime_error("Выписка не создана в PDF.");
            struct stat info{};
            if (stat(pdf.c_str(), &info) || (info.st_mode & 0777) != 0600)
                throw runtime_error("Выписка имеет небезопасные права.");
            if (state.client->history().empty())
                throw runtime_error("История недоступна через клиент.");
            if (credential.admin && state.client->journal().empty())
                throw runtime_error("Журнал недоступен администратору.");
            state.window = gtk_window_new(GTK_WINDOW_TOPLEVEL);
            gtk_container_add(GTK_CONTAINER(state.window), state.table);
            gtk_widget_show_all(state.window);
            if (argc == 3)
                lockShot = fs::path(argv[2]) / "session-lock.png";
            g_timeout_add(100, unlockSession, const_cast<char*>(credential.password));
            state.lockSession();
            if (state.client->isLocked() || state.showNumbers ||
                !gtk_widget_get_visible(state.window))
                throw runtime_error("Блокировка и разблокировка не работают.");
            if (!credential.admin) {
                GtkTreePath* path = gtk_tree_path_new_from_indices(0, -1);
                gtk_tree_selection_select_path(selection, path);
                gtk_tree_path_free(path);
                ActionDriver edit{credential.password};
                g_timeout_add(100, confirmAction, &edit);
                state.action(2);
                if (!edit.preview || !edit.passwordEntered ||
                    state.client->list().at(0).kopecks != 20000)
                    throw runtime_error(
                        "Изменение не подтверждается предварительным просмотром и паролем.");
                path = gtk_tree_path_new_from_indices(0, -1);
                gtk_tree_selection_select_path(selection, path);
                gtk_tree_path_free(path);
                ActionDriver erase{credential.password};
                g_timeout_add(100, confirmAction, &erase);
                state.action(3);
                if (!erase.deleting || !erase.passwordEntered || !state.client->list().empty())
                    throw runtime_error("Удаление не подтверждается паролем.");
                state.client->add(selected);
            }
            gtk_widget_destroy(state.window);
            g_object_unref(state.table);
            g_object_unref(state.rows);
        }
        if (argc == 3) {
            fs::create_directories(argv[2]);
            fs::path historyFile = fs::path(argv[2]) / "history.png";
            g_timeout_add(500, captureDialog, &historyFile);
            showSecurityText(nullptr, "История операций по вкладам", admin.history());
            fs::path journalFile = fs::path(argv[2]) / "journal.png";
            g_timeout_add(500, captureDialog, &journalFile);
            showSecurityText(nullptr, "Журнал безопасности", admin.journal());
            fs::path otpFile = fs::path(argv[2]) / "otp-prompt.png";
            g_timeout_add(500, captureDialog, &otpFile);
            askSecret(nullptr, "Подтверждение входа",
                      "Введите новый шестизначный код из приложения-аутентификатора.", false, true);
            Deposit demoDeposit;
            if (!requestDeposit(nullptr, demoDeposit, argv[2]))
                throw runtime_error("Ошибка снимка формы вклада.");
            fs::path filterFile = fs::path(argv[2]) / "server-filter.png";
            BrowseOptions options;
            g_timeout_add(500, captureDialog, &filterFile);
            requestBrowseOptions(nullptr, options);
            string socketName = sock.string();
            char program[] = "bankvault_service_gui";
            char* guiArgs[] = {program, socketName.data(), nullptr};
            for (auto& credential : values) {
                Capture capture{credential, argv[2]};
                g_timeout_add(500, captureFlow, &capture);
                if (service_gui_program_main(2, guiArgs) != 0)
                    throw runtime_error("Ошибка создания снимка интерфейса.");
            }
        }
        if (server > 0) {
            kill(server, SIGTERM);
            waitpid(server, nullptr, 0);
        }
        fs::remove_all(dir);
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        if (server > 0) {
            kill(server, SIGTERM);
            waitpid(server, nullptr, 0);
        }
        fs::remove_all(dir);
        return 1;
    }
}
