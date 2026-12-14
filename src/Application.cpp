#include "Application.h"
#include "Auth.h"
#include "SessionLock.h"
#include "BankStore.h"
#include "Console.h"
#include "MenuAction.h"
#include <openssl/crypto.h>
#include <iomanip>
#include <iostream>
#include <stdexcept>

using namespace std;

namespace {
// Очищаем введённый пароль и при успешной проверке, и при исключении.
Key signIn(const Auth& auth, const string& prompt = "Логин: ") {
    string name = ask(prompt);
    string secret = password();

    try {
        Key key = auth.login(name, secret);
        OPENSSL_cleanse(secret.data(), secret.size());
        return key;
    } catch (...) {
        OPENSSL_cleanse(secret.data(), secret.size());
        throw;
    }
}

void setupAccount(Auth& auth) {
    cout << "Первый запуск: создайте учётную запись.\n";

    while (true) {
        string name = ask("Логин: ");
        string secret = password();

        try {
            auth.setup(name, secret);
            OPENSSL_cleanse(secret.data(), secret.size());
            cout << "Учётная запись сохранена. Выполните вход.\n";
            return;
        } catch (const exception& error) {
            OPENSSL_cleanse(secret.data(), secret.size());
            cout << "Ошибка: " << error.what() << " Повторите ввод.\n";
        }
    }
}

void printMenu() {
    identity();
    cout << "\n1. Создать базу\n"
         << "2. Просмотреть вклады\n"
         << "3. Добавить вклад\n"
         << "4. Найти вклад\n"
         << "5. Изменить вклад\n"
         << "6. Удалить вклад\n"
         << "7. Отобрать вклады во второй файл\n"
         << "8. Просмотреть второй файл\n"
         << "9. Отсортировать по сумме\n"
         << "10. Рассчитать доход\n"
         << "0. Завершить работу\n";
}

void viewDeposits(const BankStore& store) {
    size_t count = 0;
    store.each([&](const Deposit& deposit) {
        show(deposit);
        count++;
    });
    cout << "Записей: " << count << '\n';
}

void addDeposit(BankStore& store) {
    Deposit deposit = inputDeposit();
    if (ask("Сохранить? (да): ") == "да") {
        store.add(deposit);
        cout << "Вклад добавлен.\n";
    } else {
        cout << "Отменено.\n";
    }
}

// Поиск, изменение, удаление и расчёт выполняются для выбранного ключа.
void processDeposit(BankStore& store, MenuAction menuAction) {
    string account = ask("Номер вклада: ");
    Deposit deposit;

    if (!store.find(account, deposit)) {
        cout << "Вклад не найден.\n";
        return;
    }
    show(deposit);

    if (menuAction == MenuAction::UpdateDeposit) {
        Deposit replacement = inputDeposit(account);
        if (ask("Подтвердить изменение? (да): ") == "да") {
            store.update(replacement);
            cout << "Вклад изменён.\n";
        }
    } else if (menuAction == MenuAction::DeleteDeposit) {
        if (ask("Подтвердить удаление? (да): ") == "да") {
            store.erase(account);
            cout << "Вклад удалён.\n";
        }
    } else if (menuAction == MenuAction::CalculateInterest) {
        uint64_t interest = projectedInterest(deposit);
        cout << (deposit.months ? "Простые проценты без капитализации: " : "Оценка за месяц: ") << interest / 100 << '.' << setfill('0')
             << setw(2) << interest % 100 << setfill(' ') << " руб.\n";
    }
}

void viewSelected(const Auth& auth) {
    Key key = signIn(auth, "Логин для второго файла: ");
    BankStore selected("data/selected.bin", key);
    clearKey(key);
    viewDeposits(selected);
}

void runMenu(BankStore& store, const Auth& auth) {
    while (true) {
        printMenu();

        try {
            MenuAction menuAction =
                static_cast<MenuAction>(number("Пункт: ", static_cast<int>(MenuAction::Exit),
                                               static_cast<int>(MenuAction::CalculateInterest)));

            switch (menuAction) {
            case MenuAction::Exit:
                return;
            case MenuAction::CreateDatabase:
                store.create();
                cout << "Пустая зашифрованная база создана.\n";
                break;
            case MenuAction::ViewDeposits:
                viewDeposits(store);
                break;
            case MenuAction::AddDeposit:
                addDeposit(store);
                break;
            case MenuAction::FindDeposit:
            case MenuAction::UpdateDeposit:
            case MenuAction::DeleteDeposit:
            case MenuAction::CalculateInterest:
                processDeposit(store, menuAction);
                break;
            case MenuAction::ExportSelectedDeposits: {
                uint64_t minimum = number("Минимальная сумма в копейках: ", 0, 1000000000000ULL);
                size_t count = store.exportMinimum("data/selected.bin", minimum);
                cout << "Отобрано записей: " << count << '\n';
                break;
            }
            case MenuAction::ViewSelectedDeposits:
                viewSelected(auth);
                break;
            case MenuAction::SortDeposits: {
                SortOrder sortOrder =
                    static_cast<SortOrder>(number("1 По возрастанию суммы, 2 По убыванию: ",
                                                  static_cast<int>(SortOrder::Ascending),
                                                  static_cast<int>(SortOrder::Descending)));
                bool descending = sortOrder == SortOrder::Descending;
                for (const Deposit& deposit : store.sorted(descending)) {
                    show(deposit);
                }
                break;
            }
            }
        } catch (const exception& error) {
            if (string(error.what()) == "INPUT_EOF") {
                throw;
            }
            cout << "Ошибка: " << error.what() << '\n';
        }
    }
}
} // namespace

int runApplication() {
    cout << "БАНКОВСКИЕ ВКЛАДЫ | защищённое учебное хранилище\n";
    identity();

    try {
        SessionLock session("data");
        Auth auth("data/account.bin");
        if (!auth.exists()) {
            setupAccount(auth);
        }

        Key key{};
        while (true) {
            try {
                key = signIn(auth);
                break;
            } catch (const exception& error) {
                if (string(error.what()) == "INPUT_EOF") {
                    throw;
                }
                cout << error.what() << '\n';
            }
        }

        BankStore store("data/deposits.bin", key);
        clearKey(key);
        cout << "Вход выполнен. AES-256-GCM.\n";
        runMenu(store, auth);
        cout << "Работа завершена.\n";
        return 0;
    } catch (const exception& error) {
        if (string(error.what()) == "INPUT_EOF") {
            cout << "Ввод завершён.\n";
            return 0;
        }
        cerr << "Ошибка: " << error.what() << '\n';
        return 1;
    }
}
