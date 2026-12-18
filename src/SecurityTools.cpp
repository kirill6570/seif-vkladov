#include "SecurityTools.h"
#include "SecretGuard.h"
#include <openssl/hmac.h>
#include <openssl/sha.h>
#include <openssl/crypto.h>
#include <fcntl.h>
#include <unistd.h>
#include <sys/stat.h>
#include <ctime>
#include <cerrno>
#include <iomanip>
#include <sstream>
#include <stdexcept>
using namespace std;
namespace fs = filesystem;

namespace security {
string pack(const vector<string>& values) {
    string result;
    for (const auto& v : values) {
        if (v.size() > maxBlob || result.size() + v.size() + 4 > maxBlob)
            throw runtime_error("Объём данных превышает 32 МБ.");
        uint32_t n = v.size();
        for (int i = 3; i >= 0; --i)
            result += static_cast<char>(n >> (i * 8));
        result += v;
    }
    return result;
}

vector<string> unpack(const string& bytes) {
    if (bytes.size() > maxBlob)
        throw runtime_error("Слишком большой пакет данных.");
    vector<string> result;
    size_t pos = 0;
    while (pos < bytes.size()) {
        if (bytes.size() - pos < 4 || result.size() >= 100000)
            throw runtime_error("Повреждён пакет данных.");
        uint32_t n = 0;
        for (int i = 0; i < 4; ++i)
            n = (n << 8) | static_cast<unsigned char>(bytes[pos++]);
        if (n > bytes.size() - pos)
            throw runtime_error("Повреждён пакет данных.");
        result.emplace_back(bytes.substr(pos, n));
        pos += n;
    }
    return result;
}

string read(const fs::path& path, size_t limit) {
    int fd = open(path.c_str(), O_RDONLY | O_CLOEXEC | O_NOFOLLOW);
    if (fd < 0)
        throw runtime_error("Не удалось открыть файл данных.");
    struct stat st{};
    if (fstat(fd, &st) || !S_ISREG(st.st_mode) || st.st_size < 0 ||
        static_cast<uint64_t>(st.st_size) > limit) {
        close(fd);
        throw runtime_error("Недопустимый файл данных.");
    }
    string value(st.st_size, '\0');
    size_t pos = 0;
    while (pos < value.size()) {
        ssize_t n = ::read(fd, value.data() + pos, value.size() - pos);
        if (n < 0 && errno == EINTR)
            continue;
        if (n <= 0) {
            close(fd);
            throw runtime_error("Ошибка чтения данных.");
        }
        pos += n;
    }
    close(fd);
    return value;
}

void write(const fs::path& path, const string& bytes) {
    if (fs::create_directories(path.parent_path()))
        fs::permissions(path.parent_path(), fs::perms::owner_all);
    string tmp = (path.parent_path() / ".safe-XXXXXX").string();
    int fd = mkstemp(tmp.data());
    if (fd < 0)
        throw runtime_error("Не удалось сохранить данные.");
    try {
        size_t pos = 0;
        while (pos < bytes.size()) {
            ssize_t n = ::write(fd, bytes.data() + pos, bytes.size() - pos);
            if (n < 0 && errno == EINTR)
                continue;
            if (n <= 0)
                throw runtime_error("Ошибка записи данных.");
            pos += n;
        }
        if (fsync(fd))
            throw runtime_error("Ошибка синхронизации данных.");
        if (close(fd)) {
            fd = -1;
            throw runtime_error("Ошибка закрытия файла.");
        }
        fd = -1;
        if (rename(tmp.c_str(), path.c_str()))
            throw runtime_error("Не удалось заменить файл.");
        int dir = open(path.parent_path().c_str(), O_DIRECTORY | O_RDONLY | O_CLOEXEC);
        if (dir < 0)
            throw runtime_error("Не удалось открыть каталог.");
        int synced = fsync(dir);
        close(dir);
        if (synced)
            throw runtime_error("Ошибка синхронизации каталога.");
    } catch (...) {
        if (fd >= 0)
            close(fd);
        unlink(tmp.c_str());
        throw;
    }
}

string hex(const string& bytes) {
    const char* alphabet = "0123456789abcdef";
    string result;
    for (unsigned char c : bytes) {
        result += alphabet[c >> 4];
        result += alphabet[c & 15];
    }
    return result;
}

string hash(const string& bytes) {
    unsigned char out[32];
    SHA256(reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), out);
    return string(reinterpret_cast<char*>(out), 32);
}

string mac(const Key& key, const string& bytes) {
    unsigned char out[32];
    unsigned n = 0;
    if (!HMAC(EVP_sha256(), key.data(), key.size(),
              reinterpret_cast<const unsigned char*>(bytes.data()), bytes.size(), out, &n) ||
        n != 32)
        throw runtime_error("Ошибка проверки подлинности.");
    return string(reinterpret_cast<char*>(out), n);
}

string stamp() {
    time_t t = time(nullptr);
    tm utc{};
    gmtime_r(&t, &utc);
    char text[40];
    strftime(text, sizeof text, "%d.%m.%Y %H:%M:%S UTC", &utc);
    return text;
}

string base32(const string& bytes) {
    const char* alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    uint32_t buffer = 0;
    int bits = 0;
    string out;
    for (unsigned char c : bytes) {
        buffer = (buffer << 8) | c;
        bits += 8;
        while (bits >= 5) {
            bits -= 5;
            out += alphabet[(buffer >> bits) & 31];
        }
    }
    if (bits)
        out += alphabet[(buffer << (5 - bits)) & 31];
    return out;
}

string fromBase32(const string& text) {
    const string alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567";
    uint32_t buffer = 0;
    int bits = 0;
    string out;
    for (char c : text) {
        auto pos = alphabet.find(c);
        if (pos == string::npos)
            throw runtime_error("Некорректный ключ второго фактора.");
        buffer = (buffer << 5) | pos;
        bits += 5;
        if (bits >= 8) {
            bits -= 8;
            out += static_cast<char>(buffer >> bits);
        }
    }
    return out;
}

string totp(const string& secret, uint64_t seconds, unsigned digits) {
    if (digits != 6 && digits != 8)
        throw runtime_error("Недопустимая длина одноразового кода.");
    uint64_t step = seconds / 30;
    unsigned char bytes[8];
    for (int i = 7; i >= 0; --i) {
        bytes[i] = step & 255;
        step >>= 8;
    }
    unsigned char digest[EVP_MAX_MD_SIZE];
    unsigned length = 0;
    if (!HMAC(EVP_sha1(), secret.data(), secret.size(), bytes, 8, digest, &length))
        throw runtime_error("Ошибка одноразового кода.");
    unsigned o = digest[length - 1] & 15;
    uint32_t value =
        ((digest[o] & 127) << 24) | (digest[o + 1] << 16) | (digest[o + 2] << 8) | digest[o + 3];
    ostringstream out;
    out << setw(digits) << setfill('0') << value % (digits == 6 ? 1000000 : 100000000);
    OPENSSL_cleanse(digest, sizeof digest);
    return out.str();
}

int64_t verifyTotp(const string& secret, const string& code, int64_t lastStep, uint64_t seconds) {
    if (code.size() != 6 || code.find_first_not_of("0123456789") != string::npos)
        return -1;
    int64_t now = seconds / 30;
    for (int shift : {0, -1, 1}) {
        int64_t step = now + shift;
        if (step < 0 || step <= lastStep)
            continue;
        string expected = totp(secret, step * 30);
        if (CRYPTO_memcmp(expected.data(), code.data(), 6) == 0)
            return step;
    }
    return -1;
}

AuditLog::AuditLog(fs::path path) : folder(move(path)) {
    fs::create_directories(folder);
    fs::permissions(folder, fs::perms::owner_all);
    fs::path file = folder / "audit.key";
    if (!fs::exists(file)) {
        if (fs::exists(folder / "audit.bin") || fs::exists(folder / "audit.head"))
            throw runtime_error("Ключ журнала утрачен. Требуется восстановление.");
        write(file, randomBytes(32));
    }
    string bytes = read(file, 32);
    SecretGuard guard(bytes);
    if (bytes.size() != 32)
        throw runtime_error("Повреждён ключ журнала.");
    copy(bytes.begin(), bytes.end(), key.begin());
    load();
}

AuditLog::~AuditLog() {
    clearKey(key);
}

vector<string> AuditLog::load() const {
    vector<string> records;
    if (fs::exists(folder / "audit.bin"))
        records = unpack(read(folder / "audit.bin"));
    string previous(32, '\0');
    vector<string> hashes{previous};
    for (const auto& block : records) {
        auto parts = unpack(unseal(block, key, 16384));
        if (parts.size() != 3 || parts[1] != previous || parts[2] != mac(key, previous + parts[0]))
            throw runtime_error("Нарушена целостность журнала безопасности.");
        auto fields = unpack(parts[0]);
        if (fields.size() != 9)
            throw runtime_error("Повреждена запись журнала.");
        previous = parts[2];
        hashes.push_back(previous);
    }
    if (fs::exists(folder / "audit.head")) {
        auto head = unpack(unseal(read(folder / "audit.head", 2048), key));
        if (head.size() != 2)
            throw runtime_error("Повреждена контрольная отметка журнала.");
        size_t used = 0, n = stoull(head[0], &used);
        if (used != head[0].size() || n >= hashes.size() || head[1] != hashes[n])
            throw runtime_error("Обнаружено удаление или откат журнала безопасности.");
    } else if (!records.empty())
        throw runtime_error("Контрольная отметка журнала отсутствует.");
    write(folder / "audit.head", seal(pack({to_string(records.size()), previous}), key));
    return records;
}

vector<vector<string>> AuditLog::entries() const {
    vector<vector<string>> result;
    for (const auto& block : load())
        result.push_back(unpack(unpack(unseal(block, key, 16384))[0]));
    return result;
}

void AuditLog::append(const vector<string>& fields) {
    if (fields.size() != 9)
        throw runtime_error("Неверная запись журнала.");
    auto records = load();
    string previous(32, '\0');
    for (const auto& block : records) {
        auto parts = unpack(unseal(block, key, 16384));
        if (unpack(parts[0])[0] == fields[0])
            return;
        previous = parts[2];
    }
    string payload = pack(fields);
    string signature = mac(key, previous + payload);
    records.push_back(seal(pack({payload, previous, signature}), key));
    write(folder / "audit.bin", pack(records));
    write(folder / "audit.head", seal(pack({to_string(records.size()), signature}), key));
}
}
