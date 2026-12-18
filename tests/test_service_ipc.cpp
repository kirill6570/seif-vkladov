#include "CredentialRules.h"
#include "ServiceClient.h"
#include "Crypto.h"
#include <fcntl.h>
#include <signal.h>
#include <sys/wait.h>
#include <unistd.h>
#include <filesystem>
#include <iostream>
#include <stdexcept>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
const std::string testSecret2 = temporaryDemoPassword();
const std::string testSecret3 = temporaryDemoPassword();
const std::string testSecret4 = temporaryDemoPassword();
const std::string testSecret5 = temporaryDemoPassword();
}

using namespace std;
namespace fs = filesystem;

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    char name[] = "/tmp/bank-ipc-XXXXXX";
    char* temp = mkdtemp(name);
    if (!temp)
        return 1;
    fs::path dir(temp), key = dir / "key", sock = dir / "sock", data = dir / "data";
    pid_t server = -1;
    try {
        string bytes = randomBytes(32);
        int fd = open(key.c_str(), O_CREAT | O_EXCL | O_WRONLY, 0600);
        if (fd < 0 || write(fd, bytes.data(), bytes.size()) != static_cast<ssize_t>(bytes.size()))
            throw runtime_error("Не создан ключ теста.");
        close(fd);
        server = fork();
        if (server == 0) {
            execl(argv[1], argv[1], data.c_str(), key.c_str(), sock.c_str(), nullptr);
            _exit(127);
        }
        if (server < 0)
            throw runtime_error("Не запущен сервер.");
        for (int i = 0; i < 100 && !fs::exists(sock); ++i)
            usleep(20000);
        ServiceClient admin(sock, "Сидоров Сергей Сергеевич", testSecret0.c_str(), true);
        if (admin.hasAdmin())
            throw runtime_error("Неожиданный администратор.");
        ServiceClient alice(sock, "Иванов Иван Иванович", testSecret1.c_str()),
            bob(sock, "Петров Пётр Петрович", testSecret2.c_str());
        alice.registerClient();
        bob.registerClient();
        alice.authenticate();
        bob.authenticate();
        if (admin.hasAdmin())
            throw runtime_error("Клиент назначен администратором при регистрации.");
        admin.setupAdmin();
        admin.authenticate();
        Deposit a{"00000000000000000001",
                  "Иванов Иван Иванович",
                  "Долгосрочный",
                  "2026-12-01",
                  10000,
                  100,
                  12};
        Deposit b{"00000000000000000002",
                  "Петров Пётр Петрович",
                  "Долгосрочный",
                  "2026-12-01",
                  20000,
                  100,
                  12};
        alice.add(a);
        bob.add(b);
        auto rejects = [&](const Deposit& invalid) {
            bool denied = false;
            try {
                alice.update(invalid);
            } catch (const exception&) {
                denied = true;
            }
            if (!denied)
                throw runtime_error("Сервер принял некорректный вклад.");
            auto rows = alice.list();
            if (rows.size() != 1 || encode(rows[0]) != encode(a))
                throw runtime_error("Отклонённый ввод изменил сохранённый вклад.");
        };
        for (const string owner : {"123 456 789", "Иванов Иван", "Иванов  Иван Иванович",
                                   "Иванов Иван Иванович ", "Иванов Ivаn Иванович"}) {
            Deposit invalid = a;
            invalid.owner = owner;
            rejects(invalid);
        }
        for (const string product : {"3212крутой", "123", "Произвольный", " Накопительный", ""}) {
            Deposit invalid = a;
            invalid.product = product;
            if (product.empty()) {
                bool denied = false;
                try {
                    validateInput(invalid);
                } catch (...) {
                    denied = true;
                }
                if (!denied)
                    throw runtime_error("Принят пустой продукт.");
            } else
                rejects(invalid);
        }
        {
            Deposit invalid = a;
            invalid.kopecks = 0;
            rejects(invalid);
        }
        for (const auto& product : bankProducts()) {
            for (auto term : productTerms(product)) {
                Deposit valid = a;
                valid.product = product;
                valid.months = term;
                validateInput(valid);
            }
        }
        for (const string suffix :
             {"-1\n100\n12\n", "100\n-4294967295\n12\n", "100\n100\n4294967297\n",
              "100.5\n100\n12\n", "18446744073709551616\n100\n12\n"}) {
            bool denied = false;
            try {
                decode(a.account + "\n" + a.owner + "\n" + a.product + "\n" + a.opened + "\n" +
                       suffix);
            } catch (...) {
                denied = true;
            }
            if (!denied)
                throw runtime_error("Принят неверный числовой формат.");
        }
        {
            Deposit legacy = a;
            legacy.owner = "Старое имя";
            legacy.product = "3212старое";
            if (decode(encode(legacy)).product != legacy.product)
                throw runtime_error("Нарушена совместимость старых записей.");
        }
        {
            ServiceClient reopened(sock, "Иванов Иван Иванович", testSecret1.c_str());
            reopened.authenticate();
            auto records = reopened.list();
            if (records.size() != 1 || records[0].account != a.account ||
                records[0].kopecks != a.kopecks)
                throw runtime_error("Вклад не сохранился после повторного входа.");
        }
        kill(server, SIGTERM);
        waitpid(server, nullptr, 0);
        server = -1;
        fs::remove(sock);
        server = fork();
        if (server == 0) {
            execl(argv[1], argv[1], data.c_str(), key.c_str(), sock.c_str(), nullptr);
            _exit(127);
        }
        if (server < 0)
            throw runtime_error("Не удалось перезапустить сервер.");
        for (int i = 0; i < 100 && !fs::exists(sock); ++i)
            usleep(20000);
        alice.authenticate();
        bob.authenticate();
        admin.authenticate();
        auto reopenedRecords = alice.list();
        if (reopenedRecords.size() != 1 || reopenedRecords[0].account != a.account ||
            reopenedRecords[0].kopecks != a.kopecks || admin.list().size() != 2)
            throw runtime_error("Вклады не сохранились после перезапуска сервера.");
        Deposit found;
        if (!alice.find(a.account, found) || found.account != a.account ||
            bob.find(a.account, found) || !admin.find(a.account, found))
            throw runtime_error("Ошибка поиска и разграничения доступа.");
        bool duplicateDenied = false;
        try {
            bob.add(a);
        } catch (const exception&) {
            duplicateDenied = true;
        }
        if (!duplicateDenied)
            throw runtime_error("Одинаковые номера вкладов у разных клиентов.");
        if (alice.list().size() != 1 || bob.list().size() != 1 || admin.list().size() != 2 ||
            bob.list()[0].account != b.account)
            throw runtime_error("Нарушено разделение вкладов.");
        alice.verify();
        admin.verify();
        if (alice.exportMinimum(10000) != 1 || alice.selected().size() != 1 ||
            admin.exportMinimum(15000) != 1 || admin.selected()[0].account != b.account)
            throw runtime_error("Ошибка формирования выборки.");
        ServiceClient impostor(sock, "Иванов Иван Иванович", testSecret2.c_str());
        bool denied = false;
        try {
            impostor.list();
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Чужой пароль принят.");
        ServiceClient fakeAdmin(sock, "Петров Пётр Петрович", testSecret2.c_str(), true);
        denied = false;
        try {
            fakeAdmin.list();
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Клиент получил доступ администратора.");
        ServiceClient borrowedPassword(sock, "Сидоров Сергей Сергеевич", testSecret1.c_str(), true);
        denied = false;
        try {
            borrowedPassword.authenticate();
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Пароль клиента принят для учётной записи администратора.");
        string recovery = alice.createRecovery();
        ServiceClient restored(sock, "Иванов Иван Иванович", testSecret3.c_str());
        denied = false;
        try {
            restored.restorePassword(string(32, 'x'));
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Принят неверный ключ восстановления.");
        restored.restorePassword(recovery);
        restored.authenticate();
        if (restored.list().size() != 1)
            throw runtime_error("Вклад потерян при восстановлении доступа.");
        denied = false;
        try {
            alice.authenticate();
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Старый пароль продолжает работать.");
        a.kopecks = 30000;
        restored.update(a);
        if (restored.list()[0].kopecks != 30000)
            throw runtime_error("Изменение не сохранено.");
        restored.erase(a.account);
        if (!restored.list().empty() || admin.list().size() != 1)
            throw runtime_error("Вклад не удалён.");
        string adminRecovery = admin.createRecovery();
        admin.changePassword(testSecret4.c_str());
        if (admin.list().size() != 1)
            throw runtime_error("Данные недоступны после смены пароля.");
        ServiceClient restoredAdmin(sock, "Сидоров Сергей Сергеевич", testSecret5.c_str(), true);
        restoredAdmin.restorePassword(adminRecovery);
        restoredAdmin.authenticate();
        if (restoredAdmin.list().size() != 1)
            throw runtime_error("Ошибка восстановления администратора.");
        kill(server, SIGTERM);
        waitpid(server, nullptr, 0);
        fs::remove_all(dir);
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        if (server > 0) {
            kill(server, SIGTERM);
            waitpid(server, nullptr, 0);
        }
        fs::remove_all(dir);
        return 1;
    }
}
