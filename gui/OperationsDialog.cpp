#include "OperationsDialog.h"
#include "GuiSupport.h"
#include <algorithm>
#include <exception>
#include <string>

using namespace std;

namespace {
enum class Operation {
    Search,
    CalculateInterest
};

bool validAccount(const string& account) {
    return account.size() == 20 && all_of(account.begin(), account.end(), [](char digit) {
               return digit >= '0' && digit <= '9';
           });
}

string depositDetails(const Deposit& deposit) {
    return "Номер вклада: " + deposit.account + "\nВкладчик: " + deposit.owner +
           "\nПродукт: " + deposit.product + "\nДата открытия: " + deposit.opened +
           "\nСумма: " + money(deposit.kopecks) + " ₽" +
           "\nСтавка: " + money(deposit.rateBasisPoints) + "% годовых" +
           "\nСрок: " + termLabel(deposit.months);
}

void showOperation(GtkWindow* parent, BankStore& store, Operation operation) {
    bool calculate = operation == Operation::CalculateInterest;
    const char* title = calculate ? "Расчёт дохода" : "Поиск вклада";
    const char* button = calculate ? "Рассчитать" : "Найти";
    GtkWidget* dialog =
        gtk_dialog_new_with_buttons(title, parent, GTK_DIALOG_MODAL, "Закрыть", GTK_RESPONSE_CANCEL,
                                    button, GTK_RESPONSE_ACCEPT, nullptr);
    gtk_window_set_default_size(GTK_WINDOW(dialog), 480, -1);
    GtkWidget* content = gtk_dialog_get_content_area(GTK_DIALOG(dialog));
    gtk_style_context_add_class(gtk_widget_get_style_context(content), "dialog-card");
    GtkWidget* primary =
        gtk_dialog_get_widget_for_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_style_context_add_class(gtk_widget_get_style_context(primary), "suggested-action");
    setMargins(content, 24);
    gtk_box_set_spacing(GTK_BOX(content), 12);
    gtk_box_pack_start(GTK_BOX(content), textLabel(title, "title"), false, false, 0);
    gtk_box_pack_start(GTK_BOX(content), textLabel("Введите номер вклада из 20 цифр"), false, false,
                       0);
    GtkWidget* input = gtk_entry_new();
    gtk_entry_set_max_length(GTK_ENTRY(input), 20);
    gtk_entry_set_input_purpose(GTK_ENTRY(input), GTK_INPUT_PURPOSE_DIGITS);
    gtk_entry_set_activates_default(GTK_ENTRY(input), true);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_ACCEPT);
    gtk_box_pack_start(GTK_BOX(content), input, false, false, 0);
    gtk_widget_show_all(dialog);

    while (gtk_dialog_run(GTK_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        string account = gtk_entry_get_text(GTK_ENTRY(input));
        if (!validAccount(account)) {
            notify(GTK_WINDOW(dialog), "Номер вклада должен содержать ровно 20 цифр.", true);
            continue;
        }
        try {
            Deposit deposit;
            if (!store.find(account, deposit)) {
                notify(GTK_WINDOW(dialog), "Вклад с таким номером не найден.", true);
                continue;
            }
            string result = depositDetails(deposit);
            if (calculate) {
                uint64_t interest = projectedInterest(deposit);
                result += string(deposit.months ? "\n\nДоход за срок: " : "\n\nОценка за месяц: ") +
                          money(interest) + " ₽";
                if (deposit.months)
                    result += "\nИтого в конце срока: " + money(deposit.kopecks + interest) + " ₽";
                result += "\nРасчёт без капитализации и учёта налогов.";
            }
            notify(GTK_WINDOW(dialog), result);
        } catch (const exception& error) {
            notify(GTK_WINDOW(dialog), error.what(), true);
        }
    }
    gtk_widget_destroy(dialog);
}
}

void showSearchDialog(GtkWindow* parent, BankStore& store) {
    showOperation(parent, store, Operation::Search);
}

void showInterestDialog(GtkWindow* parent, BankStore& store) {
    showOperation(parent, store, Operation::CalculateInterest);
}
