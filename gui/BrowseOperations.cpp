#include "BrowseOperations.h"
#include "GuiSupport.h"
#include <exception>
#include <stdexcept>

using namespace std;

bool requestBrowseOptions(GtkWindow* parent, BrowseOptions& options) {
    const int resetResponse = 1;
    GtkWidget* dialog = gtk_dialog_new_with_buttons(
        "Сортировка и фильтр", parent, GTK_DIALOG_MODAL, "Сбросить", resetResponse, "Отмена",
        GTK_RESPONSE_CANCEL, "Применить", GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 520, 280);

    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    GtkWidget* primary =
        gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(primary), "suggested-action");
    setMargins(content, 20);
    gtk_box_set_spacing(GTK_BOX(content), 12);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Порядок отображения", "title"), false, false,
                       0);

    GtkWidget* order = gtk_combo_box_text_new();
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(order), "Как в базе");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(order), "По возрастанию суммы");
    gtk_combo_box_text_append_text(GTK_COMBO_BOX_TEXT(order), "По убыванию суммы");
    int selected = 0;
    if (options.order == BrowseOrder::Ascending) {
        selected = 1;
    } else if (options.order == BrowseOrder::Descending) {
        selected = 2;
    }
    gtk_combo_box_set_active(GTK_COMBO_BOX(order), selected);
    gtk_box_pack_start(GTK_BOX(content), order, false, false, 0);

    GtkWidget* enabled = gtk_check_button_new_with_label("Показывать вклады от указанной суммы");
    gtk_toggle_button_set_active(GTK_TOGGLE_BUTTON(enabled), options.minimumEnabled);
    gtk_box_pack_start(GTK_BOX(content), enabled, false, false, 0);

    gtk_box_pack_start(GTK_BOX(content), textLabel("Минимальная сумма, ₽"), false, false, 0);
    GtkWidget* minimum = gtk_entry_new();
    gtk_entry_set_text(GTK_ENTRY(minimum), money(options.minimumKopecks).c_str());
    gtk_entry_set_input_purpose(GTK_ENTRY(minimum), GTK_INPUT_PURPOSE_DIGITS);
    gtk_widget_set_sensitive(minimum, options.minimumEnabled);
    gtk_box_pack_start(GTK_BOX(content), minimum, false, false, 0);
    g_signal_connect(enabled, "toggled", G_CALLBACK(+[](GtkToggleButton* toggle, gpointer data) {
                         gtk_widget_set_sensitive(GTK_WIDGET(data),
                                                  gtk_toggle_button_get_active(toggle));
                     }),
                     minimum);

    gtk_widget_show_all(dialog);
    while (true) {
        int response = gtk_dialog_run(GTK_DIALOG(dialog));
        if (response == resetResponse) {
            options = BrowseOptions{};
            gtk_widget_destroy(dialog);
            return true;
        }
        if (response != GTK_RESPONSE_ACCEPT) {
            gtk_widget_destroy(dialog);
            return false;
        }

        try {
            BrowseOptions next;
            selected = gtk_combo_box_get_active(GTK_COMBO_BOX(order));
            if (selected == 1) {
                next.order = BrowseOrder::Ascending;
            } else if (selected == 2) {
                next.order = BrowseOrder::Descending;
            }
            next.minimumEnabled = gtk_toggle_button_get_active(GTK_TOGGLE_BUTTON(enabled));
            if (next.minimumEnabled) {
                next.minimumKopecks = readDecimal(minimum, "Минимальная сумма");
                if (next.minimumKopecks > 1000000000000ULL) {
                    throw runtime_error("Минимальная сумма: от 0 до 10 000 000 000 рублей.");
                }
            }
            options = next;
            gtk_widget_destroy(dialog);
            return true;
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
}

size_t browseDeposits(const BankStore& store, const BrowseOptions& options,
                      const function<void(const Deposit&)>& visit) {
    size_t count = 0;
    auto showIfSelected = [&](const Deposit& deposit) {
        if (!options.minimumEnabled || deposit.kopecks >= options.minimumKopecks) {
            visit(deposit);
            ++count;
        }
    };

    if (options.order == BrowseOrder::Original) {
        store.each(showIfSelected);
    } else {
        bool descending = options.order == BrowseOrder::Descending;
        for (const Deposit& deposit : store.sorted(descending)) {
            showIfSelected(deposit);
        }
    }
    return count;
}
