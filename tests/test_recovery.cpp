#include "CredentialRules.h"
#include "Auth.h"
#include "BankStore.h"
#include "Operators.h"
#include "Recovery.h"
#include <filesystem>
#include <fstream>
#include <iostream>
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

int main() {
    char pattern[] = "/tmp/bankvault-recovery-XXXXXX";
    char* temporary = mkdtemp(pattern);
    if (!temporary)
        return 1;
    filesystem::path root(temporary), folder = root / "data", recovery = root / "recovery.key";
    try {
        Auth admin(folder / "account.bin");
        admin.setup("Сидоров Сергей Сергеевич", testSecret0.c_str());
        Key original = admin.login("Сидоров Сергей Сергеевич", testSecret0.c_str());
        BankStore store(folder / "deposits.bin", original);
        store.create();
        Operators operators(folder);
        operators.setPassword("Смирнов Алексей Андреевич", testSecret1.c_str(), original, false);
        createRecovery(folder, recovery, original);
        admin.changePassword("Сидоров Сергей Сергеевич", testSecret0.c_str(), testSecret2.c_str());
        Key changed = admin.login("Сидоров Сергей Сергеевич", testSecret2.c_str());
        Key op = operators.login("Смирнов Алексей Андреевич", testSecret1.c_str());
        if (original != changed || original != op)
            throw runtime_error("При смене пароля изменился ключ базы");
        bool rejected = false;
        try {
            auto wrong = admin.login("Сидоров Сергей Сергеевич", testSecret0.c_str());
            clearKey(wrong);
        } catch (...) {
            rejected = true;
        }
        if (!rejected)
            throw runtime_error("Старый пароль принят");
        auto badFile = root / "bad.key";
        {
            ofstream bad(badFile);
            bad << "неверный ключ";
        }
        rejected = false;
        try {
            recoverAdmin(folder, badFile, testSecret3.c_str());
        } catch (...) {
            rejected = true;
        }
        if (!rejected || admin.login("Сидоров Сергей Сергеевич", testSecret2.c_str()) != original)
            throw runtime_error("Неверный ключ изменил доступ");
        recoverAdmin(folder, recovery, testSecret3.c_str());
        Key restored = admin.login("Сидоров Сергей Сергеевич", testSecret3.c_str());
        if (restored != original ||
            operators.login("Смирнов Алексей Андреевич", testSecret1.c_str()) != original ||
            !store.verifyIntegrity())
            throw runtime_error("Не удалось восстановить доступ к общей базе");
        auto newer = root / "new-recovery.key";
        createRecovery(folder, newer, original);
        rejected = false;
        try {
            recoverAdmin(folder, recovery, testSecret4.c_str());
        } catch (...) {
            rejected = true;
        }
        if (!rejected)
            throw runtime_error("Старый ключ восстановления не отключён");
        clearKey(original);
        clearKey(changed);
        clearKey(op);
        clearKey(restored);
        filesystem::remove_all(root);
        return 0;
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        filesystem::remove_all(root);
        return 1;
    }
}
