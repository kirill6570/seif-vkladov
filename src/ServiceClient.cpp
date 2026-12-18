#include "ServiceClient.h"
#include "SecurityTools.h"
#include "SecretGuard.h"
#include <arpa/inet.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
#include <openssl/crypto.h>
#include <cerrno>
#include <cstring>
#include <stdexcept>

using namespace std;

namespace {
void transfer(int fd, void* buffer, size_t size, bool writing) {
    char* p = static_cast<char*>(buffer);
    while (size) {
        ssize_t n = writing ? send(fd, p, size, MSG_NOSIGNAL) : recv(fd, p, size, 0);
        if (n <= 0) {
            if (n < 0 && errno == EINTR)
                continue;
            throw runtime_error("Связь с сервером прервалась.");
        }
        p += n;
        size -= static_cast<size_t>(n);
    }
}

void sendField(int fd, const string& value) {
    if (value.size() > security::maxBlob)
        throw runtime_error("Слишком большой запрос.");
    uint32_t size = htonl(static_cast<uint32_t>(value.size()));
    transfer(fd, &size, sizeof size, true);
    if (!value.empty())
        transfer(fd, const_cast<char*>(value.data()), value.size(), true);
}

string receive(int fd) {
    uint32_t size;
    transfer(fd, &size, sizeof size, false);
    size = ntohl(size);
    if (size > security::maxBlob)
        throw runtime_error("Слишком большой ответ сервера.");
    string value(size, '\0');
    if (size)
        transfer(fd, value.data(), size, false);
    return value;
}
}

ServiceClient::ServiceClient(filesystem::path path, string name, string secret, bool admin)
    : socketPath(move(path)), login(move(name)), password(move(secret)), administrator(admin) {
}

ServiceClient::~ServiceClient() {
    if (!password.empty())
        OPENSSL_cleanse(password.data(), password.size());
    if (!session.empty())
        OPENSSL_cleanse(session.data(), session.size());
}

vector<string> ServiceClient::request(const string& command, const string& argument, bool,
                                      bool) const {
    bool publicRequest = command == "HAS_ADMIN" || command == "SETUP_ADMIN" ||
                         command == "REGISTER" || command == "LOGIN" || command == "ADMIN_LOGIN" ||
                         command == "RESTORE" || command == "RESTORE_ADMIN";
    if (!publicRequest && command != "LOGOUT" && session.empty()) {
        if (locked)
            throw runtime_error("SESSION_EXPIRED: Сеанс заблокирован. Войдите повторно.");
        authenticate();
    }
    string fingerprint = security::hash(security::pack({command, argument}));
    if (pendingFingerprint != fingerprint || pendingId.empty()) {
        pendingFingerprint = fingerprint;
        pendingId = security::hex(randomBytes(16));
    }
    string id = pendingId;
    if (socketPath.string().size() >= sizeof(sockaddr_un::sun_path))
        throw runtime_error("Слишком длинный адрес сервера.");
    int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    if (fd < 0)
        throw runtime_error("Не удалось создать соединение.");
    try {
        sockaddr_un address{};
        address.sun_family = AF_UNIX;
        memcpy(address.sun_path, socketPath.c_str(), socketPath.string().size() + 1);
        if (connect(fd, reinterpret_cast<sockaddr*>(&address), sizeof address))
            throw runtime_error("Сервер недоступен.");
        timeval timeout{30, 0};
        if (setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &timeout, sizeof timeout) ||
            setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &timeout, sizeof timeout))
            throw runtime_error("Не удалось настроить соединение.");
        sendField(fd, "BANKVAULT-2");
        sendField(fd, command);
        sendField(fd, login);
        sendField(fd, password);
        sendField(fd, administrator ? "1" : "0");
        sendField(fd, session);
        sendField(fd, id);
        sendField(fd, argument);
        string status = receive(fd);
        if (status == "ERROR") {
            string error = receive(fd);
            pendingId.clear();
            pendingFingerprint.clear();
            if (error.find("SESSION_EXPIRED:") == 0) {
                locked = true;
                if (!session.empty())
                    OPENSSL_cleanse(session.data(), session.size());
                session.clear();
            }
            throw runtime_error(error);
        }
        if (status != "OK")
            throw runtime_error("Неверный ответ сервера.");
        string count = receive(fd);
        size_t consumed = 0;
        unsigned long n = stoul(count, &consumed);
        if (consumed != count.size() || n > 100000)
            throw runtime_error("Некорректный ответ сервера.");
        vector<string> result;
        while (n--)
            result.push_back(receive(fd));
        close(fd);
        pendingId.clear();
        pendingFingerprint.clear();
        return result;
    } catch (...) {
        close(fd);
        throw;
    }
}

bool ServiceClient::hasAdmin() const {
    return request("HAS_ADMIN")[0] == "1";
}

void ServiceClient::setupAdmin() const {
    request("SETUP_ADMIN");
}

void ServiceClient::registerClient() const {
    request("REGISTER");
}

void ServiceClient::authenticate(const string& otp) const {
    auto result = request(administrator ? "ADMIN_LOGIN" : "LOGIN", otp, true);
    if (result.size() != 1 || result[0].size() != 64)
        throw runtime_error("Некорректный сеанс сервера.");
    session = result[0];
    locked = false;
}

void ServiceClient::lock() {
    try {
        if (!session.empty())
            request("LOGOUT");
    } catch (...) {
    }
    if (!password.empty())
        OPENSSL_cleanse(password.data(), password.size());
    password.clear();
    if (!session.empty())
        OPENSSL_cleanse(session.data(), session.size());
    session.clear();
    locked = true;
}

void ServiceClient::unlock(const string& secret, const string& otp) {
    if (!password.empty())
        OPENSSL_cleanse(password.data(), password.size());
    password = secret;
    session.clear();
    try {
        authenticate(otp);
    } catch (...) {
        OPENSSL_cleanse(password.data(), password.size());
        password.clear();
        locked = true;
        throw;
    }
}

void ServiceClient::confirmPassword(const string& entered) const {
    request("CONFIRM_PASSWORD", entered, true);
}

bool ServiceClient::mfaEnabled() const {
    return request("MFA_STATUS").at(0) == "1";
}

string ServiceClient::beginMfa() const {
    return request("MFA_BEGIN").at(0);
}

void ServiceClient::finishMfa(const string& code) const {
    request("MFA_FINISH", code, true);
}

void ServiceClient::disableMfa(const string& code) const {
    request("MFA_DISABLE", code, true);
    session.clear();
    locked = true;
}

vector<string> ServiceClient::history(const string& account) const {
    return request("HISTORY", account, true);
}

vector<string> ServiceClient::journal() const {
    return request("JOURNAL");
}

string ServiceClient::backup(const string& secret) const {
    return request("BACKUP", secret, true).at(0);
}

void ServiceClient::restoreBackup(const string& archive, const string& secret) const {
    request("RESTORE_BACKUP", security::pack({archive, secret}), true);
    session.clear();
    locked = true;
}

void ServiceClient::rotateKey() const {
    request("ROTATE_KEY");
    session.clear();
    locked = true;
}

string ServiceClient::statement(const string& account) const {
    return request("STATEMENT", account, true).at(0);
}

string ServiceClient::createRecovery() const {
    return request(administrator ? "CREATE_ADMIN_RECOVERY" : "CREATE_RECOVERY")[0];
}

void ServiceClient::restorePassword(const string& token) const {
    request(administrator ? "RESTORE_ADMIN" : "RESTORE", token, true);
}

void ServiceClient::changePassword(const string& newPassword) {
    request(administrator ? "CHANGE_ADMIN" : "CHANGE", newPassword, true);
    if (!password.empty())
        OPENSSL_cleanse(password.data(), password.size());
    password = newPassword;
    session.clear();
}

void ServiceClient::add(const Deposit& d) const {
    request("ADD", encode(d), true);
}

void ServiceClient::update(const Deposit& d) const {
    request("UPDATE", encode(d), true);
}

void ServiceClient::erase(const string& number) const {
    request("DELETE", number, true);
}

vector<Deposit> ServiceClient::list() const {
    vector<Deposit> result;
    for (const auto& row : request(administrator ? "ALL" : "LIST", {}, false, true))
        result.push_back(decode(row));
    return result;
}

size_t ServiceClient::exportMinimum(uint64_t minimum) const {
    return stoull(request(administrator ? "EXPORT_ADMIN" : "EXPORT", to_string(minimum), true)[0]);
}

vector<Deposit> ServiceClient::selected() const {
    vector<Deposit> result;
    for (const auto& row : request(administrator ? "SELECTED_ADMIN" : "SELECTED", {}, false, true))
        result.push_back(decode(row));
    return result;
}

void ServiceClient::verify() const {
    request(administrator ? "VERIFY_ADMIN" : "VERIFY");
}

bool ServiceClient::find(const string& account, Deposit& result) const {
    auto rows = request(administrator ? "FIND_ADMIN" : "FIND", account, true, true);
    if (rows.empty())
        return false;
    if (rows.size() != 1)
        throw runtime_error("Некорректный ответ сервера.");
    result = decode(rows[0]);
    return true;
}

void ServiceClient::revealNumbers(bool reveal) const {
    request("REVEAL", reveal ? "1" : "0", true);
}
