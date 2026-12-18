#include "Auth.h"
#include "CredentialRules.h"
#include "SecurityTools.h"
#include <fstream>
#include <stdexcept>
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <fcntl.h>
#include <unistd.h>
#include <cerrno>

using namespace std;

namespace {
vector<string> history(const filesystem::path& path) {
    auto file = filesystem::path(path.string() + ".history");
    if (!filesystem::exists(file))
        return {};
    auto values = security::unpack(security::read(file, 1024));
    if (values.size() > 5)
        throw runtime_error("Повреждена история паролей.");
    for (const auto& value : values)
        if (value.size() != 48)
            throw runtime_error("Повреждена история паролей.");
    return values;
}

string passwordRecord(const string& password) {
    string salt = randomBytes(16);
    auto hash = deriveKey(password, salt + "PASSWORD-HISTORY");
    string result = salt + string(reinterpret_cast<const char*>(hash.data()), hash.size());
    clearKey(hash);
    return result;
}

void checkHistory(const vector<string>& values, const string& password) {
    for (const auto& value : values) {
        auto hash = deriveKey(password, value.substr(0, 16) + "PASSWORD-HISTORY");
        bool same = CRYPTO_memcmp(hash.data(), value.data() + 16, 32) == 0;
        clearKey(hash);
        if (same)
            throw runtime_error(
                "Этот пароль уже использовался. Выберите пароль, отличный от пяти последних.");
    }
}

void saveHistory(const filesystem::path& path, vector<string> values, const string& password) {
    values.insert(values.begin(), passwordRecord(password));
    if (values.size() > 5)
        values.resize(5);
    security::write(path.string() + ".history", security::pack(values));
}
}

bool Auth::exists() const {
    return filesystem::exists(path);
}

void Auth::setup(const string& name, const string& password) {
    if (exists()) {
        throw runtime_error("Учётная запись уже существует.");
    }
    validateNewLogin(name);
    validateNewPassword(password);
    filesystem::create_directories(path.parent_path());
    string salt = randomBytes(16);
    Key verifier = deriveKey(password, salt + "AUTH");
    string data = "BAUTH1\n" + name + '\n' + salt +
                  string(reinterpret_cast<const char*>(verifier.data()), 32);
    clearKey(verifier);
    int fd = open(path.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC | O_NOFOLLOW, 0600);
    if (fd < 0)
        throw runtime_error("Учётная запись не сохранена.");
    size_t pos = 0;
    while (pos < data.size()) {
        ssize_t written = write(fd, data.data() + pos, data.size() - pos);
        if (written < 0 && errno == EINTR)
            continue;
        if (written <= 0)
            break;
        pos += static_cast<size_t>(written);
    }
    int synced = fsync(fd), closed = close(fd);
    if (pos != data.size() || synced || closed) {
        unlink(path.c_str());
        throw runtime_error("Учётная запись не сохранена.");
    }
    try {
        saveHistory(path, {}, password);
    } catch (...) {
        unlink(path.c_str());
        throw;
    }
}

namespace {
struct SecretKey {
    Key value{};

    ~SecretKey() {
        clearKey(value);
    }
};

void writeWrapped(const filesystem::path& path, const string& name, const string& password,
                  const Key& key) {
    validateNewPassword(password);
    string salt = randomBytes(16);
    SecretKey wrapping{deriveKey(password, salt + "ADMIN-WRAP")};
    string plain = name + '\n' + string(reinterpret_cast<const char*>(key.data()), key.size());
    string block = seal(plain, wrapping.value);
    OPENSSL_cleanse(plain.data(), plain.size());
    string data = "BAUTH2\n" + name + '\n' + salt + block;
    string tmp = (path.parent_path() / ".account-XXXXXX").string();
    int fd = mkstemp(tmp.data());
    if (fd < 0)
        throw runtime_error("Не удалось сохранить учётную запись.");
    size_t pos = 0;
    while (pos < data.size()) {
        ssize_t n = write(fd, data.data() + pos, data.size() - pos);
        if (n <= 0)
            break;
        pos += static_cast<size_t>(n);
    }
    int syncResult = fsync(fd);
    int closeResult = close(fd);
    if (pos != data.size() || syncResult || closeResult || rename(tmp.c_str(), path.c_str()) != 0) {
        unlink(tmp.c_str());
        throw runtime_error("Учётная запись не сохранена; прежний пароль сохранён.");
    }
}
}

void Auth::changePassword(const string& name, const string& oldPassword,
                          const string& newPassword) {
    if (oldPassword == newPassword)
        throw runtime_error("Введите другой пароль.");
    SecretKey current{login(name, oldPassword)};
    auto previous = history(path);
    checkHistory(previous, newPassword);
    if (previous.empty())
        previous.push_back(passwordRecord(oldPassword));
    writeWrapped(path, name, newPassword, current.value);
    saveHistory(path, previous, newPassword);
}

void Auth::restorePassword(const string& name, const string& password, const Key& key) {
    ifstream in(path, ios::binary);
    string magic, stored;
    if (!getline(in, magic) || !getline(in, stored) || stored != name ||
        (magic != "BAUTH1" && magic != "BAUTH2"))
        throw runtime_error("Учётная запись не соответствует ключу восстановления.");
    auto previous = history(path);
    checkHistory(previous, password);
    writeWrapped(path, name, password, key);
    saveHistory(path, previous, password);
}

Key Auth::login(const string& name, const string& password) const {
    if (name.empty() || name.size() > 120 || password.size() > 256)
        throw runtime_error("Неверный логин или пароль.");
    ifstream in(path, ios::binary);
    string magic, stored;
    getline(in, magic);
    getline(in, stored);
    string salt(16, '\0');
    in.read(salt.data(), 16);
    if (!in || name != stored)
        throw runtime_error("Неверный логин или пароль.");
    if (magic == "BAUTH1") {
        Key expected{};
        in.read(reinterpret_cast<char*>(expected.data()), 32);
        if (!in || in.peek() != EOF)
            throw runtime_error("Файл учётной записи повреждён.");
        SecretKey actual{deriveKey(password, salt + "AUTH")};
        bool ok = CRYPTO_memcmp(actual.value.data(), expected.data(), 32) == 0;
        clearKey(expected);
        if (!ok)
            throw runtime_error("Неверный логин или пароль.");
        return deriveKey(password, salt + "DATA");
    }
    if (magic != "BAUTH2")
        throw runtime_error("Файл учётной записи повреждён.");
    string encrypted((istreambuf_iterator<char>(in)), {});
    if (encrypted.size() > 256)
        throw runtime_error("Файл учётной записи повреждён.");
    SecretKey wrapping{deriveKey(password, salt + "ADMIN-WRAP")};
    string plain = unseal(encrypted, wrapping.value);
    string prefix = name + '\n';
    if (plain.size() != prefix.size() + 32 || plain.compare(0, prefix.size(), prefix)) {
        OPENSSL_cleanse(plain.data(), plain.size());
        throw runtime_error("Файл учётной записи повреждён.");
    }
    Key result{};
    copy(plain.begin() + prefix.size(), plain.end(), result.begin());
    OPENSSL_cleanse(plain.data(), plain.size());
    return result;
}
