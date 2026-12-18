#include "Auth.h"
#include "CredentialRules.h"
#include "ServiceStore.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <sys/stat.h>
#include <unistd.h>

using namespace std;
namespace fs = filesystem;

namespace {
void require(bool value, const char* message) {
    if (!value)
        throw runtime_error(message);
}

template <class F> void rejects(F operation, const char* message) {
    bool rejected = false;
    try {
        operation();
    } catch (const exception&) {
        rejected = true;
    }
    require(rejected, message);
}

string bytes(const fs::path& path) {
    ifstream in(path, ios::binary);
    return string((istreambuf_iterator<char>(in)), {});
}
}

int main() {
    char pattern[] = "/tmp/bank-credentials-XXXXXX";
    if (!mkdtemp(pattern))
        return 1;
    fs::path root(pattern);
    try {
        const string fullName = "Короткевич Кирилл Олегович";
        for (const string& login :
             {fullName, string("Ёжиков Пётр Ильич"), string("Smith Alice Jane")})
            validateNewLogin(login);
        for (const string& login :
             {"Кирилл12", "Кирилл", "Короткевич Кирилл", "Короткевич Кирилл Олегович Лишнее",
              "короткевич Кирилл Олегович", "КОРОТКЕВИЧ Кирилл Олегович",
              "Короткевич Кирилл Олегович12", "Короткевич Кирилл Alice",
              "Короткевич Кирилл Олегович!", "Короткевич К О", "Короткевич Кирилл Олегович١",
              "Короткевич Кирилл Олегович１２"})
            rejects(
                [&] {
                    validateNewLogin(login);
                },
                "Некорректный логин принят.");
        for (const string& login : {" Короткевич Кирилл Олегович", "Короткевич Кирилл Олегович ",
                                    "Короткевич  Кирилл Олегович", "Кирилл                ",
                                    "Короткевич\tКирилл Олегович", "Короткевич Кирилл Олегович"}) {
            bool spacingError = false;
            try {
                validateNewLogin(login);
            } catch (const exception& e) {
                spacingError = string(e.what()).find("количество пробелов") != string::npos;
            }
            require(spacingError, "Нет понятного сообщения о лишних пробелах.");
        }
        rejects(
            [] {
                validateNewLogin(string(81, 'a'));
            },
            "Принят слишком длинный логин.");
        rejects(
            [] {
                validateNewLogin(string("a\xffz", 3));
            },
            "Принят повреждённый UTF-8.");
        validateNewPassword("Abcd1234");
        validateNewPassword("Abcd1234Efgh5678");
        validateNewPassword("Секрет12");
        validateNewPassword("СекретабСекрет12");
        for (const string& password :
             {"short", "abcdefgh", "12345678", "Abcd123", "Abcd1234Efgh56789", "aaaaaaaa",
              "        ", "Секрета", "СекретабСекретабы"})
            rejects(
                [&] {
                    validateNewPassword(password);
                },
                "Принят пароль вне границ 8–16 или простой пароль.");
        rejects(
            [] {
                validateNewPassword(string(65, 'x'));
            },
            "Принят слишком длинный пароль.");
        rejects(
            [] {
                validateNewPassword(string("valid\0password", 14));
            },
            "Принят управляющий символ.");

        string password = temporaryDemoPassword();
        require(password.size() == 16, "Временный пароль не соответствует правилам.");
        validateNewPassword(password);
        mode_t previousMask = umask(0);
        Auth first(root / "first.bin");
        first.setup(fullName, password);
        umask(previousMask);
        struct stat info{};
        require(stat((root / "first.bin").c_str(), &info) == 0 && (info.st_mode & 0777) == 0600,
                "Неверные права учётной записи.");
        string original = bytes(root / "first.bin");
        require(original.find(password) == string::npos, "Пароль записан открытым текстом.");
        Auth second(root / "second.bin");
        second.setup(fullName, password);
        require(original != bytes(root / "second.bin"), "Соль повторяется.");
        rejects(
            [&] {
                first.setup("Другой", temporaryDemoPassword());
            },
            "Перезаписана существующая учётная запись.");
        require(bytes(root / "first.bin") == original, "Изменён существующий файл.");
        auto credential = first.login(fullName, password);
        clearKey(credential);
        string salt = randomBytes(16),
               legacyPassword = temporaryDemoPassword() + temporaryDemoPassword();
        auto hash = deriveKey(legacyPassword, salt + "AUTH");
        {
            ofstream out(root / "legacy.bin", ios::binary);
            out << "BAUTH1\nКирилл12\n";
            out.write(salt.data(), salt.size());
            out.write(reinterpret_cast<const char*>(hash.data()), hash.size());
        }
        clearKey(hash);
        auto old = Auth(root / "legacy.bin").login("Кирилл12", legacyPassword);
        clearKey(old);

        auto key = deriveKey(temporaryDemoPassword(), randomBytes(16));
        ServiceStore store(root / "service", key);
        clearKey(key);
        string admin = temporaryDemoPassword(), client = temporaryDemoPassword(),
               wrong = temporaryDemoPassword();
        store.setupAdmin("Сидоров Сергей Сергеевич", admin);
        store.registerClient(fullName, client);
        rejects(
            [&] {
                store.registerClient("Кирилл12", client);
            },
            "Сервер принял логин с цифрами.");
        rejects(
            [&] {
                store.registerClient("Петров Пётр Петрович", "short");
            },
            "Сервер принял короткий пароль.");
        require(store.authenticate(fullName, client), "Правильные данные отклонены.");
        for (int i = 0; i < 5; ++i)
            require(!store.authenticate(fullName, wrong), "Принят неверный пароль.");
        rejects(
            [&] {
                store.authenticate(fullName, client);
            },
            "Не ограничен перебор пароля.");
        require(store.authenticateAdmin("Сидоров Сергей Сергеевич", admin),
                "Ограничение затронуло другую роль.");
        require(fs::directory_iterator(root / "service") != fs::directory_iterator(),
                "Хранилище не создано.");
        cout << "Логины, пароли, соль, права, совместимость и ограничение попыток: успешно.\n";
        fs::remove_all(root);
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        fs::remove_all(root);
        return 1;
    }
}
