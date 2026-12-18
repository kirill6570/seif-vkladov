#include "BankWindow.h"
#include <gtk/gtk.h>
#include <cstdlib>
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <string>
#include <vector>

using namespace std;
namespace fs = filesystem;

namespace {
void require(bool condition, const string& message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

void collect(GtkWidget* widget, vector<GtkWidget*>& widgets) {
    widgets.push_back(widget);
    if (GTK_IS_CONTAINER(widget)) {
        GList* children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (GList* node = children; node; node = node->next) {
            collect(GTK_WIDGET(node->data), widgets);
        }
        g_list_free(children);
    }
}

GtkWidget* windowWithTitle(const string& title) {
    GList* windows = gtk_window_list_toplevels();
    GtkWidget* found = nullptr;
    for (GList* node = windows; node; node = node->next) {
        auto* widget = GTK_WIDGET(node->data);
        const char* name = gtk_window_get_title(GTK_WINDOW(widget));
        if (name && title == name && gtk_widget_get_visible(widget)) {
            found = widget;
            break;
        }
    }
    g_list_free(windows);
    return found;
}

GtkWidget* button(GtkWidget* window, const string& label) {
    vector<GtkWidget*> widgets;
    collect(window, widgets);
    for (GtkWidget* widget : widgets) {
        if (GTK_IS_BUTTON(widget)) {
            const char* name = gtk_button_get_label(GTK_BUTTON(widget));
            if (name && label == name)
                return widget;
        }
    }
    return nullptr;
}

void selectFirstRow(GtkWidget* window) {
    vector<GtkWidget*> widgets;
    collect(window, widgets);
    for (GtkWidget* widget : widgets) {
        if (GTK_IS_TREE_VIEW(widget)) {
            GtkTreePath* path = gtk_tree_path_new_from_indices(0, -1);
            gtk_tree_selection_select_path(gtk_tree_view_get_selection(GTK_TREE_VIEW(widget)),
                                           path);
            gtk_tree_path_free(path);
            return;
        }
    }
    throw runtime_error("Таблица вкладов не найдена.");
}

struct TestState {
    BankStore* store;
    bool passed = false;
    string error;
};

gboolean editForm(gpointer data) {
    auto* state = static_cast<TestState*>(data);
    try {
        GtkWidget* dialog = windowWithTitle("Изменение вклада");
        require(dialog, "Форма изменения не открылась.");
        vector<GtkWidget*> widgets;
        collect(dialog, widgets);
        bool foundOwner = false;
        bool numberLocked = false;
        for (GtkWidget* widget : widgets) {
            if (!GTK_IS_ENTRY(widget))
                continue;
            string value = gtk_entry_get_text(GTK_ENTRY(widget));
            if (value == "00000000000000000001") {
                numberLocked = !gtk_editable_get_editable(GTK_EDITABLE(widget));
            }
            if (value == "Иванов Иван Иванович") {
                gtk_entry_set_text(GTK_ENTRY(widget), "Петров Пётр Петрович");
                foundOwner = true;
            }
        }
        require(foundOwner && numberLocked, "Поля формы изменения неверны.");
        gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    } catch (const exception& e) {
        state->error = e.what();
        if (GtkWidget* dialog = windowWithTitle("Изменение вклада")) {
            gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
        }
    }
    return G_SOURCE_REMOVE;
}

gboolean answerConfirmation(gpointer data) {
    int response = GPOINTER_TO_INT(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* node = windows; node; node = node->next) {
        GtkWidget* widget = GTK_WIDGET(node->data);
        if (GTK_IS_MESSAGE_DIALOG(widget) && gtk_widget_get_visible(widget)) {
            gtk_dialog_response(GTK_DIALOG(widget), response);
            break;
        }
    }
    g_list_free(windows);
    return G_SOURCE_REMOVE;
}

gboolean testActions(gpointer data) {
    auto* state = static_cast<TestState*>(data);
    GtkWidget* window = windowWithTitle("Сейф вкладов — управление вкладами");
    try {
        require(window, "Главное окно не открыто.");
        GtkWidget* edit = button(window, "Изменить вклад");
        GtkWidget* remove = button(window, "Удалить вклад");
        require(edit && remove, "Кнопки изменения и удаления не найдены.");
        require(!gtk_widget_get_sensitive(edit) && !gtk_widget_get_sensitive(remove),
                "Кнопки должны быть недоступны без выбора записи.");
        selectFirstRow(window);
        require(gtk_widget_get_sensitive(edit) && gtk_widget_get_sensitive(remove),
                "Кнопки недоступны после выбора записи.");
        g_timeout_add(100, editForm, state);
        gtk_button_clicked(GTK_BUTTON(edit));
        require(state->error.empty(), state->error);
        Deposit first, second;
        require(state->store->find("00000000000000000001", first) &&
                    first.owner == "Петров Пётр Петрович",
                "Изменение не сохранилось.");
        require(state->store->find("00000000000000000002", second) &&
                    second.owner == "Сидоров Сидор Сидорович",
                "Другая запись изменилась.");
        selectFirstRow(window);
        g_timeout_add(100, answerConfirmation, GINT_TO_POINTER(GTK_RESPONSE_CANCEL));
        gtk_button_clicked(GTK_BUTTON(remove));
        require(state->store->find("00000000000000000001", first), "Отмена удалила запись.");
        g_timeout_add(100, answerConfirmation, GINT_TO_POINTER(GTK_RESPONSE_ACCEPT));
        gtk_button_clicked(GTK_BUTTON(remove));
        require(!state->store->find("00000000000000000001", first), "Удаление не выполнилось.");
        require(state->store->find("00000000000000000002", second) &&
                    second.owner == "Сидоров Сидор Сидорович",
                "Другая запись пропала после удаления.");
        state->passed = true;
    } catch (const exception& e) {
        state->error = e.what();
    }
    if (window)
        gtk_widget_destroy(window);
    return G_SOURCE_REMOVE;
}
}

int main(int argc, char** argv) {
    if (!gtk_init_check(&argc, &argv)) {
        cerr << "Для проверки GUI нужен графический дисплей.\n";
        return 77;
    }
    char temporary[] = "/tmp/bankvault-gui-crud-XXXXXX";
    char* folder = mkdtemp(temporary);
    if (!folder)
        return 1;
    fs::path root(folder);
    try {
        Key key{};
        BankStore store(root / "deposits.bin", key);
        store.create();
        store.add({"00000000000000000001", "Иванов Иван Иванович", "Накопительный", "2026-11-20",
                   100000, 1000, 12});
        store.add({"00000000000000000002", "Сидоров Сидор Сидорович", "Накопительный", "2026-11-20",
                   200000, 1000, 12});
        TestState state{&store, false, {}};
        BankWindow window(root / "deposits.bin", key);
        g_timeout_add(100, testActions, &state);
        window.run();
        fs::remove_all(root);
        if (!state.passed)
            throw runtime_error(state.error);
        cout << "GUI: изменение, подтверждение и отмена удаления — OK\n";
    } catch (const exception& e) {
        fs::remove_all(root);
        cerr << "Ошибка проверки GUI: " << e.what() << '\n';
        return 1;
    }
}
