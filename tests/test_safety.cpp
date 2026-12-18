#include "BankStore.h"
#include "SessionLock.h"
#include "GuiSupport.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

using namespace std;

void require(bool value) {
    if (!value)
        throw runtime_error("Проверка безопасности не пройдена.");
}

template <class Action> void mustFail(Action action) {
    bool failed = false;
    try {
        action();
    } catch (const exception&) {
        failed = true;
    }
    require(failed);
}

int main(int argc, char** argv) {
    if (!gtk_init_check(&argc, &argv))
        return 77;
    char pattern[] = "/tmp/bankvault-safety-XXXXXX";
    char* name = mkdtemp(pattern);
    if (!name)
        return 1;
    filesystem::path root(name);
    try {
        {
            SessionLock first(root);
            mustFail([&] {
                SessionLock second(root);
            });
        }
        SessionLock reopened(root);
        Key key{};
        BankStore store(root / "deposits.bin", key);
        store.create();
        store.add(
            {"00000000000000000001", "Проверка", "Накопительный", "2026-11-30", 12345, 1000, 12});
        filesystem::create_hard_link(root / "deposits.bin", root / "alias.bin");
        mustFail([&] {
            store.exportMinimum(root / "alias.bin", 0);
        });
        Deposit found;
        require(store.find("00000000000000000001", found) && found.kopecks == 12345);
        GtkWidget* entry = gtk_entry_new();
        gtk_entry_set_text(GTK_ENTRY(entry), "123,45");
        require(readDecimal(entry, "Сумма") == 12345);
        gtk_entry_set_text(GTK_ENTRY(entry), "0.01");
        require(readDecimal(entry, "Сумма") == 1);
        for (const char* invalid : {"-1", "1,001", "1e5", "12.3.4", ""}) {
            gtk_entry_set_text(GTK_ENTRY(entry), invalid);
            mustFail([&] {
                readDecimal(entry, "Сумма");
            });
        }
        gtk_widget_destroy(entry);
        filesystem::remove_all(root);
        cout << "Блокировка сеанса, защита исходного файла и точный ввод — OK\n";
    } catch (const exception& error) {
        filesystem::remove_all(root);
        cerr << error.what() << '\n';
        return 1;
    }
}
