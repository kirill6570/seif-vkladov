#include "DepositDialog.h"
#include "GuiSupport.h"
#include <array>
#include <algorithm>
#include <exception>

using namespace std;

namespace {
string dateDigits(const string& text) {
    string digits;
    for (char c : text) {
        if (c >= '0' && c <= '9') digits += c;
    }
    return digits;
}

string displayDate(const string& digits) {
    string result;
    for (size_t i = 0; i < digits.size() && i < 8; ++i) {
        if (i == 4 || i == 6) result += '.';
        result += digits[i];
    }
    return result;
}

int dateCursor(size_t digits) {
    return static_cast<int>(digits + (digits > 4 ? 1 : 0) + (digits > 6 ? 1 : 0));
}

void setDateText(GtkEditable* editable, const string& digits, int cursor) {
    g_object_set_data(G_OBJECT(editable), "date-updating", GINT_TO_POINTER(1));
    gtk_entry_set_text(GTK_ENTRY(editable), displayDate(digits).c_str());
    gtk_editable_set_position(editable, cursor);
    g_object_set_data(G_OBJECT(editable), "date-updating", nullptr);
}

void setupDateEntry(GtkWidget* entry) {
    gtk_entry_set_placeholder_text(GTK_ENTRY(entry), "ГГГГ.ММ.ДД");
    gtk_entry_set_input_purpose(GTK_ENTRY(entry), GTK_INPUT_PURPOSE_DIGITS);
    g_signal_connect(entry, "insert-text", G_CALLBACK(+[](GtkEditable* editable, const gchar* text,
                                                            gint length, gint* position, gpointer) {
        if (g_object_get_data(G_OBJECT(editable), "date-updating")) return;
        string current = gtk_entry_get_text(GTK_ENTRY(editable));
        size_t offset = min(static_cast<size_t>(max(*position, 0)), current.size());
        size_t index = dateDigits(current.substr(0, offset)).size();
        string digits = dateDigits(current);
        string raw(text, length);
        string inserted = dateDigits(raw);
        if (raw.find_first_not_of("0123456789.-") != string::npos ||
            inserted.size() + digits.size() > 8) {
            g_signal_stop_emission_by_name(editable, "insert-text");
            gtk_widget_error_bell(GTK_WIDGET(editable));
            return;
        }
        digits.insert(index, inserted);
        *position = dateCursor(index + inserted.size());
        g_signal_stop_emission_by_name(editable, "insert-text");
        setDateText(editable, digits, *position);
    }), nullptr);
    g_signal_connect(entry, "delete-text", G_CALLBACK(+[](GtkEditable* editable, gint start, gint end, gpointer) {
        if (g_object_get_data(G_OBJECT(editable), "date-updating")) return;
        string current = gtk_entry_get_text(GTK_ENTRY(editable));
        size_t first = min(static_cast<size_t>(max(start, 0)), current.size());
        size_t last = end < 0 ? current.size() : min(static_cast<size_t>(end), current.size());
        size_t from = dateDigits(current.substr(0, first)).size();
        size_t to = dateDigits(current.substr(0, last)).size();
        if (from == to && first < last && from > 0) --from;
        string digits = dateDigits(current);
        digits.erase(from, to - from);
        g_signal_stop_emission_by_name(editable, "delete-text");
        setDateText(editable, digits, dateCursor(from));
    }), nullptr);
}
}

bool requestDeposit(GtkWindow* parent, Deposit& deposit,
                    const filesystem::path& demoScreens, bool editing,
                    const function<void(const Deposit&)>& save) {
    GtkWidget* dialog = gtk_dialog_new_with_buttons(editing ? "Изменение вклада" : "Новый вклад", parent,
        GTK_DIALOG_MODAL, "Отмена", GTK_RESPONSE_CANCEL,
        "Проверить и сохранить", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 720, 560);
    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    GtkWidget* primary = gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(primary), "suggested-action");
    setMargins(content, 24);
    gtk_box_set_spacing(GTK_BOX(content), 12);
    gtk_box_pack_start(GTK_BOX(content), textLabel(editing ? "Изменение вклада" : "Добавление вклада", "title"), false, false, 0);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Укажите данные вкладчика и условия вклада", "secure"), false, false, 0);
    GtkWidget* grid = gtk_grid_new();
    gtk_grid_set_row_spacing(GTK_GRID(grid), 10);
    gtk_grid_set_column_spacing(GTK_GRID(grid), 20);
    const array<const char*, 7> names = {"Номер вклада", "Фамилия, имя, отчество вкладчика",
        "Банковский продукт", "Дата открытия (ГГГГ.ММ.ДД)", "Сумма, ₽",
        "Ставка в год, % (0,01–25)", "Срок в месяцах"};
    array<GtkWidget*, 7> entries{};
    for (size_t i = 0; i < entries.size(); ++i) {
        GtkWidget* field = nullptr;
        if (i == 2) {
            field = gtk_combo_box_text_new_with_entry();
            for (const auto& product : bankProducts())
                gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(field), product.c_str());
            entries[i] = gtk_bin_get_child(GTK_BIN(field));
            gtk_editable_set_editable(GTK_EDITABLE(entries[i]), false);
            gtk_entry_set_placeholder_text(GTK_ENTRY(entries[i]), "Выберите продукт из списка");
        } else {
            field = entries[i] = gtk_entry_new();
        }
        gtk_widget_set_hexpand(entries[i], true);
        gtk_grid_attach(GTK_GRID(grid), textLabel(names[i]), 0, static_cast<int>(i), 1, 1);
        gtk_grid_attach(GTK_GRID(grid), field, 1, static_cast<int>(i), 1, 1);
    }
    setupDateEntry(entries[3]);
    gtk_editable_set_editable(GTK_EDITABLE(entries[0]), false);
    if (!editing) {
        gtk_entry_set_text(GTK_ENTRY(entries[0]), generateAccount().c_str());
        gtk_widget_set_tooltip_text(entries[0], "Номер присвоен автоматически");
        gtk_widget_grab_focus(entries[1]);
    }
    if (editing) {
        const array<string, 7> values = {deposit.account, deposit.owner, deposit.product,
            deposit.opened, money(deposit.kopecks), money(deposit.rateBasisPoints),
            to_string(deposit.months)};
        for (size_t i = 0; i < entries.size(); ++i) {
            gtk_entry_set_text(GTK_ENTRY(entries[i]), values[i].c_str());
        }
    }
    gtk_box_pack_start(GTK_BOX(content), grid, true, true, 8);

    gtk_widget_show_all(dialog);
    if (!demoScreens.empty()) {
        const array<const char*, 7> values = {"00000000000000000001", "Иванов Иван Иванович",
            "Накопительный", "2026-11-20", "100000,00", "10,00", "12"};
        for (size_t i = 0; i < entries.size(); ++i) {
            gtk_entry_set_text(GTK_ENTRY(entries[i]), values[i]);
        }
        struct Response { GtkWidget* dialog; filesystem::path file; };
        auto* response = new Response{dialog, demoScreens / "02-form.png"};
        g_timeout_add(400, [](gpointer data) -> gboolean {
            auto* response = static_cast<Response*>(data);
            captureWidget(response->dialog, response->file);
            gtk_dialog_response(GTK_DIALOG(response->dialog), GTK_RESPONSE_ACCEPT);
            delete response;
            return G_SOURCE_REMOVE;
        }, response);
    }
    while (true) {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        if (response != GTK_RESPONSE_ACCEPT) {
            bool filled = false;
            for (size_t i = 1; i < entries.size(); ++i) {
                if (*gtk_entry_get_text(GTK_ENTRY(entries[i]))) filled = true;
            }
            if (filled && !confirm(GTK_WINDOW(dialog), "Закрыть форму без сохранения введённых данных?")) continue;
            break;
        }
        try {
            Deposit result;
            result.account = gtk_entry_get_text(GTK_ENTRY(entries[0]));
            result.owner = gtk_entry_get_text(GTK_ENTRY(entries[1]));
            result.product = gtk_entry_get_text(GTK_ENTRY(entries[2]));
            result.opened = gtk_entry_get_text(GTK_ENTRY(entries[3]));
            replace(result.opened.begin(), result.opened.end(), '.', '-');
            result.kopecks = readDecimal(entries[4], "Сумма");
            uint64_t rate = readDecimal(entries[5], "Ставка");
            uint64_t months = readUnsigned(entries[6], "Срок");
            if (rate == 0 || rate > 2500)
                throw runtime_error("Введите ставку от 0,01 до 25 % годовых.");
            if (months == 0 || months > 120)
                throw runtime_error("Введите срок от 1 до 120 месяцев.");
            result.rateBasisPoints = static_cast<uint32_t>(rate);
            result.months = static_cast<uint32_t>(months);
            validateInput(result);
            // При ошибке сохранения форма остаётся открытой вместе с введёнными данными.
            if (save) {
                save(result);
            }
            deposit = result;
            gtk_widget_destroy(dialog);
            return true;
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
    gtk_widget_destroy(dialog);
    return false;
}
