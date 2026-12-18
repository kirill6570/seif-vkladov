#include "CredentialRules.h"
#include "LoginDialog.h"
#include "Operators.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <vector>
#include <unistd.h>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
}

using namespace std;

void findEntries(GtkWidget* widget, vector<GtkWidget*>& entries) {
    if (GTK_IS_ENTRY(widget))
        entries.push_back(widget);
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* item = children; item; item = item->next)
            findEntries(GTK_WIDGET(item->data), entries);
        g_list_free(children);
    }
}

struct Attempt {
    bool admin;
    bool switched = false;
    bool badOrder = false;
};

gboolean submit(gpointer data) {
    auto& attempt = *static_cast<Attempt*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        GtkWidget* dialog = GTK_WIDGET(item->data);
        if (!GTK_IS_DIALOG(dialog) || !gtk_widget_get_visible(dialog))
            continue;
        GList* direct = gtk_container_get_children(
            GTK_CONTAINER(gtk_dialog_get_content_area(GTK_DIALOG(dialog))));
        bool passwordLabel = false, passwordField = false;
        for (GList* child = direct; child; child = child->next) {
            GtkWidget* widget = GTK_WIDGET(child->data);
            if (!gtk_widget_get_visible(widget))
                continue;
            if (GTK_IS_LABEL(widget) &&
                (string(gtk_label_get_text(GTK_LABEL(widget))).find("Пароль (от 8 до 16") == 0 ||
                 string(gtk_label_get_text(GTK_LABEL(widget)))
                         .find("Пароль администратора (от 8 до 16") == 0)) {
                passwordLabel = true;
                continue;
            }
            if (passwordLabel && !passwordField) {
                if (!GTK_IS_ENTRY(widget))
                    attempt.badOrder = true;
                passwordField = true;
            }
        }
        g_list_free(direct);
        if (!passwordField)
            attempt.badOrder = true;
        vector<GtkWidget*> entries;
        findEntries(dialog, entries);
        if (entries.size() < 2)
            continue;
        if (attempt.admin && !attempt.switched) {
            attempt.switched = true;
            gtk_dialog_response(GTK_DIALOG(dialog), 1003);
            g_list_free(windows);
            return G_SOURCE_CONTINUE;
        }
        gtk_entry_set_text(GTK_ENTRY(entries[0]), attempt.admin ? "Сидоров Сергей Сергеевич"
                                                                : "Смирнов Алексей Андреевич");
        gtk_entry_set_text(GTK_ENTRY(entries[1]),
                           attempt.admin ? testSecret0.c_str() : testSecret1.c_str());
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

int main() {
    if (!gtk_init_check(nullptr, nullptr))
        return 77;
    char pattern[] = "/tmp/bankvault-login-XXXXXX";
    char* directory = mkdtemp(pattern);
    if (!directory)
        return 1;
    try {
        filesystem::path data = filesystem::path(directory) / "data";
        Auth auth(data / "account.bin");
        auth.setup("Сидоров Сергей Сергеевич", testSecret0.c_str());
        Key original = auth.login("Сидоров Сергей Сергеевич", testSecret0.c_str());
        Operators(data).setPassword("Смирнов Алексей Андреевич", testSecret1.c_str(), original,
                                    false);
        Key result{};
        bool role = false;
        Attempt operatorAttempt{false};
        g_timeout_add(100, submit, &operatorAttempt);
        bool loggedIn = requestLogin(nullptr, auth, result, data, {}, &role);
        bool ok = loggedIn && role && result == original && !operatorAttempt.badOrder;
        clearKey(result);
        if (!ok)
            throw runtime_error("Ошибка входа оператора через интерфейс");
        Attempt adminAttempt{true};
        role = true;
        g_timeout_add(100, submit, &adminAttempt);
        loggedIn = requestLogin(nullptr, auth, result, data, {}, &role);
        ok = loggedIn && !role && result == original && !adminAttempt.badOrder;
        clearKey(original);
        clearKey(result);
        filesystem::remove_all(directory);
        if (!ok)
            throw runtime_error("Ошибка переключения и входа администратора");
        return 0;
    } catch (const exception& error) {
        filesystem::remove_all(directory);
        cerr << error.what() << '\n';
        return 1;
    }
}
