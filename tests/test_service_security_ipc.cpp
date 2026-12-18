#include "ServiceClient.h"
#include "SecurityTools.h"
#include "CredentialRules.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <signal.h>
#include <unistd.h>
#include <iostream>
#include <stdexcept>
#include <cstring>
using namespace std;
namespace fs = filesystem;

void require(bool condition, const char* text) {
    if (!condition)
        throw runtime_error(text);
}

template <class F> void rejects(F f, const char* text) {
    bool denied = false;
    try {
        f();
    } catch (...) {
        denied = true;
    }
    require(denied, text);
}

void transfer(int fd, void* value, size_t length, bool writing) {
    char* p = static_cast<char*>(value);
    while (length) {
        ssize_t n = writing ? send(fd, p, length, MSG_NOSIGNAL) : recv(fd, p, length, 0);
        if (n <= 0)
            throw runtime_error("Ошибка тестового соединения.");
        p += n;
        length -= n;
    }
}

void sendValue(int fd, const string& value) {
    uint32_t n = htonl(value.size());
    transfer(fd, &n, 4, true);
    if (!value.empty())
        transfer(fd, const_cast<char*>(value.data()), value.size(), true);
}

string receiveValue(int fd) {
    uint32_t n;
    transfer(fd, &n, 4, false);
    n = ntohl(n);
    if (n > security::maxBlob)
        throw runtime_error("Слишком большой ответ.");
    string result(n, '\0');
    if (n)
        transfer(fd, result.data(), n, false);
    return result;
}

vector<string> raw(const fs::path& socketPath, const string& command, const string& name,
                   const string& password, bool admin, const string& token, const string& id,
                   const string& argument, bool disconnect = false) {
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw runtime_error("Сокет не создан.");
    try {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        memcpy(address.sun_path, socketPath.c_str(), socketPath.string().size() + 1);
        if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address))
            throw runtime_error("Тестовый сервер недоступен.");
        for (const auto& field : vector<string>{"BANKVAULT-2", command, name, password,
                                                admin ? "1" : "0", token, id, argument})
            sendValue(fd, field);
        if (disconnect) {
            close(fd);
            return {};
        }
        auto status = receiveValue(fd);
        if (status != "OK")
            throw runtime_error(receiveValue(fd));
        size_t n = stoul(receiveValue(fd));
        vector<string> result;
        while (n--)
            result.push_back(receiveValue(fd));
        close(fd);
        return result;
    } catch (...) {
        close(fd);
        throw;
    }
}

int main(int argc, char** argv) {
    if (argc != 2)
        return 1;
    char pattern[] = "/tmp/bank-security-ipc-XXXXXX";
    if (!mkdtemp(pattern))
        return 1;
    fs::path base(pattern), socketPath = base / "socket", keyFile = base / "key";
    pid_t server = -1;
    try {
        security::write(keyFile, randomBytes(32));
        server = fork();
        if (!server) {
            auto root = (base / "store").string();
            execl(argv[1], argv[1], root.c_str(), keyFile.c_str(), socketPath.c_str(), nullptr);
            _exit(127);
        }
        if (server < 0)
            throw runtime_error("Ошибка запуска тестового сервера.");
        for (int i = 0; i < 100 && !fs::exists(socketPath); ++i)
            usleep(20000);
        const string adminName = "Сидоров Сергей Сергеевич", clientName = "Иванов Иван Иванович";
        string adminPass = temporaryDemoPassword(), clientPass = temporaryDemoPassword(),
               backupPass = temporaryDemoPassword();
        ServiceClient admin(socketPath, adminName, adminPass, true),
            client(socketPath, clientName, clientPass);
        admin.setupAdmin();
        client.registerClient();
        admin.authenticate();
        client.authenticate();
        auto id = [] {
            return security::hex(randomBytes(16));
        };
        auto session = raw(socketPath, "LOGIN", clientName, clientPass, false, "", id(), "").at(0);
        Deposit d{"00000000000000000001", clientName, "Срочный", "2026-01-31", 10000, 1000, 1};
        string operationId = id();
        raw(socketPath, "ADD", clientName, clientPass, false, session, operationId, encode(d),
            true);
        raw(socketPath, "ADD", clientName, clientPass, false, session, operationId, encode(d));
        require(client.list().size() == 1 && client.history().size() == 1,
                "Операция повторилась после потери ответа.");
        rejects(
            [&] {
                raw(socketPath, "DELETE", clientName, clientPass, false, session, operationId,
                    d.account);
            },
            "Изменено содержимое повторного запроса.");
        rejects(
            [&] {
                raw(socketPath, "ALL", clientName, clientPass, true, session, id(), "");
            },
            "Клиент повысил роль.");
        rejects(
            [&] {
                raw(socketPath, "LIST", clientName, clientPass, false, "", id(), "");
            },
            "Сервер разрешил обход сеанса.");
        string archive = admin.backup(backupPass);
        admin.rotateKey();
        admin.authenticate();
        client.unlock(clientPass);
        require(client.list().size() == 1 && admin.list().size() == 1,
                "Смена ключа через IPC повредила данные.");
        d.kopecks = 20000;
        client.update(d);
        admin.restoreBackup(archive, backupPass);
        admin.authenticate();
        client.unlock(clientPass);
        require(client.list().at(0).kopecks == 10000, "Восстановление через IPC не выполнено.");
        string recovery = admin.createRecovery();
        string seed = security::fromBase32(admin.beginMfa());
        auto oldAdminSession =
            raw(socketPath, "ADMIN_LOGIN", adminName, adminPass, true, "", id(), "").at(0);
        string code = security::totp(seed, time(nullptr));
        admin.finishMfa(code);
        require(admin.mfaEnabled(), "MFA не включился через IPC.");
        rejects(
            [&] {
                raw(socketPath, "ALL", adminName, adminPass, true, oldAdminSession, id(), "");
            },
            "Старый сеанс не отозван после включения MFA.");
        ServiceClient another(socketPath, adminName, adminPass, true);
        rejects(
            [&] {
                another.authenticate();
            },
            "MFA обойдён через IPC.");
        another.authenticate(security::totp(seed, time(nullptr) + 30));
        require(another.list().size() == 1, "Вход с TOTP не работает.");
        rejects(
            [&] {
                raw(socketPath, "ALL", adminName, adminPass, true, string(64, '0'), id(), "");
            },
            "Принят выдуманный сеанс.");
        another.lock();
        require(another.isLocked(), "Клиент не блокируется.");
        rejects(
            [&] {
                another.list();
            },
            "Заблокированный клиент отправляет запросы.");
        ServiceClient recovered(socketPath, adminName, temporaryDemoPassword(), true);
        recovered.restorePassword(recovery);
        recovered.authenticate();
        require(!recovered.mfaEnabled(),
                "Восстановление доступа через IPC не сбросило потерянный второй фактор.");
        kill(server, SIGTERM);
        waitpid(server, nullptr, 0);
        server = -1;
        fs::remove_all(base);
        cout << "IPC: потеря ответа, повтор запроса, роли, сеансы, MFA, копия и смена ключа — "
                "успешно.\n";
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        if (server > 0) {
            kill(server, SIGTERM);
            waitpid(server, nullptr, 0);
        }
        fs::remove_all(base);
        return 1;
    }
}
