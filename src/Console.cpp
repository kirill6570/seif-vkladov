#include "Console.h"
#include <iostream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <ctime>
#include <unistd.h>
#include <termios.h>

using namespace std;

string ask(const string& prompt) {
    cout << prompt;
    string s;
    if (!getline(cin, s)) {
        throw runtime_error("INPUT_EOF");
    }
    return s;
}

string password() {
    termios original{};
    bool hidden = isatty(STDIN_FILENO) && tcgetattr(STDIN_FILENO, &original) == 0;
    if (hidden) {
        termios noecho = original;
        noecho.c_lflag &= ~ECHO;
        tcsetattr(STDIN_FILENO, TCSAFLUSH, &noecho);
    }
    try {
        auto s = ask("Пароль: ");
        if (hidden) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
            cout << '\n';
        }
        return s;
    } catch (...) {
        if (hidden) {
            tcsetattr(STDIN_FILENO, TCSAFLUSH, &original);
        }
        throw;
    }
}

uint64_t number(const string& prompt, uint64_t low, uint64_t high) {
    while (true) {
        auto s = ask(prompt);
        if (!s.empty() && s.find_first_not_of("0123456789") == string::npos) {
            try {
                auto n = stoull(s);
                if (n >= low && n <= high) {
                    return n;
                }
            } catch (const exception&) {
            }
        }
        cout << "Введите целое число от " << low << " до " << high << ".\n";
    }
}

Deposit inputDeposit(const string& account) {
    while (true) {
        Deposit deposit;
        deposit.account = account.empty() ? generateAccount() : account;
        deposit.owner = ask("Фамилия, имя, отчество: ");
        const auto& products = bankProducts();
        for (size_t i = 0; i < products.size(); ++i)
            cout << i + 1 << ". " << products[i] << '\n';
        deposit.product = products[number("Номер банковского продукта: ", 1, products.size()) - 1];
        deposit.opened = ask("Дата открытия ГГГГ-ММ-ДД: ");
        deposit.kopecks = number("Сумма в копейках: ", 1, 1000000000000ULL);
        deposit.rateBasisPoints = number("Ставка в базисных пунктах (1000 = 10%): ", 1, 4000);
        const auto& terms = productTerms(deposit.product);
        if (terms.front() == 0)
            cout << "Бессрочно\n";
        else {
            cout << "Сроки в месяцах:";
            for (auto term : terms)
                cout << ' ' << term;
            cout << '\n';
            deposit.months = number("Срок в месяцах: ", 1, 120);
        }
        try {
            validateInput(deposit);
            return deposit;
        } catch (const exception& e) {
            cout << e.what() << " Повторите запись.\n";
        }
    }
}

void show(const Deposit& deposit) {
    cout << deposit.account << " | " << deposit.owner << " | " << deposit.product << " | "
         << deposit.opened << " | " << deposit.kopecks / 100 << '.' << setfill('0') << setw(2)
         << deposit.kopecks % 100 << setfill(' ') << " руб. | " << deposit.rateBasisPoints / 100.0
         << "% | " << termLabel(deposit.months) << "\n";
}

void identity() {
    time_t now = time(nullptr);
    cout << "Короткевич Кирилл Олегович | АБ-522 | "
         << put_time(localtime(&now), "%d.%m.%Y %H:%M:%S %z") << '\n';
}
