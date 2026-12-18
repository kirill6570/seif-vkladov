#include "BankWindow.h"
#include "GuiSupport.h"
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

gboolean chooseFilter(gpointer) {
    GtkWidget* dialog = windowWithTitle("Сортировка и фильтр");
    if (!dialog)
        return G_SOURCE_REMOVE;
    vector<GtkWidget*> widgets;
    collect(dialog, widgets);
    for (auto* widget : widgets) {
        if (GTK_IS_COMBO_BOX(widget))
            gtk_combo_box_set_active(GTK_COMBO_BOX(widget), 2);
        if (GTK_IS_CHECK_BUTTON(widget))
            gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(widget), true);
        if (GTK_IS_ENTRY(widget))
            gtk_entry_set_text(GTK_ENTRY(widget), "1500,00");
    }
    gtk_dialog_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    return G_SOURCE_REMOVE;
}

int rowCount(GtkWidget* window) {
    vector<GtkWidget*> widgets;
    collect(window, widgets);
    for (auto* widget : widgets) {
        if (GTK_IS_TREE_VIEW(widget))
            return gtk_tree_model_iter_n_children(gtk_tree_view_get_model(GTK_TREE_VIEW(widget)),
                                                  nullptr);
    }
    return -1;
}

gboolean testActions(gpointer data) {
    auto* state = static_cast<TestState*>(data);
    GtkWidget* window = windowWithTitle("Сейф вкладов — управление вкладами");
    try {
        require(window && rowCount(window) == 2, "Исходный список неверен.");
        g_timeout_add(100, chooseFilter, nullptr);
        gtk_button_clicked(GTK_BUTTON(button(window, "Сортировка и фильтр")));
        require(rowCount(window) == 1, "Графический фильтр не применён.");
        gtk_button_clicked(GTK_BUTTON(button(window, "Обновить список")));
        require(rowCount(window) == 1, "Обновление сбросило фильтр.");
        g_timeout_add(100, chooseFilter, nullptr);
        gtk_button_clicked(GTK_BUTTON(button(window, "Сформировать выборку")));
        gtk_button_clicked(GTK_BUTTON(button(window, "Открыть выборку")));
        require(rowCount(window) == 1, "Второй файл не прочитан.");
        selectFirstRow(window);
        require(!gtk_widget_get_sensitive(button(window, "Изменить вклад")),
                "Выборка должна быть только для чтения.");
        gtk_button_clicked(GTK_BUTTON(button(window, "Все вклады")));
        require(rowCount(window) == 2, "Исходная база изменилась.");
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
        cout << "GUI: фильтр, обновление, экспорт, просмотр и возврат — OK\n";
    } catch (const exception& e) {
        fs::remove_all(root);
        cerr << "Ошибка проверки GUI: " << e.what() << '\n';
        return 1;
    }
}
