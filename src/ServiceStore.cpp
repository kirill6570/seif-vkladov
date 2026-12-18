#include "ServiceStore.h"
#include "CredentialRules.h"
#include "Auth.h"
#include <openssl/crypto.h>
#include <openssl/sha.h>
#include <fstream>
#include <unistd.h>
#include <stdexcept>
#include <ctime>

using namespace std;
namespace fs = filesystem;

ServiceStore::ServiceStore(fs::path folder, const Key& masterKey)
    : root(folder), key(masterKey), originalRoot(folder),
      versions(folder.parent_path() / (folder.filename().string() + ".versions")),
      control(folder.parent_path() / (folder.filename().string() + ".security")) {
    audit = make_unique<security::AuditLog>(control);
    fs::path manifest = control / "active";
    if (fs::exists(manifest)) {
        string id = security::read(manifest, 32);
        if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != string::npos)
            throw runtime_error("Повреждён указатель хранилища.");
        root = versions / id;
        string bytes = security::read(root / ".master-key", 32);
        if (bytes.size() != 32)
            throw runtime_error("Повреждён ключ хранилища.");
        copy(bytes.begin(), bytes.end(), key.begin());
        OPENSSL_cleanse(bytes.data(), bytes.size());
    }
    fs::create_directories(root);
    fs::permissions(root, fs::perms::owner_all, fs::perm_options::replace);
    loadAttempts();
    flushAudit();
}

ServiceStore::~ServiceStore() {
    clearKey(key);
    for (auto& item : pendingMfa)
        OPENSSL_cleanse(item.second.secret.data(), item.second.secret.size());
}

void ServiceStore::setupAdmin(const string& login, const string& password) {
    Auth(root / "administrator.bin").setup(login, password);
    event(login, true, "Создание администратора");
}

bool ServiceStore::hasAdmin() const {
    return Auth(root / "administrator.bin").exists();
}

bool ServiceStore::authenticateAdmin(const string& login, const string& password) const {
    string name = "admin:" + login;
    checkAttempts(name);
    try {
        Key credential = Auth(root / "administrator.bin").login(login, password);
        clearKey(credential);
        if (attempts.erase(name))
            saveAttempts();
        return true;
    } catch (const exception&) {
        failedAttempt(name);
        return false;
    }
}

void ServiceStore::checkAttempts(const string& name) const {
    auto it = attempts.find(name);
    if (it == attempts.end())
        return;
    if (chrono::steady_clock::now() - it->second.last >= chrono::minutes(5)) {
        attempts.erase(it);
        saveAttempts();
        return;
    }
    if (it->second.failures >= 5)
        throw runtime_error("Слишком много неверных попыток. Повторите вход через 5 минут.");
}

void ServiceStore::failedAttempt(const string& name) const {
    if (attempts.size() >= 1024 && !attempts.count(name)) {
        auto oldest = attempts.begin();
        for (auto it = attempts.begin(); it != attempts.end(); ++it)
            if (it->second.last < oldest->second.last)
                oldest = it;
        attempts.erase(oldest);
    }
    auto& value = attempts[name];
    ++value.failures;
    value.last = chrono::steady_clock::now();
    value.unixLast = time(nullptr);
    saveAttempts();
}

string ServiceStore::createRecovery(const string& login, const string& password, bool admin) {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    fs::path folder = admin ? root : accountPath(login);
    string token = randomBytes(32);
    unsigned char digest[SHA256_DIGEST_LENGTH];
    SHA256(reinterpret_cast<const unsigned char*>(token.data()), token.size(), digest);
    string temporary = (folder / ".recovery-XXXXXX").string();
    int fd = mkstemp(temporary.data());
    if (fd < 0)
        throw runtime_error("Не удалось создать ключ восстановления.");
    bool ok =
        write(fd, digest, sizeof digest) == static_cast<ssize_t>(sizeof digest) && fsync(fd) == 0;
    if (close(fd) != 0)
        ok = false;
    if (!ok || rename(temporary.c_str(), (folder / "recovery.hash").c_str()) != 0) {
        unlink(temporary.c_str());
        OPENSSL_cleanse(token.data(), token.size());
        throw runtime_error("Не удалось сохранить ключ восстановления.");
    }
    event(login, admin, "Создание ключа восстановления");
    return token;
}

void ServiceStore::restorePassword(const string& login, const string& password, const string& token,
                                   bool admin) {
    if (token.size() != 32)
        throw runtime_error("Некорректный ключ восстановления.");
    fs::path folder = admin ? root : accountPath(login);
    ifstream in(folder / "recovery.hash", ios::binary);
    unsigned char saved[SHA256_DIGEST_LENGTH], actual[SHA256_DIGEST_LENGTH];
    in.read(reinterpret_cast<char*>(saved), sizeof saved);
    if (!in || in.peek() != EOF)
        throw runtime_error("Ключ восстановления не настроен.");
    SHA256(reinterpret_cast<const unsigned char*>(token.data()), token.size(), actual);
    if (CRYPTO_memcmp(saved, actual, sizeof saved) != 0)
        throw runtime_error("Неверный ключ восстановления.");
    string random = randomBytes(32);
    Key credential{};
    copy(random.begin(), random.end(), credential.begin());
    OPENSSL_cleanse(random.data(), random.size());
    try {
        Auth(folder / (admin ? "administrator.bin" : "account.bin"))
            .restorePassword(login, password, credential);
    } catch (...) {
        clearKey(credential);
        throw;
    }
    clearKey(credential);
    invalidateSessions(login, admin);
    fs::path mfa = mfaPath(login, admin);
    fs::remove(mfa);
    string identity = string(admin ? "admin:" : "client:") + login;
    for (const string& prefix : {"", "mfa:", "mfa-config:", "mfa-disable:"})
        attempts.erase(prefix + identity);
    saveAttempts();
    event(login, admin, "Восстановление доступа и сброс второго фактора");
}

void ServiceStore::changePassword(const string& login, const string& oldPassword,
                                  const string& newPassword, bool admin) {
    if (admin)
        requireAdmin(login, oldPassword);
    else
        requireClient(login, oldPassword);
    fs::path folder = admin ? root : accountPath(login);
    Auth(folder / (admin ? "administrator.bin" : "account.bin"))
        .changePassword(login, oldPassword, newPassword);
    invalidateSessions(login, admin);
    event(login, admin, "Смена пароля");
}

fs::path ServiceStore::accountPath(const string& login) const {
    if (login.empty() || login.size() > 120)
        throw runtime_error("Некорректный логин.");
    const char* hex = "0123456789abcdef";
    string name;
    for (unsigned char c : login) {
        name += hex[c >> 4];
        name += hex[c & 15];
    }
    return root / name;
}

#ifdef BANKVAULT_OFFLINE
bool ServiceStore::databasePending(const fs::path& folder) {
    const auto marker = folder / "database.pending";
    const bool pending = fs::exists(marker);
    const bool created = fs::exists(folder / "deposits.bin");
    if (!pending && !created)
        throw runtime_error("Файл вкладов не найден. Восстановите профиль из резервной копии.");
    if (pending &&
        (created || fs::exists(folder / "selected.bin") || security::read(marker, 8) != "1"))
        throw runtime_error("Состояние базы не удалось проверить. Обратитесь к администратору.");
    return pending;
}

bool ServiceStore::needsDatabase(const string& login) const {
    return databasePending(accountPath(login));
}

void ServiceStore::createDatabase(const string& login, const string& password) {
    requireClient(login, password);
    const auto folder = accountPath(login);
    if (!databasePending(folder))
        throw runtime_error("База уже существует. Перезапись запрещена.");
    BankStore(folder / "deposits.bin", key).create();
    if (!fs::remove(folder / "database.pending"))
        throw runtime_error("Не удалось завершить создание базы.");
    event(login, false, "Создание базы");
}
#endif

namespace {
bool hasDepositFile(const fs::path& folder) {
    if (!fs::is_directory(folder) || !fs::exists(folder / "account.bin"))
        return false;
#ifdef BANKVAULT_OFFLINE
    return !ServiceStore::databasePending(folder);
#else
    return true;
#endif
}
}

void ServiceStore::registerClient(const string& login, const string& password) {
    validateNewLogin(login);
    validateNewPassword(password);
    fs::path folder = accountPath(login);
    if (!fs::create_directory(folder))
        throw runtime_error("Пользователь уже существует.");
    fs::permissions(folder, fs::perms::owner_all, fs::perm_options::replace);
    try {
        Auth(folder / "account.bin").setup(login, password);
#ifdef BANKVAULT_OFFLINE
        security::write(folder / "database.pending", "1");
#else
        BankStore(folder / "deposits.bin", key).create();
#endif
        event(login, false, "Регистрация");
    } catch (...) {
        fs::remove_all(folder);
        throw;
    }
}

bool ServiceStore::authenticate(const string& login, const string& password) const {
    string name = "client:" + login;
    checkAttempts(name);
    try {
        Key credential = Auth(accountPath(login) / "account.bin").login(login, password);
        clearKey(credential);
        if (attempts.erase(name))
            saveAttempts();
        return true;
    } catch (const exception&) {
        failedAttempt(name);
        return false;
    }
}

void ServiceStore::requireClient(const string& login, const string& password) const {
    if (!authenticate(login, password))
        throw runtime_error("Неверный логин или пароль.");
}

void ServiceStore::requireAdmin(const string& login, const string& password) const {
    if (!authenticateAdmin(login, password)) {
        throw runtime_error("Неверный логин или пароль администратора.");
    }
}

void ServiceStore::addDeposit(const string& login, const string& password, const Deposit& deposit) {
    requireClient(login, password);
    validateInput(deposit);
    for (const auto& entry : fs::directory_iterator(root)) {
        if (!hasDepositFile(entry.path()))
            continue;
        Deposit existing;
        if (BankStore(entry.path() / "deposits.bin", key).find(deposit.account, existing))
            throw runtime_error("Такой номер вклада уже существует.");
    }
    BankStore(accountPath(login) / "deposits.bin", key).add(deposit);
    event(login, false, "Создание вклада", deposit.account, {}, encode(deposit));
}

void ServiceStore::updateDeposit(const string& login, const string& password,
                                 const Deposit& deposit) {
    requireClient(login, password);
    BankStore store(accountPath(login) / "deposits.bin", key);
    Deposit before;
    if (!store.find(deposit.account, before))
        throw runtime_error("Вклад не найден.");
    validateInput(deposit, &before);
    store.update(deposit);
    event(login, false, "Изменение вклада", deposit.account, encode(before), encode(deposit));
}

void ServiceStore::deleteDeposit(const string& login, const string& password,
                                 const string& account) {
    requireClient(login, password);
    BankStore store(accountPath(login) / "deposits.bin", key);
    Deposit before;
    if (!store.find(account, before))
        throw runtime_error("Вклад не найден.");
    store.erase(account);
    event(login, false, "Удаление вклада", account, encode(before));
}

vector<Deposit> ServiceStore::clientDeposits(const string& login, const string& password) const {
    requireClient(login, password);
    vector<Deposit> deposits;
    BankStore(accountPath(login) / "deposits.bin", key).each([&](const Deposit& d) {
        deposits.push_back(d);
    });
    return deposits;
}

vector<Deposit> ServiceStore::allDeposits(const string& login, const string& password) const {
    requireAdmin(login, password);
    vector<Deposit> deposits;
    for (const auto& entry : fs::directory_iterator(root)) {
        if (hasDepositFile(entry.path())) {
            BankStore(entry.path() / "deposits.bin", key).each([&](const Deposit& d) {
                deposits.push_back(d);
            });
        }
    }
    return deposits;
}

size_t ServiceStore::exportMinimum(const string& login, const string& password, uint64_t minimum,
                                   bool admin) {
    if (!admin) {
        requireClient(login, password);
        fs::path folder = accountPath(login);
        size_t count =
            BankStore(folder / "deposits.bin", key).exportMinimum(folder / "selected.bin", minimum);
        event(login, false, "Создание выборки", {}, {}, "Записей: " + to_string(count));
        return count;
    }
    vector<Deposit> deposits = allDeposits(login, password);
    fs::path target = root / "admin-selected.bin", temporary = root / ".admin-selected.tmp";
    if (fs::exists(temporary))
        throw runtime_error("Незавершённая выборка требует проверки.");
    size_t count = 0;
    try {
        BankStore output(temporary, key);
        output.create();
        for (const auto& d : deposits)
            if (d.kopecks >= minimum) {
                output.add(d);
                ++count;
            }
        fs::rename(temporary, target);
    } catch (...) {
        error_code ignored;
        fs::remove(temporary, ignored);
        throw;
    }
    event(login, true, "Создание выборки", {}, {}, "Записей: " + to_string(count));
    return count;
}

vector<Deposit> ServiceStore::selectedDeposits(const string& login, const string& password,
                                               bool admin) const {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    fs::path file = admin ? root / "admin-selected.bin" : accountPath(login) / "selected.bin";
#ifdef BANKVAULT_OFFLINE
    if (!fs::exists(file))
        throw runtime_error("Выборка ещё не создана. Нажмите «Сформировать выборку».");
#endif
    vector<Deposit> result;
    BankStore(file, key).each([&](const Deposit& d) {
        result.push_back(d);
    });
    return result;
}

void ServiceStore::verify(const string& login, const string& password, bool admin) const {
    if (admin) {
        allDeposits(login, password);
        return;
    }
    requireClient(login, password);
    BankStore(accountPath(login) / "deposits.bin", key).each([](const Deposit&) {
    });
}

bool ServiceStore::find(const string& login, const string& password, const string& account,
                        bool admin, Deposit& result) const {
    if (!admin) {
        requireClient(login, password);
        return BankStore(accountPath(login) / "deposits.bin", key).find(account, result);
    }
    requireAdmin(login, password);
    for (const auto& entry : fs::directory_iterator(root)) {
        if (hasDepositFile(entry.path()) &&
            BankStore(entry.path() / "deposits.bin", key).find(account, result))
            return true;
    }
    return false;
}
