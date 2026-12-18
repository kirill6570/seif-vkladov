#include "CredentialRules.h"
#include "LoginDialog.h"
#include "Operators.h"
#include <gtk/gtk.h>
#include <filesystem>
#include <iostream>
#include <vector>
#include <unistd.h>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
}

using namespace std;

void findEntries(GtkWidget* w, vector<GtkWidget*>& entries) {
    if (GTK_IS_ENTRY(w))
        entries.push_back(w);
    if (!GTK_IS_CONTAINER(w))
        return;
    GList* children = gtk_container_get_children(GTK_CONTAINER(w));
    for (GList* p = children; p; p = p->next)
        findEntries(GTK_WIDGET(p->data), entries);
    g_list_free(children);
}

gboolean operate(gpointer value) {
    int& stage = *static_cast<int*>(value);
    GList* windows = gtk_window_list_toplevels();
    for (GList* p = windows; p; p = p->next) {
        auto* w = GTK_WIDGET(p->data);
        if (!GTK_IS_DIALOG(w) || !gtk_widget_get_visible(w))
            continue;
        if (stage == 2 && GTK_IS_MESSAGE_DIALOG(w)) {
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CLOSE);
            stage = 3;
            break;
        }
        const char* title = gtk_window_get_title(GTK_WINDOW(w));
        string name = title ? title : "";
        if (stage == 0 && name == "Сейф вкладов — вход") {
            stage = 1;
            gtk_dialog_response(GTK_DIALOG(w), 1001);
            break;
        }
        if (stage == 1 && name == "Регистрация") {
            vector<GtkWidget*> entries;
            findEntries(w, entries);
            if (entries.size() != 3)
                continue;
            const char* values[] = {"Новиков Николай Николаевич", testSecret0.c_str(),
                                    testSecret0.c_str()};
            for (int i = 0; i < 3; i++)
                gtk_entry_set_text(GTK_ENTRY(entries[i]), values[i]);
            stage = 2;
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_ACCEPT);
            break;
        }
        if (stage == 3 && name == "Сейф вкладов — вход") {
            gtk_dialog_response(GTK_DIALOG(w), GTK_RESPONSE_CANCEL);
            stage = 4;
            break;
        }
    }
    g_list_free(windows);
    return stage == 4 ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
}

int main() {
    if (!gtk_init_check(nullptr, nullptr))
        return 77;
    char tmp[] = "/tmp/bv-register-XXXXXX";
    char* root = mkdtemp(tmp);
    if (!root)
        return 1;
    try {
        filesystem::path dir = filesystem::path(root) / "data";
        Auth auth(dir / "account.bin");
        auth.setup("Сидоров Сергей Сергеевич", testSecret1.c_str());
        Key expected = auth.login("Сидоров Сергей Сергеевич", testSecret1.c_str()), out{};
        bool role = false;
        int stage = 0;
        g_timeout_add(150, operate, &stage);
        requestLogin(nullptr, auth, out, dir, {}, &role);
        Key actual =
            Auth(dir / "account.bin").login("Новиков Николай Николаевич", testSecret0.c_str());
        bool ok = stage == 2 && role && actual == out && actual != expected;
        clearKey(expected);
        clearKey(actual);
        clearKey(out);
        filesystem::remove_all(root);
        return ok ? 0 : 1;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        filesystem::remove_all(root);
        return 1;
    }
}
