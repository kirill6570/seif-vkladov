#include "BrowseOperations.h"
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iostream>
#include <iterator>
#include <stdexcept>
#include <vector>

using namespace std;
namespace fs = filesystem;

void expect(bool condition, const string& message) {
    if (!condition) {
        throw runtime_error(message);
    }
}

string readBytes(const fs::path& path) {
    ifstream in(path, ios::binary);
    if (!in) {
        throw runtime_error("Не удалось открыть контрольный файл.");
    }
    return string(istreambuf_iterator<char>(in), {});
}

int main() {
    fs::path directory = fs::temp_directory_path() /
                         ("bankvault-browse-test-" +
                          to_string(chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(directory);

    try {
        Key key{};
        BankStore store(directory / "deposits.bin", key);
        store.create();
        for (int number : {3, 1, 2}) {
            Deposit deposit{"0000000000000000000" + to_string(number),
                            "Тестовый вкладчик",
                            "Накопительный",
                            "2026-11-01",
                            static_cast<uint64_t>(number == 3 ? 5000000 : 10000000),
                            1000,
                            12};
            store.add(deposit);
        }
        string original = readBytes(directory / "deposits.bin");

        auto collect = [&](const BrowseOptions& options) {
            vector<string> accounts;
            size_t count = browseDeposits(store, options, [&](const Deposit& deposit) {
                accounts.push_back(deposit.account);
            });
            expect(count == accounts.size(), "Неверное количество найденных вкладов.");
            return accounts;
        };
        auto hasOrder = [](const vector<string>& accounts, const string& digits) {
            if (accounts.size() != digits.size()) {
                return false;
            }
            for (size_t i = 0; i < accounts.size(); ++i) {
                if (accounts[i].empty() || accounts[i].back() != digits[i]) {
                    return false;
                }
            }
            return true;
        };

        BrowseOptions options;
        expect(hasOrder(collect(options), "312"), "Нарушен исходный порядок.");
        options.order = BrowseOrder::Ascending;
        expect(hasOrder(collect(options), "312"), "Ошибка сортировки по возрастанию.");
        options.order = BrowseOrder::Descending;
        expect(hasOrder(collect(options), "123"), "Ошибка сортировки по убыванию.");

        options.order = BrowseOrder::Original;
        options.minimumEnabled = true;
        options.minimumKopecks = 10000000;
        expect(hasOrder(collect(options), "12"), "Граница фильтра должна включаться.");
        options.order = BrowseOrder::Descending;
        expect(hasOrder(collect(options), "12"), "Ошибка сочетания фильтра и сортировки.");
        options.minimumKopecks = 10000001;
        expect(collect(options).empty(), "Ожидается пустой результат.");
        options = BrowseOptions{};
        expect(hasOrder(collect(options), "312"), "Сброс не восстановил исходный порядок.");
        expect(readBytes(directory / "deposits.bin") == original,
               "Сортировка или фильтрация изменили исходный файл.");

        fs::remove_all(directory);
        cout << "PASS: сортировка, фильтрация, сброс и неизменность базы.\n";
    } catch (...) {
        fs::remove_all(directory);
        throw;
    }
}
