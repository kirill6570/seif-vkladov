#include "Operators.h"
#include "CredentialRules.h"
#include <openssl/sha.h>
#include <openssl/crypto.h>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <stdexcept>
#include <fcntl.h>
#include <unistd.h>

using namespace std;

namespace {
void validateName(const string& name) {
    if (name.empty() || name.size() > 120 || name.find_first_of("\r\n") != string::npos)
        throw runtime_error("Некорректный логин.");
}

struct SecretKey {
    Key value{};

    ~SecretKey() {
        clearKey(value);
    }
};
}

Operators::Operators(filesystem::path dataFolder) : folder(move(dataFolder) / "operators") {
}

filesystem::path Operators::recordPath(const string& name) const {
    validateName(name);
    unsigned char hash[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(name.data()), name.size(), hash);
    ostringstream filename;
    for (auto byte : hash)
        filename << hex << setw(2) << setfill('0') << static_cast<int>(byte);
    return folder / (filename.str() + ".op");
}

bool Operators::exists(const string& name) const {
    return filesystem::exists(recordPath(name));
}

vector<string> Operators::list() const {
    vector<string> result;
    if (!filesystem::is_directory(folder))
        return result;
    for (const auto& entry : filesystem::directory_iterator(folder)) {
        if (!entry.is_regular_file() || entry.path().extension() != ".op")
            continue;
        ifstream in(entry.path(), ios::binary);
        string magic, name;
        if (getline(in, magic) && getline(in, name) && magic == "BOP1" && !name.empty() &&
            name.size() <= 120 && recordPath(name) == entry.path())
            result.push_back(name);
    }
    return result;
}

void Operators::setPassword(const string& name, const string& password, const Key& databaseKey,
                            bool replace) {
    if (!replace)
        validateNewLogin(name);
    validateNewPassword(password);
    auto path = recordPath(name);
    if (exists(name) != replace)
        throw runtime_error(replace ? "Оператор не найден." : "Такой оператор уже существует.");
    filesystem::create_directories(folder);
    filesystem::permissions(folder, filesystem::perms::owner_all);
    string salt = randomBytes(16);
    SecretKey wrapping{deriveKey(password, salt + "OPERATOR")};
    string plain =
        name + '\n' + string(reinterpret_cast<const char*>(databaseKey.data()), databaseKey.size());
    string encrypted = seal(plain, wrapping.value);
    OPENSSL_cleanse(plain.data(), plain.size());
    string pattern = (folder / ".operator-XXXXXX").string();
    int fd = mkstemp(pattern.data());
    if (fd < 0)
        throw runtime_error("Не удалось создать файл оператора.");
    string data = "BOP1\n" + name + '\n' + salt + encrypted;
    size_t written = 0;
    while (written < data.size()) {
        ssize_t n = write(fd, data.data() + written, data.size() - written);
        if (n <= 0)
            break;
        written += static_cast<size_t>(n);
    }
    int synced = fsync(fd);
    int closed = close(fd);
    if (written != data.size() || synced || closed || rename(pattern.c_str(), path.c_str()) != 0) {
        unlink(pattern.c_str());
        throw runtime_error("Не удалось сохранить учётную запись оператора.");
    }
}

Key Operators::login(const string& name, const string& password) const {
    ifstream in(recordPath(name), ios::binary);
    string magic, stored;
    getline(in, magic);
    getline(in, stored);
    string salt(16, '\0');
    in.read(salt.data(), 16);
    string encrypted((istreambuf_iterator<char>(in)), {});
    if (!in.eof() && !in)
        throw runtime_error("Не удалось прочитать учётную запись.");
    if (magic != "BOP1" || stored != name || encrypted.size() > 256)
        throw runtime_error("Неверный логин или пароль.");
    SecretKey wrapping{deriveKey(password, salt + "OPERATOR")};
    string plain = unseal(encrypted, wrapping.value);
    string prefix = name + '\n';
    if (plain.size() != prefix.size() + 32 || plain.compare(0, prefix.size(), prefix) != 0) {
        OPENSSL_cleanse(plain.data(), plain.size());
        throw runtime_error("Повреждена учётная запись.");
    }
    Key result{};
    copy(plain.begin() + prefix.size(), plain.end(), result.begin());
    OPENSSL_cleanse(plain.data(), plain.size());
    return result;
}

void Operators::remove(const string& name) {
    if (!filesystem::remove(recordPath(name)))
        throw runtime_error("Оператор не найден.");
}
