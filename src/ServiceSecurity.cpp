#include "ServiceStore.h"
#include "Auth.h"
#include "CredentialRules.h"
#include "SecretGuard.h"
#include <openssl/crypto.h>
#include <algorithm>
#include <ctime>
#include <fstream>
#include <iomanip>
#include <sstream>
#include <set>
#include <stdexcept>
using namespace std;
namespace fs = filesystem;
using security::pack;
using security::unpack;

namespace {
string keyBytes(const Key& k) {
    return string(reinterpret_cast<const char*>(k.data()), k.size());
}

bool dataFile(const fs::path& path) {
    string n = path.filename();
    return n == "deposits.bin" || n == "selected.bin" || n == "admin-selected.bin";
}

bool safeFile(const fs::path& path) {
    if (path.is_absolute() || path.empty())
        return false;
    vector<string> parts;
    for (const auto& p : path)
        parts.push_back(p.string());
    if (parts.size() > 2 || parts.empty())
        return false;
    if (parts.size() == 2 && (parts[0].empty() || parts[0].size() > 240 ||
                              parts[0].find_first_not_of("0123456789abcdef") != string::npos))
        return false;
    string n = parts.back();
#ifdef BANKVAULT_OFFLINE
    if (n == "database.pending")
        return parts.size() == 2;
#endif
    return n == "account.bin" || n == "administrator.bin" || n == "deposits.bin" ||
           n == "selected.bin" || n == "admin-selected.bin" || n == "recovery.hash" ||
           n == "admin.mfa" || n == "client.mfa" || n == "account.bin.history" ||
           n == "administrator.bin.history";
}

void copyTree(const fs::path& source, const fs::path& target) {
    fs::create_directories(target);
    fs::permissions(target, fs::perms::owner_all);
    for (const auto& item : fs::recursive_directory_iterator(source)) {
        auto relative = fs::relative(item.path(), source);
        if (item.is_symlink())
            throw runtime_error("Символические ссылки в хранилище запрещены.");
        if (item.is_directory()) {
            fs::create_directories(target / relative);
            fs::permissions(target / relative, fs::perms::owner_all);
        } else if (item.is_regular_file() && relative != ".session.lock")
            security::write(target / relative, security::read(item.path()));
        else if (!item.is_regular_file())
            throw runtime_error("Недопустимый объект в хранилище.");
    }
}

string describe(const string& encoded) {
    if (encoded.empty())
        return "—";
    try {
        auto d = decode(encoded);
        return "Номер: " + d.account + "\nВкладчик: " + d.owner + "\nПродукт: " + d.product +
               "\nОткрыт: " + d.opened + "\nСумма, коп.: " + to_string(d.kopecks) +
               "\nСтавка, базисные пункты: " + to_string(d.rateBasisPoints) +
               "\nСрок: " + termLabel(d.months);
    } catch (...) {
        return encoded;
    }
}

string line(const vector<string>& e) {
    return e[1] + " | " + e[2] + " | " + e[3] + "\n" + e[4] +
           (e[5].empty() ? "" : "\nВклад: " + e[5]) + "\nРезультат: " + e[8] +
           (e[6].empty() && e[7].empty()
                ? ""
                : "\nБыло:\n" + describe(e[6]) + "\nСтало:\n" + describe(e[7]));
}
}

void ServiceStore::saveAttempts() const {
    vector<string> values;
    for (const auto& entry : attempts)
        values.push_back(pack(
            {entry.first, to_string(entry.second.failures), to_string(entry.second.unixLast)}));
    security::write(root / ".attempts.bin", seal(pack(values), key));
}

void ServiceStore::loadAttempts() {
    if (!fs::exists(root / ".attempts.bin"))
        return;
    auto values = unpack(unseal(security::read(root / ".attempts.bin"), key, security::maxBlob));
    if (values.size() > 1024)
        throw runtime_error("Повреждены ограничения входа.");
    for (const auto& value : values) {
        auto entry = unpack(value);
        if (entry.size() != 3)
            throw runtime_error("Повреждены ограничения входа.");
        int64_t last = stoll(entry[2]), age = max<int64_t>(0, time(nullptr) - last);
        unsigned failures = stoul(entry[1]);
        if (age >= 300)
            continue;
        attempts[entry[0]] = {failures, last, chrono::steady_clock::now() - chrono::seconds(age)};
    }
}

void ServiceStore::event(const string& login, bool admin, const string& action,
                         const string& account, const string& before, const string& after,
                         const string& result) {
    vector<string> value{security::hex(randomBytes(16)),
                         security::stamp(),
                         login.substr(0, 120),
                         admin ? "Администратор" : "Клиент",
                         action,
                         account,
                         before,
                         after,
                         result};
    if (transactionActive)
        pendingAudit.push_back(move(value));
    else
        audit->append(value);
}

void ServiceStore::securityEvent(const string& login, bool admin, const string& action,
                                 const string& result) {
    event(login, admin, action, {}, {}, {}, result);
}

void ServiceStore::flushAudit() {
    fs::path file = root / ".audit-outbox";
    if (!fs::exists(file))
        return;
    auto entries = unpack(unseal(security::read(file), key, security::maxBlob));
    for (const auto& value : entries)
        audit->append(unpack(value));
    security::write(file, seal(pack({}), key));
}

void ServiceStore::publish(const fs::path& stage) {
    security::write(control / "active", stage.filename().string());
}

vector<string> ServiceStore::executeOnce(const string& login, bool admin, const string& id,
                                         const string& command, const string& argument,
                                         const function<vector<string>()>& operation) {
    if (transactionActive)
        throw runtime_error("Вложенная операция запрещена.");
    if (id.size() != 32 || id.find_first_not_of("0123456789abcdef") != string::npos)
        throw runtime_error("Неверный идентификатор операции.");
    flushAudit();
    audit->entries();
    string fingerprint = security::hash(pack({login, admin ? "1" : "0", command, argument}));
    vector<string> cache;
    if (fs::exists(root / ".requests.bin"))
        cache = unpack(unseal(security::read(root / ".requests.bin"), key, security::maxBlob));
    for (const auto& value : cache) {
        auto entry = unpack(value);
        if (entry.size() != 3)
            throw runtime_error("Повреждён журнал идентификаторов операций.");
        if (entry[0] == id) {
            if (entry[1] != fingerprint)
                throw runtime_error("Идентификатор уже использован для другой операции.");
            return unpack(entry[2]);
        }
    }
    fs::create_directories(versions);
    fs::permissions(versions, fs::perms::owner_all);
    fs::path stage = versions / security::hex(randomBytes(16)), oldRoot = root;
    Key oldKey = key;
    auto oldSessions = sessions;
    try {
        copyTree(root, stage);
        root = stage;
        transactionActive = true;
        pendingAudit.clear();
        auto response = operation();
        saveAttempts();
        cache.push_back(pack({id, fingerprint, pack(response)}));
        security::write(root / ".requests.bin", seal(pack(cache), key));
        vector<string> outbox;
        for (const auto& e : pendingAudit)
            outbox.push_back(pack(e));
        security::write(root / ".audit-outbox", seal(pack(outbox), key));
        security::write(root / ".master-key", keyBytes(key));
        validateTree(root, key);
        publish(stage);
        transactionActive = false;
        pendingAudit.clear();
        clearKey(oldKey);
    } catch (...) {
        root = oldRoot;
        key = oldKey;
        clearKey(oldKey);
        sessions = move(oldSessions);
        transactionActive = false;
        pendingAudit.clear();
        error_code ignored;
        fs::remove_all(stage, ignored);
        throw;
    }
    flushAudit();
    error_code ignored;
    if (oldRoot != originalRoot)
        fs::remove_all(oldRoot, ignored);
    else
        for (const auto& item : fs::directory_iterator(originalRoot))
            if (item.path().filename() != ".session.lock")
                fs::remove_all(item.path(), ignored);
    for (const auto& value : cache) {
        auto e = unpack(value);
        if (e[0] == id)
            return unpack(e[2]);
    }
    throw runtime_error("Результат операции не найден.");
}

void ServiceStore::validateTree(const fs::path& path, const Key& dataKey) const {
    set<string> accounts;
    for (const auto& entry : fs::recursive_directory_iterator(path)) {
        if (entry.is_symlink())
            throw runtime_error("Ссылка в хранилище запрещена.");
        if (!entry.is_regular_file())
            continue;
        if (dataFile(entry.path()))
            BankStore(entry.path(), dataKey).each([&](const Deposit& d) {
                if (entry.path().filename() == "deposits.bin" && !accounts.insert(d.account).second)
                    throw runtime_error("В копии повторяется номер вклада.");
            });
        if (entry.path().filename() == "account.bin" ||
            entry.path().filename() == "administrator.bin") {
            string bytes = security::read(entry.path(), 1024);
            istringstream input(bytes);
            string magic, name;
            if (!getline(input, magic) || !getline(input, name) ||
                (magic != "BAUTH1" && magic != "BAUTH2") || name.empty() || name.size() > 120)
                throw runtime_error("Повреждена учётная запись в копии.");
            if (entry.path().filename() == "account.bin") {
                const auto folder = entry.path().parent_path();
                if (folder.filename() != security::hex(name))
                    throw runtime_error("Учётная запись не соответствует каталогу вкладов.");
#ifdef BANKVAULT_OFFLINE
                databasePending(folder);
#else
                if (!fs::exists(folder / "deposits.bin"))
                    throw runtime_error("Учётная запись не соответствует каталогу вкладов.");
#endif
            }
        }
        if (entry.path().extension() == ".mfa") {
            auto fields = unpack(unseal(security::read(entry.path()), dataKey));
            if (fields.size() != 2 || fields[0].size() != 20)
                throw runtime_error("Повреждены настройки второго фактора.");
        }
    }
}

fs::path ServiceStore::mfaPath(const string& login, bool admin) const {
    return admin ? root / "admin.mfa" : accountPath(login) / "client.mfa";
}

bool ServiceStore::mfaEnabled(const string& login, bool admin) const {
    return fs::exists(mfaPath(login, admin));
}

void ServiceStore::invalidateSessions(const string& login, bool admin) {
    for (auto it = sessions.begin(); it != sessions.end();)
        if (it->second.login == login && it->second.admin == admin)
            it = sessions.erase(it);
        else
            ++it;
}

string ServiceStore::startSession(const string& login, const string& password, bool admin,
                                  const string& otp) {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    if (mfaEnabled(login, admin)) {
        string name = "mfa:" + string(admin ? "admin:" : "client:") + login;
        checkAttempts(name);
        auto data = unpack(unseal(security::read(mfaPath(login, admin)), key));
        if (data.size() != 2)
            throw runtime_error("Повреждены настройки второго фактора.");
        SecretGuard secret(data[0]);
        int64_t step = security::verifyTotp(data[0], otp, stoll(data[1]), time(nullptr));
        if (step < 0) {
            if (!otp.empty())
                failedAttempt(name);
            throw runtime_error(
                "MFA_REQUIRED: Введите новый шестизначный код из приложения-аутентификатора.");
        }
        security::write(mfaPath(login, admin), seal(pack({data[0], to_string(step)}), key));
        attempts.erase(name);
    }
    auto now = chrono::steady_clock::now();
    for (auto it = sessions.begin(); it != sessions.end();)
        if (now - it->second.last >= idleTimeout)
            it = sessions.erase(it);
        else
            ++it;
    if (sessions.size() >= 1024)
        throw runtime_error("Слишком много активных сеансов.");
    string token = security::hex(randomBytes(32));
    sessions[token] = {login, admin, now};
    securityEvent(login, admin, "Вход в приложение");
    return token;
}

void ServiceStore::authorize(const string& login, const string& password, bool admin,
                             const string& token) {
    auto it = sessions.find(token);
    if (it == sessions.end() || it->second.login != login || it->second.admin != admin ||
        chrono::steady_clock::now() - it->second.last >= idleTimeout) {
        if (it != sessions.end())
            sessions.erase(it);
        throw runtime_error("SESSION_EXPIRED: Сеанс заблокирован. Войдите повторно.");
    }
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    it->second.last = chrono::steady_clock::now();
}

void ServiceStore::revokeOtherSessions(const string& token) {
    auto keep = sessions.find(token);
    if (keep == sessions.end())
        return;
    string login = keep->second.login;
    bool admin = keep->second.admin;
    for (auto it = sessions.begin(); it != sessions.end();) {
        if (it->first != token && it->second.login == login && it->second.admin == admin)
            it = sessions.erase(it);
        else
            ++it;
    }
}

void ServiceStore::endSession(const string& token) {
    auto it = sessions.find(token);
    if (it != sessions.end()) {
        securityEvent(it->second.login, it->second.admin, "Завершение сеанса");
        sessions.erase(it);
    }
}

void ServiceStore::confirmPassword(const string& login, const string&, bool admin,
                                   const string& entered) const {
    if (admin)
        requireAdmin(login, entered);
    else
        requireClient(login, entered);
}

string ServiceStore::beginMfa(const string& login, const string& password, bool admin) {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    if (mfaEnabled(login, admin))
        throw runtime_error("Второй фактор уже включён.");
    string secret = randomBytes(20);
    string id = string(admin ? "admin:" : "client:") + login;
    pendingMfa[id] = {secret, chrono::steady_clock::now()};
    return security::base32(secret);
}

void ServiceStore::finishMfa(const string& login, const string& password, bool admin,
                             const string& otp) {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    if (!fs::exists((admin ? root : accountPath(login)) / "recovery.hash"))
        throw runtime_error("Сначала сохраните отдельный ключ восстановления доступа.");
    string id = string(admin ? "admin:" : "client:") + login;
    auto it = pendingMfa.find(id);
    if (it == pendingMfa.end() ||
        chrono::steady_clock::now() - it->second.created > chrono::minutes(10))
        throw runtime_error("Настройка истекла. Начните заново.");
    string name = "mfa-config:" + id;
    checkAttempts(name);
    int64_t step = security::verifyTotp(it->second.secret, otp, -1, time(nullptr));
    if (step < 0) {
        failedAttempt(name);
        throw runtime_error("Неверный одноразовый код.");
    }
    security::write(mfaPath(login, admin), seal(pack({it->second.secret, to_string(step)}), key));
    OPENSSL_cleanse(it->second.secret.data(), it->second.secret.size());
    pendingMfa.erase(it);
    attempts.erase(name);
    event(login, admin, "Включение второго фактора");
}

void ServiceStore::disableMfa(const string& login, const string& password, bool admin,
                              const string& otp) {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    if (!mfaEnabled(login, admin))
        throw runtime_error("Второй фактор не включён.");
    string name = "mfa-disable:" + string(admin ? "admin:" : "client:") + login;
    checkAttempts(name);
    auto data = unpack(unseal(security::read(mfaPath(login, admin)), key));
    SecretGuard guard(data[0]);
    if (security::verifyTotp(data[0], otp, stoll(data[1]), time(nullptr)) < 0) {
        failedAttempt(name);
        throw runtime_error("Неверный или уже использованный одноразовый код.");
    }
    fs::remove(mfaPath(login, admin));
    invalidateSessions(login, admin);
    attempts.erase(name);
    event(login, admin, "Отключение второго фактора");
}

vector<string> ServiceStore::history(const string& login, const string& password, bool admin,
                                     const string& account) const {
    if (admin)
        requireAdmin(login, password);
    else
        requireClient(login, password);
    vector<string> result;
    auto entries = audit->entries();
    for (auto it = entries.rbegin(); it != entries.rend() && result.size() < 500; ++it)
        if (!(*it)[5].empty() && (admin || ((*it)[2] == login && (*it)[3] == "Клиент")) &&
            (account.empty() || (*it)[5] == account))
            result.push_back(line(*it));
    return result;
}

vector<string> ServiceStore::securityJournal(const string& login, const string& password) const {
    requireAdmin(login, password);
    vector<string> result;
    auto entries = audit->entries();
    for (auto it = entries.rbegin(); it != entries.rend() && result.size() < 500; ++it)
        result.push_back(line(*it));
    return result;
}

string ServiceStore::createBackup(const string& login, const string& password,
                                  const string& backupPassword) {
    requireAdmin(login, password);
    validateNewPassword(backupPassword);
    vector<string> files{"BANKVAULT-BACKUP-1", keyBytes(key)};
    for (const auto& entry : fs::recursive_directory_iterator(root))
        if (entry.is_regular_file()) {
            auto rel = fs::relative(entry.path(), root);
            if (safeFile(rel))
                files.push_back(pack({rel.generic_string(), security::read(entry.path())}));
        }
    string plain = pack(files);
    SecretGuard plainGuard(plain);
    string salt = randomBytes(16);
    Key wrapping = deriveKey(backupPassword, salt + "BANKVAULT-BACKUP-1");
    string result;
    try {
        result = "BVBK1" + salt + seal(plain, wrapping);
    } catch (...) {
        clearKey(wrapping);
        throw;
    }
    clearKey(wrapping);
    event(login, true, "Создание зашифрованной резервной копии");
    return result;
}

void ServiceStore::restoreBackup(const string& login, const string& password, const string& archive,
                                 const string& backupPassword) {
    requireAdmin(login, password);
    if (!transactionActive)
        throw runtime_error("Восстановление возможно только внутри защищённой операции.");
    if (archive.size() < 49 || archive.compare(0, 5, "BVBK1"))
        throw runtime_error("Неподдерживаемая резервная копия.");
    Key wrapping = deriveKey(backupPassword, archive.substr(5, 16) + "BANKVAULT-BACKUP-1");
    string plain;
    try {
        plain = unseal(archive.substr(21), wrapping, security::maxBlob);
    } catch (...) {
        clearKey(wrapping);
        throw runtime_error("Неверный пароль копии или нарушена её целостность.");
    }
    clearKey(wrapping);
    SecretGuard plainGuard(plain);
    auto files = unpack(plain);
    if (files.size() < 2 || files[0] != "BANKVAULT-BACKUP-1" || files[1].size() != 32)
        throw runtime_error("Несовместимая резервная копия.");
    Key backupKey{};
    copy(files[1].begin(), files[1].end(), backupKey.begin());
    SecretGuard backupKeyGuard(files[1]);
    fs::path imported = versions / security::hex(randomBytes(16));
    fs::create_directories(imported);
    fs::permissions(imported, fs::perms::owner_all);
    try {
        for (size_t i = 2; i < files.size(); ++i) {
            auto f = unpack(files[i]);
            if (f.size() != 2 || !safeFile(f[0]) || fs::exists(imported / f[0]))
                throw runtime_error("Некорректный состав резервной копии.");
            security::write(imported / f[0], f[1]);
        }
        validateTree(imported, backupKey);
        for (const string& name :
             {"administrator.bin", "administrator.bin.history", "admin.mfa", "recovery.hash"}) {
            fs::remove(imported / name);
            if (fs::exists(root / name)) {
                string bytes = security::read(root / name);
                if (name == "admin.mfa")
                    bytes = seal(unseal(bytes, key), backupKey);
                security::write(imported / name, bytes);
            }
        }
        vector<fs::path> old;
        for (const auto& entry : fs::directory_iterator(root))
            old.push_back(entry.path());
        for (const auto& path : old)
            fs::remove_all(path);
        copyTree(imported, root);
        key = backupKey;
        sessions.clear();
        event(login, true, "Восстановление резервной копии", {}, {},
              "Проверена целостность; текущий администратор сохранён");
        fs::remove_all(imported);
        clearKey(backupKey);
    } catch (...) {
        error_code ignored;
        fs::remove_all(imported, ignored);
        clearKey(backupKey);
        throw;
    }
}

void ServiceStore::rotateKey(const string& login, const string& password) {
    requireAdmin(login, password);
    if (!transactionActive)
        throw runtime_error("Смена ключа возможна только внутри защищённой операции.");
    Key replacement{};
    string raw = randomBytes(32);
    copy(raw.begin(), raw.end(), replacement.begin());
    SecretGuard guard(raw);
    try {
        vector<fs::path> files;
        for (const auto& entry : fs::recursive_directory_iterator(root))
            if (entry.is_regular_file())
                files.push_back(entry.path());
        for (const auto& file : files) {
            if (dataFile(file)) {
                auto tmp = file.parent_path() / (file.filename().string() + ".rotated");
                BankStore(file, key).copyEncrypted(tmp, replacement);
                fs::rename(tmp, file);
                security::write(file, security::read(file));
            } else if (file.extension() == ".mfa")
                security::write(file, seal(unseal(security::read(file), key), replacement));
        }
        validateTree(root, replacement);
        key = replacement;
        sessions.clear();
        event(login, true, "Смена ключа шифрования", {}, {}, "Все вклады и выборки перешифрованы");
        clearKey(replacement);
    } catch (...) {
        clearKey(replacement);
        throw;
    }
}

string ServiceStore::statement(const string& login, const string& password, bool admin,
                               const string& account) {
    Deposit d;
    if (!find(login, password, account, admin, d))
        throw runtime_error("Вклад не найден или недоступен.");
    auto money = [](uint64_t value) {
        string n = to_string(value / 100);
        string c = to_string(value % 100);
        return n + "," + (c.size() == 1 ? "0" : "") + c;
    };
    int year = stoi(d.opened.substr(0, 4)), month = stoi(d.opened.substr(5, 2)),
        day = stoi(d.opened.substr(8, 2));
    int total = year * 12 + month - 1 + d.months;
    year = total / 12;
    month = total % 12 + 1;
    int days[] = {31, 28, 31, 30, 31, 30, 31, 31, 30, 31, 30, 31};
    int end =
        days[month - 1] + (month == 2 && year % 4 == 0 && (year % 100 != 0 || year % 400 == 0));
    ostringstream maturity;
    maturity << setw(4) << setfill('0') << year << '-' << setw(2) << month << '-' << setw(2)
             << min(day, end);
    event(login, admin, "Формирование выписки", account);
    const string heading =
        "СЕЙФ ВКЛАДОВ\n" + string(d.months ? "Выписка по вкладу" : "Выписка по счёту") +
        "\n\nВыгружено: " + login + " (" + (admin ? "администратор" : "клиент") + "), " +
        security::stamp() + "\n\nНомер: " + d.account + "\nФамилия, имя, отчество: " + d.owner +
        "\nБанковский продукт: " + d.product + "\nДата открытия: " + d.opened +
        "\nСумма: " + money(d.kopecks) + " руб.\nГодовая ставка: " + money(d.rateBasisPoints) +
        "%\nСрок: " + termLabel(d.months);
    const auto income = projectedInterest(d);
    if (!d.months)
        return heading + "\nОценка дохода за месяц: " + money(income) +
               " руб.\n\nРасчёт за 1/12 года при неизменных сумме и ставке, без капитализации.";
    return heading + "\nДата окончания: " + maturity.str() + "\nРасчётный доход: " + money(income) +
           " руб.\nСумма с доходом: " + money(d.kopecks + income) +
           " руб.\n\nДоход рассчитан без капитализации. Выписка отражает сведения локального "
           "хранилища на момент формирования.";
}
