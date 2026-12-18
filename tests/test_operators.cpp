#include "CredentialRules.h"
#include "Operators.h"
#include "BankStore.h"
#include <filesystem>
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
const std::string testSecret2 = temporaryDemoPassword();
const std::string testSecret3 = temporaryDemoPassword();
}

using namespace std;

int main() {
    char temp[] = "/tmp/bankvault-operators-XXXXXX";
    if (!mkdtemp(temp))
        return 1;
    filesystem::path folder(temp);
    try {
        Key original = deriveKey(testSecret0.c_str(), "test salt");
        BankStore admin(folder / "deposits.bin", original);
        admin.create();
        Operators accounts(folder);
        accounts.setPassword("Смирнов Алексей Андреевич", testSecret1.c_str(), original, false);
        Key operatorKey = accounts.login("Смирнов Алексей Андреевич", testSecret1.c_str());
        if (operatorKey != original)
            throw runtime_error("Ключ базы не совпадает");
        BankStore operatorStore(folder / "deposits.bin", operatorKey);
        if (!operatorStore.verifyIntegrity())
            throw runtime_error("База не открыта");
        bool rejected = false;
        try {
            auto bad = accounts.login("Смирнов Алексей Андреевич", testSecret2.c_str());
            clearKey(bad);
        } catch (...) {
            rejected = true;
        }
        if (!rejected)
            throw runtime_error("Неверный пароль принят");
        accounts.setPassword("Смирнов Алексей Андреевич", testSecret3.c_str(), original, true);
        rejected = false;
        try {
            auto old = accounts.login("Смирнов Алексей Андреевич", testSecret1.c_str());
            clearKey(old);
        } catch (...) {
            rejected = true;
        }
        if (!rejected)
            throw runtime_error("Старый пароль принят после сброса");
        Key recovered = accounts.login("Смирнов Алексей Андреевич", testSecret3.c_str());
        if (recovered != original ||
            !BankStore(folder / "deposits.bin", recovered).verifyIntegrity())
            throw runtime_error("Доступ к базе не восстановлен");
        accounts.remove("Смирнов Алексей Андреевич");
        if (accounts.exists("Смирнов Алексей Андреевич") || !admin.verifyIntegrity())
            throw runtime_error("Ошибка удаления доступа");
        clearKey(original);
        clearKey(operatorKey);
        clearKey(recovered);
        filesystem::remove_all(folder);
        cout << "Роли и восстановление доступа проверены.\n";
        return 0;
    } catch (const exception& error) {
        filesystem::remove_all(folder);
        cerr << error.what() << '\n';
        return 1;
    }
}
