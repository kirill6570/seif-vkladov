#include "BankStore.h"
#include <algorithm>
#include <openssl/evp.h>
#include <memory>
#include <fstream>
#include <stdexcept>
#include <fcntl.h>
#include <unistd.h>

using namespace std;
namespace fs = filesystem;

namespace {
void header(ostream& out) {
    out.write("BANKGCM2", 8);
}

constexpr streamoff FooterSize = 60;

string digest(istream& in, streamoff bytes) {
    unique_ptr<EVP_MD_CTX, decltype(&EVP_MD_CTX_free)> context(EVP_MD_CTX_new(), EVP_MD_CTX_free);
    if (!context || EVP_DigestInit_ex(context.get(), EVP_sha256(), nullptr) != 1)
        throw runtime_error("Не удалось начать проверку целостности.");
    char buffer[8192];
    while (bytes > 0) {
        auto count = min<streamoff>(bytes, sizeof buffer);
        if (!in.read(buffer, count) || EVP_DigestUpdate(context.get(), buffer, count) != 1)
            throw runtime_error("Ошибка проверки целостности базы.");
        bytes -= count;
    }
    unsigned char output[32];
    unsigned int length = 0;
    if (EVP_DigestFinal_ex(context.get(), output, &length) != 1 || length != sizeof output)
        throw runtime_error("Не удалось вычислить контрольную сумму.");
    return string(reinterpret_cast<const char*>(output), length);
}

void finish(const fs::path& file, const Key& key) {
    ifstream input(file, ios::binary);
    string footer = seal(digest(input, fs::file_size(file)), key);
    ofstream output(file, ios::binary | ios::app);
    output.write(footer.data(), footer.size());
    output.close();
    if (!output || footer.size() != FooterSize)
        throw runtime_error("Не удалось записать контрольную метку.");
}

void frame(ostream& out, const Deposit& d, const Key& key) {
    string block = seal("BV2\n" + encode(d), key);
    uint32_t size = static_cast<uint32_t>(block.size());
    for (int i = 0; i < 4; ++i) {
        out.put(static_cast<char>((size >> (i * 8)) & 255));
    }
    out.write(block.data(), size);
    if (!out) {
        throw runtime_error("Ошибка записи базы.");
    }
}

void synchronize(const fs::path& path, bool directory = false) {
    int descriptor = open(path.c_str(), O_RDONLY | (directory ? O_DIRECTORY : 0));
    if (descriptor < 0) throw runtime_error("Не удалось открыть файл для синхронизации.");
    int result = fsync(descriptor);
    close(descriptor);
    if (result != 0) throw runtime_error("Не удалось подтвердить запись на диск.");
}

void commit(const fs::path& temporary, const fs::path& target) {
    synchronize(temporary);
    fs::rename(temporary, target);
    synchronize(target.parent_path().empty() ? fs::path(".") : target.parent_path(), true);
}

void protect(const fs::path& p) {
    fs::permissions(p, fs::perms::owner_read | fs::perms::owner_write);
}
} // namespace

void BankStore::create() {
    if (fs::exists(path)) {
        throw runtime_error("База уже существует. Перезапись запрещена.");
    }
    fs::create_directories(path.parent_path());
    ofstream out(path, ios::binary);
    header(out);
    out.close();
    if (!out) {
        throw runtime_error("База не создана.");
    }
    protect(path);
    finish(path, key);
    synchronize(path);
    synchronize(path.parent_path(), true);
}

void BankStore::each(const function<void(const Deposit&)>& visit) const {
    ifstream in(path, ios::binary);
    char magic[8];
    in.read(magic, 8);
    string version(magic, in ? 8 : 0);
    if (version != "BANKGCM1" && version != "BANKGCM2")
        throw runtime_error("База отсутствует или имеет неверный формат.");
    in.seekg(0, ios::end);
    streamoff end = in.tellg();
    if (version == "BANKGCM2") {
        end -= FooterSize;
        if (end < 8) throw runtime_error("Контрольная метка отсутствует.");
        in.seekg(0);
        string expected = digest(in, end);
        string footer(FooterSize, '\0');
        if (!in.read(footer.data(), FooterSize) || unseal(footer, key) != expected)
            throw runtime_error("Нарушена целостность файла базы.");
    }
    in.seekg(8);
    while (in.tellg() < end) {
        if (!in || end - in.tellg() < 4) throw runtime_error("Повреждена длина записи.");
        uint32_t n = 0;
        for (int i = 0; i < 4; ++i) {
            int c = in.get();
            if (c == EOF) {
                throw runtime_error("Повреждена длина записи.");
            }
            n |= static_cast<uint32_t>(c) << (i * 8);
        }
        if (n < 28 || n > 2048 || n > end - in.tellg()) {
            throw runtime_error("Недопустимая длина записи.");
        }
        string block(n, '\0');
        in.read(block.data(), n);
        if (!in) {
            throw runtime_error("Запись оборвана.");
        }
        string plain = unseal(block, key);
        if (version == "BANKGCM2") {
            if (plain.compare(0, 4, "BV2\n") != 0) throw runtime_error("Неверная версия записи.");
            plain.erase(0, 4);
        }
        visit(decode(plain));
    }
    if (in.bad()) {
        throw runtime_error("Ошибка чтения базы.");
    }
}

bool BankStore::find(const string& account, Deposit& found) const {
    bool exists = false;
    each([&](const Deposit& d) {
        if (d.account == account) {
            found = d;
            exists = true;
        }
    });
    return exists;
}

// Потоковая обработка одной записи: без массива всей базы; исходный файл
// заменяется только после успешной подготовки временного файла.
void BankStore::rewrite(const function<bool(Deposit&)>& transform, const Deposit* append) {
    fs::path temp = path;
    temp += ".tmp";
    try {
        ofstream out(temp, ios::binary | ios::trunc);
        if (!out) {
            throw runtime_error("Временный файл недоступен.");
        }
        protect(temp);
        header(out);
        each([&](const Deposit& original) {
            Deposit d = original;
            if (transform(d)) {
                frame(out, d, key);
            }
        });
        if (append) {
            frame(out, *append, key);
        }
        out.close();
        if (!out) {
            throw runtime_error("Ошибка сохранения базы.");
        }
        finish(temp, key);
        commit(temp, path);
    } catch (...) {
        error_code e;
        fs::remove(temp, e);
        throw;
    }
}

void BankStore::add(const Deposit& d) {
    validate(d);
    Deposit old;
    if (find(d.account, old)) {
        throw runtime_error("Такой номер вклада уже существует.");
    }
    rewrite(
        [](Deposit&) {
            return true;
        },
        &d);
}

void BankStore::update(const Deposit& d) {
    validate(d);
    Deposit old;
    if (!find(d.account, old)) {
        throw runtime_error("Вклад не найден.");
    }
    rewrite(
        [&](Deposit& x) {
            if (x.account == d.account) {
                x = d;
            }
            return true;
        },
        nullptr);
}

void BankStore::erase(const string& account) {
    Deposit old;
    if (!find(account, old)) {
        throw runtime_error("Вклад не найден.");
    }
    rewrite(
        [&](Deposit& x) {
            return x.account != account;
        },
        nullptr);
}

size_t BankStore::exportMinimum(const fs::path& output, uint64_t minimum) const {
    if (fs::weakly_canonical(output) == fs::weakly_canonical(path) ||
        (fs::exists(output) && fs::equivalent(output, path))) {
        throw runtime_error("Второй файл должен отличаться от исходного.");
    }
    fs::path temp = output;
    temp += ".tmp";
    size_t count = 0;
    try {
        ofstream out(temp, ios::binary);
        if (!out) {
            throw runtime_error("Второй файл недоступен.");
        }
        protect(temp);
        header(out);
        each([&](const Deposit& d) {
            if (d.kopecks >= minimum) {
                frame(out, d, key);
                ++count;
            }
        });
        out.close();
        if (!out) {
            throw runtime_error("Второй файл не сохранён.");
        }
        finish(temp, key);
        commit(temp, output);
    } catch (...) {
        error_code e;
        fs::remove(temp, e);
        throw;
    }
    return count;
}

vector<Deposit> BankStore::sorted(bool descending) const {
    vector<Deposit> rows;
    each([&](const Deposit& d) {
        rows.push_back(d);
    });
    sort(rows.begin(), rows.end(), [&](const Deposit& a, const Deposit& b) {
        if (a.kopecks == b.kopecks) {
            return a.account < b.account;
        }
        return descending ? a.kopecks > b.kopecks : a.kopecks < b.kopecks;
    });
    return rows;
}

void BankStore::copyEncrypted(const fs::path& target, const Key& targetKey) const {
    ofstream out(target, ios::binary);
    if (!out) throw runtime_error("Не удалось подготовить новую базу.");
    protect(target);
    header(out);
    each([&](const Deposit& deposit) { frame(out, deposit, targetKey); });
    out.close();
    if (!out) throw runtime_error("Не удалось сохранить новую базу.");
    finish(target, targetKey);
    synchronize(target);
}

bool BankStore::verifyIntegrity() const {
    each([](const Deposit&) {});
    ifstream in(path, ios::binary);
    char magic[8];
    return in.read(magic, 8) && string(magic, 8) == "BANKGCM2";
}
