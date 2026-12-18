#include "BankStore.h"
#include "OperationsDialog.h"
#include <gtk/gtk.h>
#include <chrono>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>

using namespace std;
namespace fs = filesystem;

namespace {
struct DialogTest {
    string title;
    string account;
    string expected;
    int step = 0;
    bool passed = false;
    bool timedOut = false;
};

GtkWidget* findEntry(GtkWidget* widget) {
    if (GTK_IS_ENTRY(widget)) {
        return widget;
    }
    if (!GTK_IS_CONTAINER(widget)) {
        return nullptr;
    }
    GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
    GtkWidget* entry = nullptr;
    for (GList* item = children; item && !entry; item = item->next) {
        entry = findEntry(GTK_WIDGET(item->data));
    }
    g_list_free(children);
    return entry;
}

string collectLabels(GtkWidget* widget) {
    string text;
    if (GTK_IS_LABEL(widget)) {
        text += gtk_label_get_text(GTK_LABEL(widget));
        text += '\n';
    }
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* item = children; item; item = item->next) {
            text += collectLabels(GTK_WIDGET(item->data));
        }
        g_list_free(children);
    }
    return text;
}

gboolean interact(gpointer data) {
    auto& test = *static_cast<DialogTest*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        GtkWidget* widget = GTK_WIDGET(item->data);
        if (!gtk_widget_get_visible(widget) || !GTK_IS_DIALOG(widget)) {
            continue;
        }
        if (test.step == 0 && !GTK_IS_MESSAGE_DIALOG(widget)) {
            const char* title = gtk_window_get_title(GTK_WINDOW(widget));
            if (!title || test.title != title) {
                continue;
            }
            GtkWidget* entry = findEntry(widget);
            if (!entry) {
                test.timedOut = true;
                gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CANCEL);
                break;
            }
            gtk_entry_set_text(GTK_ENTRY(entry), test.account.c_str());
            test.step = 1;
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_ACCEPT);
            break;
        }
        if (test.step == 1 && GTK_IS_MESSAGE_DIALOG(widget)) {
            string text = collectLabels(widget);
            test.passed = text.find(test.expected) != string::npos;
            test.step = 2;
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CLOSE);
            break;
        }
        if (test.step == 2 && !GTK_IS_MESSAGE_DIALOG(widget)) {
            test.step = 3;
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CANCEL);
            break;
        }
    }
    g_list_free(windows);
    return test.step < 3 && !test.timedOut ? G_SOURCE_CONTINUE : G_SOURCE_REMOVE;
}

gboolean timeoutTest(gpointer data) {
    auto& test = *static_cast<DialogTest*>(data);
    test.timedOut = true;
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        GtkWidget* widget = GTK_WIDGET(item->data);
        if (GTK_IS_DIALOG(widget) && gtk_widget_get_visible(widget)) {
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CANCEL);
        }
    }
    g_list_free(windows);
    return G_SOURCE_REMOVE;
}

void checkDialog(BankStore& store, DialogTest& test, bool calculate) {
    guint timer = g_timeout_add(20, interact, &test);
    guint watchdog = g_timeout_add_seconds(10, timeoutTest, &test);
    if (calculate) {
        showInterestDialog(nullptr, store);
    } else {
        showSearchDialog(nullptr, store);
    }
    if (g_main_context_find_source_by_id(nullptr, timer)) {
        g_source_remove(timer);
    }
    if (g_main_context_find_source_by_id(nullptr, watchdog)) {
        g_source_remove(watchdog);
    }
    if (!test.passed || test.timedOut || test.step != 3) {
        throw runtime_error("Не пройдена проверка диалога: " + test.title);
    }
}
}

int main(int argc, char** argv) {
    if (!gtk_init_check(&argc, &argv)) {
        cerr << "GTK-дисплей недоступен: проверка пропущена.\n";
        return 77;
    }
    fs::path directory = fs::temp_directory_path() /
                         ("bankvault-gui-operations-" +
                          to_string(chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(directory);
    try {
        Key key{};
        BankStore store(directory / "deposits.bin", key);
        store.create();
        Deposit deposit{"00000000000000000001",
                        "Тестовый вкладчик",
                        "Накопительный",
                        "2026-11-20",
                        10000000,
                        1000,
                        12};
        store.add(deposit);
        DialogTest found{"Поиск вклада", deposit.account, "Тестовый вкладчик"};
        DialogTest missing{"Поиск вклада", "00000000000000000002",
                           "Вклад с таким номером не найден."};
        DialogTest interest{"Расчёт дохода", deposit.account, "Доход за срок: 10000,00 ₽"};
        checkDialog(store, found, false);
        checkDialog(store, missing, false);
        checkDialog(store, interest, true);
        clearKey(key);
        fs::remove_all(directory);
        cout << "GUI: поиск вклада, отсутствие записи и расчёт 10000 рублей — OK\n";
    } catch (const exception& error) {
        fs::remove_all(directory);
        cerr << error.what() << '\n';
        return 1;
    }
}
