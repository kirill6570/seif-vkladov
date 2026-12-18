#include "../gui/DepositDialog.cpp"
#include <iostream>
#include <stdexcept>

void check(bool condition, const char* message) {
    if (!condition)
        throw runtime_error(message);
}

gboolean checkConfirmation(gpointer) {
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        if (!GTK_IS_MESSAGE_DIALOG(item->data))
            continue;
        auto* dialog = GTK_DIALOG(item->data);
        auto* no = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_NO);
        auto* yes = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_YES);
        bool correct = no && yes && string(gtk_button_get_label(GTK_BUTTON(no))) == "Нет" &&
                       string(gtk_button_get_label(GTK_BUTTON(yes))) == "Да";
        gtk_dialog_response(dialog, correct ? GTK_RESPONSE_YES : GTK_RESPONSE_NO);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

gboolean checkCloseButton(gpointer data) {
    auto* correct = static_cast<bool*>(data);
    GList* windows = gtk_window_list_toplevels();
    for (GList* item = windows; item; item = item->next) {
        if (!GTK_IS_MESSAGE_DIALOG(item->data))
            continue;
        auto* dialog = GTK_DIALOG(item->data);
        auto* close = gtk_dialog_get_widget_for_response(dialog, GTK_RESPONSE_CLOSE);
        *correct = close && string(gtk_button_get_label(GTK_BUTTON(close))) == "Закрыть";
        gtk_dialog_response(dialog, GTK_RESPONSE_CLOSE);
        g_list_free(windows);
        return G_SOURCE_REMOVE;
    }
    g_list_free(windows);
    return G_SOURCE_CONTINUE;
}

int main() {
    if (!gtk_init_check(nullptr, nullptr))
        return 77;
    try {
        check(userErrorMessage("SESSION_EXPIRED: Сеанс заблокирован.") == "Сеанс заблокирован.",
              "Служебный код попал в сообщение");
        check(userErrorMessage("filesystem error: cannot open file").find("файл") != string::npos,
              "Ошибка файла не переведена");
        check(userErrorMessage("stoull").find("Не удалось") == 0,
              "Неизвестная ошибка не переведена");
        check(userErrorMessage("Неверный пароль.") == "Неверный пароль.",
              "Русское сообщение изменилось");
        GtkWidget* entry = gtk_entry_new();
        setupDateEntry(entry);
        int position = 0;
        for (char c : string("20251212"))
            gtk_editable_insert_text(GTK_EDITABLE(entry), &c, 1, &position);
        check(string(gtk_entry_get_text(GTK_ENTRY(entry))) == "2025.12.12",
              "Ошибка ввода даты по цифрам");
        gtk_editable_insert_text(GTK_EDITABLE(entry), "999", 3, &position);
        check(string(gtk_entry_get_text(GTK_ENTRY(entry))) == "2025.12.12", "Лишние цифры даты");
        gtk_entry_set_text(GTK_ENTRY(entry), "2026-11-20");
        check(string(gtk_entry_get_text(GTK_ENTRY(entry))) == "2026.11.20", "Ошибка вставки даты");
        gtk_editable_delete_text(GTK_EDITABLE(entry), 9, 10);
        check(string(gtk_entry_get_text(GTK_ENTRY(entry))) == "2026.11.2", "Ошибка удаления цифры");
        gtk_editable_delete_text(GTK_EDITABLE(entry), 7, 8);
        check(string(gtk_entry_get_text(GTK_ENTRY(entry))) == "2026.12",
              "Ошибка удаления разделителя");
        gtk_widget_destroy(entry);
        g_timeout_add(10, checkConfirmation, nullptr);
        check(confirm(nullptr, "Проверка"), "Кнопки подтверждения не переведены");
        for (bool error : {false, true}) {
            bool correct = false;
            g_timeout_add(10, checkCloseButton, &correct);
            notify(nullptr, "Проверка сообщения", error);
            check(correct, "Кнопка закрытия сообщения не переведена");
        }
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
