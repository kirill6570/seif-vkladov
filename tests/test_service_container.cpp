#include "CredentialRules.h"
#include "ServiceClient.h"
#include <iostream>
#include <stdexcept>
#include <unistd.h>

namespace {
const std::string testSecret0 = temporaryDemoPassword();
const std::string testSecret1 = temporaryDemoPassword();
const std::string testSecret2 = temporaryDemoPassword();
}

using namespace std;

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    try {
        if (access("/var/lib/bankvault/server.key", F_OK) == 0)
            throw runtime_error("Ключ сервера доступен клиенту.");
        ServiceClient admin(argv[1], "Сидоров Сергей Сергеевич", testSecret0.c_str(), true);
        if (admin.hasAdmin())
            throw runtime_error("Тест требует чистое хранилище.");
        admin.setupAdmin();
        admin.authenticate();
        ServiceClient a(argv[1], "Иванов Иван Иванович", testSecret1.c_str()),
            b(argv[1], "Петров Пётр Петрович", testSecret2.c_str());
        a.registerClient();
        b.registerClient();
        a.add({"00000000000000000001", "Иванов Иван Иванович", "Долгосрочный", "2026-12-01", 10000,
               100, 12});
        if (a.list().size() != 1 || !b.list().empty() || admin.list().size() != 1)
            throw runtime_error("Ошибка проверки прав.");
        cout << "Контейнеры: сокет, разграничение, ключ сервера — успешно.\n";
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        return 1;
    }
}
