#include "CredentialRules.h"
#include "BankStore.h"
#include "Auth.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
}

using namespace std;
namespace fs = filesystem;

void expect(bool x) {
    if (!x) {
        throw runtime_error("Проверка не пройдена");
    }
}

template <class F> void fails(F f) {
    bool failed = false;
    try {
        f();
    } catch (const exception&) {
        failed = true;
    }
    expect(failed);
}

int main() {
    auto directory =
        fs::temp_directory_path() /
        ("bankvault-test-" + to_string(chrono::steady_clock::now().time_since_epoch().count()));
    fs::create_directory(directory);
    try {
        Auth auth(directory / "account.bin");
        auth.setup("Короткевич Кирилл Олегович", testSecret0.c_str());
        fails([&] {
            auth.login("Короткевич Кирилл Олегович", "wrong");
        });
        Key key = auth.login("Короткевич Кирилл Олегович", testSecret0.c_str());
        auto a = seal("данные", key), b = seal("данные", key);
        expect(a != b);
        expect(unseal(a, key) == "данные");
        a.back() ^= 1;
        fails([&] {
            unseal(a, key);
        });
        Key wrong{};
        fails([&] {
            unseal(b, wrong);
        });
        BankStore db(directory / "deposits.bin", key);
        db.create();
        fails([&] {
            db.create();
        });
        Deposit d{"00000000000000000001",
                  "Тестовый Вкладчик",
                  "Накопительный",
                  "2026-11-20",
                  10000000,
                  1000,
                  12};
        db.add(d);
        fails([&] {
            db.add(d);
        });
        Deposit found;
        expect(db.find(d.account, found) && found.owner == d.owner);
        expect(projectedInterest(d) == 1000000);
        auto second = d;
        second.account = "00000000000000000002";
        second.kopecks = 5000000;
        db.add(second);
        d.owner = "Изменённый Вкладчик";
        db.update(d);
        expect(db.find(d.account, found) && found.owner == d.owner);
        auto rows = db.sorted(false);
        expect(rows.size() == 2 && rows[0].account == second.account);
        expect(db.exportMinimum(directory / "selected.bin", 8000000) == 1);
        BankStore selected(directory / "selected.bin", key);
        expect(selected.find(d.account, found));
        auto source = directory / "deposits.bin";
        ifstream whole(source, ios::binary);
        string original((istreambuf_iterator<char>(whole)), {});
        auto firstSize = static_cast<unsigned char>(original[8]) |
                         (static_cast<unsigned char>(original[9]) << 8);
        size_t split = 12 + firstSize;
        size_t end = original.size() - 60;
        for (const auto& modified : {original.substr(0, 8) + original.substr(split),
                                     original.substr(0, 8) + original.substr(split, end - split) +
                                         original.substr(8, split - 8) + original.substr(end)}) {
            ofstream out(source, ios::binary | ios::trunc);
            out << modified;
            out.close();
            fails([&] {
                db.verifyIntegrity();
            });
        }
        ofstream restore(source, ios::binary | ios::trunc);
        restore << original;
        restore.close();
        expect(db.verifyIntegrity());
        db.erase(second.account);
        expect(!db.find(second.account, found));
        fails([&] {
            auto source = directory / "deposits.bin";
            ifstream whole(source, ios::binary);
            string original((istreambuf_iterator<char>(whole)), {});
            auto firstSize = static_cast<unsigned char>(original[8]) |
                             (static_cast<unsigned char>(original[9]) << 8);
            size_t split = 12 + firstSize;
            size_t end = original.size() - 60;
            for (const auto& modified :
                 {original.substr(0, 8) + original.substr(split),
                  original.substr(0, 8) + original.substr(split, end - split) +
                      original.substr(8, split - 8) + original.substr(end)}) {
                ofstream out(source, ios::binary | ios::trunc);
                out << modified;
                out.close();
                fails([&] {
                    db.verifyIntegrity();
                });
            }
            ofstream restore(source, ios::binary | ios::trunc);
            restore << original;
            restore.close();
            expect(db.verifyIntegrity());
            db.erase(second.account);
        });
        BankStore reopened(directory / "deposits.bin", key);
        expect(reopened.find(d.account, found));
        ifstream input(directory / "deposits.bin", ios::binary);
        string bytes((istreambuf_iterator<char>(input)), {});
        expect(bytes.find(d.owner) == string::npos);
        expect(bytes.find(d.account) == string::npos);
        {
            fstream file(directory / "deposits.bin", ios::in | ios::out | ios::binary);
            file.seekp(-1, ios::end);
            file.put(static_cast<char>(bytes.back() ^ 1));
        }
        fails([&] {
            db.each([](const Deposit&) {
            });
        });
        auto invalid = d;
        invalid.opened = "2026-02-30";
        fails([&] {
            validate(invalid);
        });
        clearKey(key);
        fs::remove_all(directory);
        cout << "PASS: вход, неверный пароль, AES-GCM, случайный nonce, подмена, CRUD, дубликаты, "
                "поиск, сортировка, второй файл, повторный запуск, проценты и дата.\n";
    } catch (...) {
        fs::remove_all(directory);
        throw;
    }
}
