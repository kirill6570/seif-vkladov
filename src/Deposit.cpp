#include "Deposit.h"
#include "Crypto.h"
#include "CredentialRules.h"
#include <charconv>
#include <limits>
#include <algorithm>
#include <sstream>
#include <stdexcept>

using namespace std;

// Номер хранится строкой. Отбрасываем остаток диапазона для равновероятных цифр.
string generateAccount() {
    string account;
    while (account.size() < 20) {
        for (unsigned char byte : randomBytes(24)) {
            if (byte >= 250 || (account.empty() && byte % 10 == 0)) continue;
            account += static_cast<char>('0' + byte % 10);
            if (account.size() == 20) break;
        }
    }
    return account;
}

namespace {
struct Product {
    string name;
    vector<uint32_t> months;
};

// Ноль зарезервирован за счетами без даты окончания.
const vector<Product> catalog{
    {"Стабильный доход", {6, 12, 18, 24}},
    {"Накопительный счёт", {0}},
    {"Детская копилка", {0}},
    {"Срочный", {1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11}},
    {"Долгосрочный", {12, 18, 24, 36}},
    {"Пенсионный", {6, 12, 24, 36}},
};
}

const vector<string>& bankProducts() {
    static const vector<string> names = [] {
        vector<string> result;
        for (const auto& product : catalog) result.push_back(product.name);
        return result;
    }();
    return names;
}

const vector<uint32_t>& productTerms(const string& name) {
    for (const auto& product : catalog)
        if (name == product.name) return product.months;
    static const vector<uint32_t> empty;
    return empty;
}

string termLabel(uint32_t months) {
    if (months == 0) return "Бессрочно";
    if (months == 18) return "1 год 6 месяцев";
    if (months % 12 == 0) {
        const auto years = months / 12;
        return to_string(years) + (years == 1 ? " год" : years < 5 ? " года" : " лет");
    }
    auto units = months % 10;
    const auto last = months % 100;
    const bool teens = last >= 11 && last <= 14;
    return to_string(months) + (!teens && units == 1 ? " месяц" :
        !teens && units >= 2 && units <= 4 ? " месяца" : " месяцев");
}

void validateInput(const Deposit& deposit, const Deposit* original) {
    // Старые записи остаются читаемыми, даже если ставка выше нового лимита.
    if (deposit.rateBasisPoints < 1 || deposit.rateBasisPoints > 2500)
        throw runtime_error("Введите ставку от 0,01 до 25 % годовых.");
    validate(deposit);
    validateNewLogin(deposit.owner);
    const auto& terms = productTerms(deposit.product);
    // Разрешаем оставить исходную пару только при правке той же старой записи.
    const bool unchanged = original && original->account == deposit.account &&
        original->product == deposit.product && original->months == deposit.months;
    const bool retired = deposit.product == "Накопительный" || deposit.product == "Детский";
    if (terms.empty() && !(unchanged && retired))
        throw runtime_error("Выберите банковский продукт из списка.");
    if (!unchanged && find(terms.begin(), terms.end(), deposit.months) == terms.end())
        throw runtime_error("Выберите срок из списка для этого продукта.");
    if (deposit.kopecks == 0)
        throw runtime_error("Сумма вклада должна быть больше нуля и не превышать 10 млрд рублей.");
}

void validate(const Deposit& deposit) {
    auto digits = [](const string& s) {
        return all_of(s.begin(), s.end(), [](unsigned char c) {
            return c >= '0' && c <= '9';
        });
    };
    if (deposit.account.size() != 20 || !digits(deposit.account)) {
        throw runtime_error("Номер вклада должен содержать 20 цифр.");
    }
    for (const auto& s : {deposit.owner, deposit.product}) {
        if (s.empty() || s.size() > 160 || s.find_first_of("\r\n\t") != string::npos) {
            throw runtime_error("Фамилия, имя, отчество и продукт: 1–160 байт, без табуляции и переводов строки.");
        }
    }
    if (deposit.opened.size() != 10 || deposit.opened[4] != '-' || deposit.opened[7] != '-' ||
        !digits(deposit.opened.substr(0, 4) + deposit.opened.substr(5, 2) +
                deposit.opened.substr(8, 2))) {
        throw runtime_error("Дата: ГГГГ-ММ-ДД.");
    }
    int y = stoi(deposit.opened.substr(0, 4)), m = stoi(deposit.opened.substr(5, 2)),
        day = stoi(deposit.opened.substr(8, 2));
    const int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    if (y < 1900 || y > 2100 || m < 1 || m > 12) {
        throw runtime_error("Некорректная дата.");
    }
    int max = days[m - 1] + (m == 2 && y % 4 == 0 && (y % 100 != 0 || y % 400 == 0));
    if (day < 1 || day > max) {
        throw runtime_error("Такого дня нет в месяце.");
    }
    if (deposit.kopecks > 1000000000000ULL)
        throw runtime_error("Сумма вклада не должна превышать 10 млрд рублей.");
    if (deposit.rateBasisPoints > 10000)
        throw runtime_error("Введите ставку от 0,01 до 25 % годовых.");
    const auto& terms = productTerms(deposit.product);
    const bool openEnded = terms.size() == 1 && terms.front() == 0;
    if ((deposit.months == 0) != openEnded || deposit.months > 120)
        throw runtime_error("Срок не соответствует выбранному продукту.");
}

string encode(const Deposit& deposit) {
    validate(deposit);
    ostringstream o;
    o << deposit.account << '\n'
      << deposit.owner << '\n'
      << deposit.product << '\n'
      << deposit.opened << '\n'
      << deposit.kopecks << '\n'
      << deposit.rateBasisPoints << '\n'
      << deposit.months << '\n';
    return o.str();
}

Deposit decode(const string& s) {
    Deposit deposit;
    istringstream i(s);
    getline(i, deposit.account);
    getline(i, deposit.owner);
    getline(i, deposit.product);
    getline(i, deposit.opened);
    // Разбираем только десятичные цифры: знаки, дроби и переполнение запрещены.
    auto number = [&]() -> uint64_t {
        string value;
        if (!(i >> value) || value.empty() ||
            value.find_first_not_of("0123456789") != string::npos)
            throw runtime_error("Сумма, ставка и срок должны быть неотрицательными целыми числами.");
        uint64_t result = 0;
        auto parsed = from_chars(value.data(), value.data() + value.size(), result);
        if (parsed.ec != errc{} || parsed.ptr != value.data() + value.size())
            throw runtime_error("Числовое значение слишком велико.");
        return result;
    };
    deposit.kopecks = number();
    const uint64_t rate = number(), months = number();
    if (rate > numeric_limits<uint32_t>::max() || months > numeric_limits<uint32_t>::max())
        throw runtime_error("Ставка или срок превышают допустимый диапазон.");
    deposit.rateBasisPoints = static_cast<uint32_t>(rate);
    deposit.months = static_cast<uint32_t>(months);
    i >> ws;
    if (!i.eof()) throw runtime_error("Лишние данные записи.");
    validate(deposit);
    return deposit;
}

uint64_t projectedInterest(const Deposit& deposit) {
    validate(deposit);
    // Для бессрочных счетов показываем оценку за один месяц при неизменном остатке.
    const auto period = deposit.months ? deposit.months : 1;
    return (deposit.kopecks * deposit.rateBasisPoints * period + 60000) / 120000;
}
