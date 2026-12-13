#include "DepositDialog.h"
#include "GuiSupport.h"
#include <gtk/gtk.h>
#include <iostream>
#include <algorithm>
#include <stdexcept>
#include <vector>
using namespace std;
namespace {
struct Driver { int stage = 0, errors = 0; bool readOnly = false; GtkWidget* combo = nullptr; string error; };
void collect(GtkWidget* widget, vector<GtkWidget*>& entries, GtkWidget*& combo) {
    if (GTK_IS_ENTRY(widget)) entries.push_back(widget);
    if (GTK_IS_COMBO_BOX_TEXT(widget)) combo = widget;
    if (GTK_IS_CONTAINER(widget)) {
        auto children = gtk_container_get_children(GTK_CONTAINER(widget));
        for (auto* node = children; node; node = node->next) collect(GTK_WIDGET(node->data), entries, combo);
        g_list_free(children);
    }
}
gboolean step(gpointer data) {
    auto& driver = *static_cast<Driver*>(data);
    auto windows = gtk_window_list_toplevels();
    GtkWidget* form = nullptr;
    for (auto* node = windows; node; node = node->next) {
        auto* widget = GTK_WIDGET(node->data);
        if (!gtk_widget_get_visible(widget)) continue;
        if (GTK_IS_MESSAGE_DIALOG(widget)) {
            ++driver.errors;
            gtk_dialog_response(GTK_DIALOG(widget), GTK_RESPONSE_CLOSE);
            g_list_free(windows); return G_SOURCE_CONTINUE;
        }
        if (GTK_IS_DIALOG(widget)) form = widget;
    }
    g_list_free(windows);
    if (!form) return G_SOURCE_CONTINUE;
    vector<GtkWidget*> entries; collect(form, entries, driver.combo);
    reverse(entries.begin(), entries.end());
    try {
        if (entries.size() != 7 || !driver.combo) throw runtime_error("Нет списка продуктов или полей формы.");
        if (driver.stage == 0) {
            driver.readOnly = !gtk_editable_get_editable(GTK_EDITABLE(entries[2]));
            string account = gtk_entry_get_text(GTK_ENTRY(entries[0]));
            if (gtk_editable_get_editable(GTK_EDITABLE(entries[0])) || account.size() != 20 ||
                account.find_first_not_of("0123456789") != string::npos)
                throw runtime_error("Номер не сформирован автоматически.");
            const char* values[] = {"00000000000000000001", "123 456 789", "", "2026-12-12", "1000", "10", "12"};
            for (size_t i = 1; i < entries.size(); ++i) gtk_entry_set_text(GTK_ENTRY(entries[i]), values[i]);
            gtk_combo_box_set_active(GTK_COMBO_BOX(driver.combo), 0);
        } else if (driver.stage == 1) {
            if (driver.errors != 1 || string(gtk_entry_get_text(GTK_ENTRY(entries[1]))) != "123 456 789") throw runtime_error("Ошибочный ввод не сохранён в открытой форме.");
            gtk_entry_set_text(GTK_ENTRY(entries[1]), "Иванов Иван Иванович");
            gtk_entry_set_text(GTK_ENTRY(entries[4]), "0");
        } else if (driver.stage == 2) {
            if (driver.errors != 2) throw runtime_error("Нулевая сумма принята.");
            gtk_entry_set_text(GTK_ENTRY(entries[4]), "1000");
            gtk_entry_set_text(GTK_ENTRY(entries[5]), "200");
        } else if (driver.stage == 3) {
            if (driver.errors != 3) throw runtime_error("Завышенная ставка принята.");
            gtk_entry_set_text(GTK_ENTRY(entries[5]), "0(*8?:№%?*??:");
        } else {
            if (driver.errors != 4) throw runtime_error("Приняты недопустимые символы.");
            gtk_entry_set_text(GTK_ENTRY(entries[5]), "10");
            gtk_combo_box_set_active(GTK_COMBO_BOX(driver.combo), 1);
            captureWidget(form, "/tmp/seif-validation-form.png");
        }
        ++driver.stage;
        gtk_dialog_response(GTK_DIALOG(form), GTK_RESPONSE_ACCEPT);
        return driver.stage == 5 ? G_SOURCE_REMOVE : G_SOURCE_CONTINUE;
    } catch (const exception& e) {
        driver.error = e.what(); gtk_widget_destroy(form); return G_SOURCE_REMOVE;
    }
}
}
int main() {
    if (!gtk_init_check(nullptr, nullptr)) return 77;
    Driver driver; Deposit deposit; int saves = 0;
    g_timeout_add(150, step, &driver);
    bool accepted = requestDeposit(nullptr, deposit, {}, false, [&](const Deposit&) { ++saves; });
    if (!accepted || !driver.error.empty() || !driver.readOnly || saves != 1 || deposit.product != bankProducts()[1]) {
        cerr << "Проверка формы не пройдена: " << driver.error << '\n'; return 1;
    }
    cout << "ФИО и нулевая сумма отклонены; список продуктов и сохранение исправленной формы работают.\n";
}
