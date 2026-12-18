#include "CredentialRules.h"
#include "ServiceStore.h"
#include <cassert>
#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <unistd.h>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
const std::string testSecret2 = temporaryDemoPassword();
const std::string testSecret3 = temporaryDemoPassword();
const std::string testSecret4 = temporaryDemoPassword();
}

using namespace std;
namespace fs = filesystem;

int main() {
    char temp[] = "/tmp/bank-service-test-XXXXXX";
    char* folder = mkdtemp(temp);
    if (!folder)
        return 1;
    try {
        Key key = deriveKey(testSecret0.c_str(), "test-server-salt");
        ServiceStore store(folder, key);
        clearKey(key);
        store.registerClient("Иванов Иван Иванович", testSecret2.c_str());
        store.registerClient("Петров Пётр Петрович", testSecret3.c_str());
        if (store.hasAdmin())
            throw runtime_error("Регистрация клиента создала администратора.");
        store.setupAdmin("Сидоров Сергей Сергеевич", testSecret1.c_str());
        if (!store.authenticateAdmin("Сидоров Сергей Сергеевич", testSecret1.c_str()))
            throw runtime_error(
                "Не удалось отдельно создать администратора после регистрации клиентов.");
        if (!store.authenticate("Иванов Иван Иванович", testSecret2.c_str()) ||
            store.authenticate("Иванов Иван Иванович", testSecret4.c_str()))
            throw runtime_error("Ошибка проверки пароля");
        store.addDeposit("Иванов Иван Иванович", testSecret2.c_str(),
                         {"00000000000000000001", "Иванов Иван Иванович", "Долгосрочный",
                          "2026-12-01", 10000, 100, 12});
        store.addDeposit("Петров Пётр Петрович", testSecret3.c_str(),
                         {"00000000000000000002", "Петров Пётр Петрович", "Долгосрочный",
                          "2026-12-01", 20000, 100, 12});
        if (store.clientDeposits("Иванов Иван Иванович", testSecret2.c_str()).size() != 1 ||
            store.clientDeposits("Петров Пётр Петрович", testSecret3.c_str()).size() != 1 ||
            store.clientDeposits("Петров Пётр Петрович", testSecret3.c_str())[0].account !=
                "00000000000000000002")
            throw runtime_error("Ошибка разделения хранилищ");
        if (store.allDeposits("Сидоров Сергей Сергеевич", testSecret1.c_str()).size() != 2)
            throw runtime_error("Администратор не видит вклады");
        bool denied = false;
        try {
            store.clientDeposits("Иванов Иван Иванович", testSecret3.c_str());
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Разрешён доступ к чужому вкладу");
        denied = false;
        try {
            store.allDeposits("Петров Пётр Петрович", testSecret3.c_str());
        } catch (const exception&) {
            denied = true;
        }
        if (!denied)
            throw runtime_error("Клиент получил права администратора");
        for (const auto& entry : fs::directory_iterator(folder)) {
            if (!entry.is_directory())
                continue;
            ifstream input(entry.path() / "deposits.bin", ios::binary);
            string bytes((istreambuf_iterator<char>(input)), {});
            if (bytes.find("Иванов") != string::npos || bytes.find("Петров") != string::npos)
                throw runtime_error("Данные вкладчика не зашифрованы");
        }
        fs::remove_all(folder);
        return 0;
    } catch (...) {
        fs::remove_all(folder);
        return 1;
    }
}
