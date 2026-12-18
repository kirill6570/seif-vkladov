#include "ServiceStore.h"
#include "SessionLock.h"
#include "SecretGuard.h"
#include "SecurityTools.h"
#include <set>
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/stat.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>
#include <cstring>
#include <fstream>
#include <iostream>
#include <openssl/crypto.h>
#include <stdexcept>

using namespace std;
namespace fs = filesystem;

namespace {
void transfer(int fd, void* buffer, size_t size, bool writing) {
    char* p = static_cast<char*>(buffer);
    while (size) {
        ssize_t n = writing ? send(fd, p, size, MSG_NOSIGNAL) : recv(fd, p, size, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            throw runtime_error("Соединение закрыто.");
        }
        p += n;
        size -= static_cast<size_t>(n);
    }
}

string receive(int fd, size_t limit = 65536) {
    uint32_t size;
    transfer(fd, &size, sizeof size, false);
    size = ntohl(size);
    if (size > limit)
        throw runtime_error("Запрос слишком большой.");
    string value(size, '\0');
    if (size)
        transfer(fd, value.data(), size, false);
    return value;
}

void sendField(int fd, const string& value) {
    uint32_t size = htonl(static_cast<uint32_t>(value.size()));
    transfer(fd, &size, sizeof size, true);
    if (!value.empty())
        transfer(fd, const_cast<char*>(value.data()), value.size(), true);
}

Key readKey(const fs::path& path) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        throw runtime_error("Файл ключа сервера недоступен.");
    struct stat st{};
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid() || (st.st_mode & 077) ||
        st.st_size != 32) {
        close(fd);
        throw runtime_error(
            "Файл ключа сервера должен принадлежать пользователю сервера и иметь права 0600.");
    }
    Key key{};
    size_t offset = 0;
    while (offset < key.size()) {
        ssize_t n = read(fd, key.data() + offset, key.size() - offset);
        if (n <= 0) {
            close(fd);
            clearKey(key);
            throw runtime_error("Ошибка чтения ключа сервера.");
        }
        offset += n;
    }
    close(fd);
    return key;
}

void process(int fd, ServiceStore& store) {
    string version = receive(fd, 32);
    if (version != "BANKVAULT-2")
        throw runtime_error("Обновите клиент приложения.");
    string command = receive(fd, 40), login = receive(fd, 120), password = receive(fd, 256);
    SecretGuard passwordGuard(password);
    string role = receive(fd, 1), token = receive(fd, 64), id = receive(fd, 32),
           argument = receive(fd, security::maxBlob);
    SecretGuard argumentGuard(argument), tokenGuard(token);
    bool admin = role == "1";
    try {
        if (role != "0" && role != "1")
            throw runtime_error("Некорректная роль.");
        if (command.size() > 40 || login.size() > 120 || password.size() > 256 ||
            token.size() > 64 || id.size() != 32)
            throw runtime_error("Некорректный запрос.");
        const set<string> adminOnly{"ALL",
                                    "ADMIN_LOGIN",
                                    "SETUP_ADMIN",
                                    "CREATE_ADMIN_RECOVERY",
                                    "RESTORE_ADMIN",
                                    "CHANGE_ADMIN",
                                    "EXPORT_ADMIN",
                                    "VERIFY_ADMIN",
                                    "FIND_ADMIN",
                                    "SELECTED_ADMIN",
                                    "JOURNAL",
                                    "BACKUP",
                                    "RESTORE_BACKUP",
                                    "ROTATE_KEY"};
        const set<string> clientOnly{
            "LOGIN",   "REGISTER", "ADD",    "CREATE", "UPDATE", "DELETE",   "CREATE_RECOVERY",
            "RESTORE", "CHANGE",   "EXPORT", "VERIFY", "FIND",   "SELECTED", "LIST"};
        if ((adminOnly.count(command) && !admin) || (clientOnly.count(command) && admin))
            throw runtime_error("Недостаточно прав для операции.");
        const set<string> publicCommands{"PRODUCTS",    "PRODUCT_TERMS", "HAS_ADMIN",
                                         "SETUP_ADMIN", "REGISTER",      "LOGIN",
                                         "ADMIN_LOGIN", "RESTORE",       "RESTORE_ADMIN"};
        if (!publicCommands.count(command))
            store.authorize(login, password, admin, token);
        auto dispatch = [&]() -> vector<string> {
            if (command == "PRODUCTS")
                return bankProducts();
            if (command == "PRODUCT_TERMS") {
                vector<string> rows;
                for (const auto& product : bankProducts()) {
                    string row = product;
                    for (auto term : productTerms(product))
                        row += "\t" + to_string(term);
                    rows.push_back(row);
                }
                return rows;
            }
            if (command == "HAS_ADMIN")
                return {store.hasAdmin() ? "1" : "0"};
            if (command == "LOGIN" || command == "ADMIN_LOGIN")
                return {store.startSession(login, password, admin, argument)};
            if (command == "LOGOUT") {
                store.endSession(token);
                return {};
            }
            if (command == "SETUP_ADMIN")
                store.setupAdmin(login, password);
            else if (command == "REGISTER")
                store.registerClient(login, password);
            else if (command == "CREATE_RECOVERY" || command == "CREATE_ADMIN_RECOVERY")
                return {store.createRecovery(login, password, admin)};
            else if (command == "CREATE") {
                const auto deposit = decode(generateAccount() + "\n" + argument);
                store.addDeposit(login, password, deposit);
                return {deposit.account};
            } else if (command == "ADD")
                store.addDeposit(login, password, decode(argument));
            else if (command == "UPDATE")
                store.updateDeposit(login, password, decode(argument));
            else if (command == "DELETE")
                store.deleteDeposit(login, password, argument);
            else if (command == "RESTORE" || command == "RESTORE_ADMIN")
                store.restorePassword(login, password, argument, admin);
            else if (command == "CHANGE" || command == "CHANGE_ADMIN")
                store.changePassword(login, password, argument, admin);
            else if (command == "CONFIRM_PASSWORD")
                store.confirmPassword(login, password, admin, argument);
            else if (command == "REVEAL")
                store.securityEvent(login, admin,
                                    argument == "1" ? "Раскрытие номеров вкладов на экране"
                                                    : "Маскирование номеров вкладов");
            else if (command == "MFA_STATUS")
                return {store.mfaEnabled(login, admin) ? "1" : "0"};
            else if (command == "MFA_BEGIN")
                return {store.beginMfa(login, password, admin)};
            else if (command == "MFA_FINISH")
                store.finishMfa(login, password, admin, argument);
            else if (command == "MFA_DISABLE")
                store.disableMfa(login, password, admin, argument);
            else if (command == "HISTORY")
                return store.history(login, password, admin, argument);
            else if (command == "JOURNAL")
                return store.securityJournal(login, password);
            else if (command == "BACKUP")
                return {store.createBackup(login, password, argument)};
            else if (command == "RESTORE_BACKUP") {
                auto fields = security::unpack(argument);
                if (fields.size() != 2)
                    throw runtime_error("Неверный формат копии.");
                SecretGuard guard(fields[1]);
                store.restoreBackup(login, password, fields[0], fields[1]);
            } else if (command == "ROTATE_KEY")
                store.rotateKey(login, password);
            else if (command == "STATEMENT")
                return {store.statement(login, password, admin, argument)};
            else if (command == "EXPORT" || command == "EXPORT_ADMIN") {
                size_t used = 0;
                unsigned long long value = stoull(argument, &used);
                if (argument.empty() || used != argument.size() || argument[0] == '-')
                    throw runtime_error("Некорректная сумма.");
                return {to_string(store.exportMinimum(login, password, value, admin))};
            } else if (command == "VERIFY" || command == "VERIFY_ADMIN") {
                store.verify(login, password, admin);
                store.securityEvent(login, admin, "Проверка целостности хранилища");
            } else if (command == "FIND" || command == "FIND_ADMIN") {
                Deposit d;
                if (store.find(login, password, argument, admin, d)) {
                    store.securityEvent(login, admin, "Просмотр реквизитов вклада");
                    return {encode(d)};
                }
                return {};
            } else if (command == "LIST" || command == "ALL" || command == "SELECTED" ||
                       command == "SELECTED_ADMIN") {
                auto rows = command == "LIST"  ? store.clientDeposits(login, password)
                            : command == "ALL" ? store.allDeposits(login, password)
                                               : store.selectedDeposits(login, password, admin);
                vector<string> out;
                for (const auto& d : rows)
                    out.push_back(encode(d));
                return out;
            } else
                throw runtime_error("Неизвестная команда.");
            return {};
        };
        const set<string> mutations{"SETUP_ADMIN",
                                    "REGISTER",
                                    "CREATE_RECOVERY",
                                    "CREATE_ADMIN_RECOVERY",
                                    "ADD",
                                    "CREATE",
                                    "UPDATE",
                                    "DELETE",
                                    "RESTORE",
                                    "RESTORE_ADMIN",
                                    "CHANGE",
                                    "CHANGE_ADMIN",
                                    "MFA_FINISH",
                                    "MFA_DISABLE",
                                    "EXPORT",
                                    "EXPORT_ADMIN",
                                    "RESTORE_BACKUP",
                                    "ROTATE_KEY"};
        vector<string> result =
            mutations.count(command)
                ? store.executeOnce(login, admin, id, command,
                                    security::pack({security::hash(password), argument}), dispatch)
                : dispatch();
        if (command == "MFA_FINISH")
            store.revokeOtherSessions(token);
        sendField(fd, "OK");
        sendField(fd, to_string(result.size()));
        for (const auto& value : result)
            sendField(fd, value);
    } catch (const exception& error) {
        try {
            store.securityEvent(login, admin,
                                command == "LOGIN" || command == "ADMIN_LOGIN"
                                    ? "Неудачный вход"
                                    : "Отказ в операции " + command,
                                error.what());
        } catch (...) {
        }
        sendField(fd, "ERROR");
        sendField(fd, error.what());
    }
}
}

int main(int argc, char** argv) {
    if (argc != 4) {
        cerr << "Запуск: bankvault_server КАТАЛОГ КЛЮЧ СОКЕТ\n";
        return 1;
    }
    try {
        fs::path root = argv[1], socketPath = argv[3];
        if (socketPath.string().size() >= sizeof(sockaddr_un::sun_path))
            throw runtime_error("Слишком длинный путь сокета.");
        SessionLock lock(root);
        Key key = readKey(argv[2]);
        ServiceStore store(root, key);
        clearKey(key);
        int server = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
        if (server < 0)
            throw runtime_error("Не удалось создать сокет.");
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        memcpy(address.sun_path, socketPath.c_str(), socketPath.string().size() + 1);
        struct stat stale{};
        if (lstat(socketPath.c_str(), &stale) == 0) {
            if (!S_ISSOCK(stale.st_mode) || stale.st_uid != geteuid() ||
                unlink(socketPath.c_str()) != 0) {
                close(server);
                throw runtime_error("Путь сокета уже занят.");
            }
        } else if (errno != ENOENT) {
            close(server);
            throw runtime_error("Путь сокета недоступен.");
        }
        mode_t oldMask = umask(0077);
        int result = bind(server, reinterpret_cast<sockaddr*>(&address), sizeof address);
        umask(oldMask);
        if (result) {
            close(server);
            throw runtime_error("Не удалось создать сокет сервера.");
        }
        if (chmod(socketPath.c_str(), 0660) || listen(server, 8)) {
            close(server);
            unlink(socketPath.c_str());
            throw runtime_error("Не удалось запустить сокет сервера.");
        }
        for (;;) {
            int client = accept4(server, nullptr, nullptr, SOCK_CLOEXEC);
            if (client < 0) {
                if (errno == EINTR)
                    continue;
                break;
            }
            timeval timeout{5, 0};
            setsockopt(client, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout);
            timeout.tv_sec = 30;
            setsockopt(client, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout);
            try {
                process(client, store);
            } catch (const exception&) {
            }
            close(client);
        }
        close(server);
        unlink(socketPath.c_str());
    } catch (const exception& error) {
        cerr << error.what() << '\n';
        return 1;
    }
}
