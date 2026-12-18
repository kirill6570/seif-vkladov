#include "Recovery.h"
#include "Auth.h"
#include <openssl/crypto.h>
#include <fcntl.h>
#include <unistd.h>
#include <fstream>
#include <stdexcept>
using namespace std;

namespace {
struct SecretKey {
    Key value{};

    ~SecretKey() {
        clearKey(value);
    }
};

void writeAll(int fd, const string& data) {
    size_t pos = 0;
    while (pos < data.size()) {
        ssize_t n = write(fd, data.data() + pos, data.size() - pos);
        if (n <= 0)
            throw runtime_error("Ошибка записи файла восстановления.");
        pos += static_cast<size_t>(n);
    }
    if (fsync(fd))
        throw runtime_error("Ошибка сохранения файла восстановления.");
}

string readLimited(const filesystem::path& p, size_t max) {
    ifstream in(p, ios::binary);
    if (!in)
        throw runtime_error("Файл восстановления не найден.");
    string data((istreambuf_iterator<char>(in)), {});
    if (data.size() > max)
        throw runtime_error("Некорректный файл восстановления.");
    return data;
}
}

void createRecovery(const filesystem::path& folder, const filesystem::path& destination,
                    const Key& databaseKey) {
    ifstream account(folder / "account.bin", ios::binary);
    string magic, name;
    if (!getline(account, magic) || !getline(account, name) ||
        (magic != "BAUTH1" && magic != "BAUTH2") || name.empty())
        throw runtime_error("Учётная запись администратора не найдена.");
    string id = randomBytes(16), raw = randomBytes(32);
    SecretKey recoveryKey;
    copy(raw.begin(), raw.end(), recoveryKey.value.begin());
    OPENSSL_cleanse(raw.data(), raw.size());
    string plain =
        name + '\n' + string(reinterpret_cast<const char*>(databaseKey.data()), databaseKey.size());
    string record = "BREC1\n" + name + '\n' + id + seal(plain, recoveryKey.value);
    OPENSSL_cleanse(plain.data(), plain.size());
    string external =
        "BKEY1\n" + id + string(reinterpret_cast<const char*>(recoveryKey.value.data()), 32);
    int fd = open(destination.c_str(), O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
    if (fd < 0)
        throw runtime_error("Не удалось создать файл ключа. Выберите новое имя файла.");
    try {
        writeAll(fd, external);
        if (close(fd)) {
            fd = -1;
            throw runtime_error("Ошибка закрытия файла ключа.");
        }
        fd = -1;
    } catch (...) {
        if (fd >= 0)
            close(fd);
        unlink(destination.c_str());
        OPENSSL_cleanse(external.data(), external.size());
        throw;
    }
    OPENSSL_cleanse(external.data(), external.size());
    string tmp = (folder / ".recovery-XXXXXX").string();
    fd = mkstemp(tmp.data());
    if (fd < 0) {
        unlink(destination.c_str());
        throw runtime_error("Не удалось записать данные восстановления.");
    }
    try {
        writeAll(fd, record);
        if (close(fd)) {
            fd = -1;
            throw runtime_error("Ошибка закрытия файла.");
        }
        fd = -1;
        if (rename(tmp.c_str(), (folder / "recovery.bin").c_str()))
            throw runtime_error("Не удалось активировать ключ восстановления.");
    } catch (...) {
        if (fd >= 0)
            close(fd);
        unlink(tmp.c_str());
        unlink(destination.c_str());
        throw;
    }
}

void recoverAdmin(const filesystem::path& folder, const filesystem::path& recoveryFile,
                  const string& password) {
    string external = readLimited(recoveryFile, 54);
    if (external.size() != 54 || external.compare(0, 6, "BKEY1\n"))
        throw runtime_error("Неверный файл ключа восстановления.");
    string id = external.substr(6, 16);
    SecretKey recoveryKey;
    copy(external.begin() + 22, external.end(), recoveryKey.value.begin());
    OPENSSL_cleanse(external.data(), external.size());
    ifstream in(folder / "recovery.bin", ios::binary);
    string magic, name, savedId(16, '\0');
    getline(in, magic);
    getline(in, name);
    in.read(savedId.data(), 16);
    if (!in || magic != "BREC1" || id != savedId || name.empty() || name.size() > 120)
        throw runtime_error("Ключ не подходит к этой базе.");
    string encrypted((istreambuf_iterator<char>(in)), {});
    if (encrypted.size() > 256)
        throw runtime_error("Данные восстановления повреждены.");
    string plain = unseal(encrypted, recoveryKey.value);
    string prefix = name + '\n';
    if (plain.size() != prefix.size() + 32 || plain.compare(0, prefix.size(), prefix)) {
        OPENSSL_cleanse(plain.data(), plain.size());
        throw runtime_error("Данные восстановления повреждены.");
    }
    SecretKey key;
    copy(plain.begin() + prefix.size(), plain.end(), key.value.begin());
    OPENSSL_cleanse(plain.data(), plain.size());
    Auth(folder / "account.bin").restorePassword(name, password, key.value);
}
