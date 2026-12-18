#include "LocalSession.h"
#include "SecretGuard.h"
#include <stdexcept>

namespace {
void wipe(std::string& secret) {
    if (!secret.empty())
        OPENSSL_cleanse(secret.data(), secret.size());
    secret.clear();
}
}

LocalSession::LocalSession(ServiceStore& storage, string name, const string& secret, bool admin)
    : store(storage), login(move(name)), password(secret), administrator(admin) {
}

LocalSession::~LocalSession() {
    lock();
}

void LocalSession::requireRole(bool admin) const {
    if (admin != administrator)
        throw runtime_error("Недостаточно прав для операции.");
}

void LocalSession::invalidate() {
    wipe(session);
    locked = true;
}

void LocalSession::authorize() {
    if (locked)
        throw runtime_error("SESSION_EXPIRED: Сеанс заблокирован. Войдите повторно.");
    if (session.empty())
        authenticate();
    try {
        store.authorize(login, password, administrator, session);
    } catch (...) {
        invalidate();
        throw;
    }
}

void LocalSession::change(const string& name, const function<void()>& action) {
    try {
        store.executeOnce(login, administrator, security::hex(randomBytes(16)), name, {}, [&] {
            action();
            return vector<string>{};
        });
    } catch (...) {
        try {
            store.securityEvent(login, administrator, "Отказ в операции " + name);
        } catch (...) {
        }
        throw;
    }
}

bool LocalSession::hasAdmin() {
    return store.hasAdmin();
}

void LocalSession::setupAdmin() {
    requireRole(true);
    if (store.hasAdmin())
        throw runtime_error("Администратор уже создан.");
    change("Создание администратора", [&] {
        store.setupAdmin(login, password);
    });
}

void LocalSession::registerClient() {
    requireRole(false);
    change("Регистрация", [&] {
        store.registerClient(login, password);
    });
}

bool LocalSession::needsDatabase() {
    authorize();
    return !administrator && store.needsDatabase(login);
}

void LocalSession::createDatabase() {
    requireRole(false);
    authorize();
    change("Создание базы", [&] {
        store.createDatabase(login, password);
    });
}

void LocalSession::authenticate(const string& otp) {
    try {
        auto token = store.startSession(login, password, administrator, otp);
        if (!session.empty())
            store.endSession(session);
        wipe(session);
        session = move(token);
        locked = false;
    } catch (...) {
        try {
            store.securityEvent(login, administrator, "Неудачный вход");
        } catch (...) {
        }
        throw;
    }
}

void LocalSession::lock() {
    if (!session.empty()) {
        try {
            store.endSession(session);
        } catch (...) {
        }
    }
    invalidate();
    wipe(password);
}

void LocalSession::unlock(const string& secret, const string& otp) {
    lock();
    password = secret;
    try {
        authenticate(otp);
    } catch (...) {
        wipe(password);
        throw;
    }
}

void LocalSession::confirmPassword(const string& entered) {
    authorize();
    store.confirmPassword(login, password, administrator, entered);
}

void LocalSession::revealNumbers(bool reveal) {
    authorize();
    store.securityEvent(login, administrator,
                        reveal ? "Раскрытие номеров вкладов на экране"
                               : "Маскирование номеров вкладов");
}

bool LocalSession::mfaEnabled() {
    authorize();
    return store.mfaEnabled(login, administrator);
}

string LocalSession::beginMfa() {
    authorize();
    return store.beginMfa(login, password, administrator);
}

void LocalSession::finishMfa(const string& code) {
    authorize();
    change("Подключение второго фактора", [&] {
        store.finishMfa(login, password, administrator, code);
    });
    store.revokeOtherSessions(session);
}

void LocalSession::disableMfa(const string& code) {
    authorize();
    change("Отключение второго фактора", [&] {
        store.disableMfa(login, password, administrator, code);
    });
    lock();
}

vector<string> LocalSession::history(const string& account) {
    authorize();
    return store.history(login, password, administrator, account);
}

vector<string> LocalSession::journal() {
    requireRole(true);
    authorize();
    return store.securityJournal(login, password);
}

string LocalSession::backup(const string& secret) {
    requireRole(true);
    authorize();
    return store.createBackup(login, password, secret);
}

void LocalSession::restoreBackup(const string& archive, const string& secret) {
    requireRole(true);
    authorize();
    change("Восстановление копии", [&] {
        store.restoreBackup(login, password, archive, secret);
    });
    lock();
}

void LocalSession::rotateKey() {
    requireRole(true);
    authorize();
    change("Смена ключа", [&] {
        store.rotateKey(login, password);
    });
    lock();
}

string LocalSession::statement(const string& account) {
    authorize();
    return store.statement(login, password, administrator, account);
}

string LocalSession::createRecovery() {
    authorize();
    string token;
    change("Создание ключа восстановления", [&] {
        token = store.createRecovery(login, password, administrator);
    });
    return token;
}

void LocalSession::restorePassword(const string& token) {
    change("Восстановление пароля", [&] {
        store.restorePassword(login, password, token, administrator);
    });
}

void LocalSession::changePassword(const string& newPassword) {
    authorize();
    change("Смена пароля", [&] {
        store.changePassword(login, password, newPassword, administrator);
    });
    wipe(password);
    password = newPassword;
    wipe(session);
}

void LocalSession::add(const Deposit& d) {
    requireRole(false);
    authorize();
    if (store.needsDatabase(login))
        throw runtime_error("Сначала нажмите «Создать базу».");
    change("Добавление вклада", [&] {
        store.addDeposit(login, password, d);
    });
}

void LocalSession::update(const Deposit& d) {
    requireRole(false);
    authorize();
    change("Изменение вклада", [&] {
        store.updateDeposit(login, password, d);
    });
}

void LocalSession::erase(const string& number) {
    requireRole(false);
    authorize();
    change("Удаление вклада", [&] {
        store.deleteDeposit(login, password, number);
    });
}

vector<Deposit> LocalSession::list() {
    authorize();
    return administrator ? store.allDeposits(login, password)
                         : store.clientDeposits(login, password);
}

size_t LocalSession::exportMinimum(uint64_t minimum) {
    authorize();
    size_t count = 0;
    change("Сохранение выборки", [&] {
        count = store.exportMinimum(login, password, minimum, administrator);
    });
    return count;
}

vector<Deposit> LocalSession::selected() {
    authorize();
    return store.selectedDeposits(login, password, administrator);
}

void LocalSession::verify() {
    authorize();
    store.verify(login, password, administrator);
    store.securityEvent(login, administrator, "Проверка целостности хранилища");
}

bool LocalSession::find(const string& account, Deposit& result) {
    authorize();
    if (!store.find(login, password, account, administrator, result))
        return false;
    store.securityEvent(login, administrator, "Просмотр реквизитов вклада");
    return true;
}
