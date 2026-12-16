#pragma once
#include "ServiceStore.h"

// Локальный сеанс окна. Вызовы хранилища выполняются в этом же процессе.
class LocalSession {
    ServiceStore& store;
    std::string login, password, session;
    bool administrator, locked = false;
    void authorize();
    void requireRole(bool admin) const;
    void invalidate();

    void change(const std::string& name, const std::function<void()>& action);
public:
    LocalSession(ServiceStore& storage, std::string name, const std::string& secret, bool admin = false);
    ~LocalSession();
    LocalSession(const LocalSession&) = delete;
    LocalSession& operator=(const LocalSession&) = delete;
    bool hasAdmin();
    void setupAdmin();
    void registerClient();
    bool needsDatabase();
    void createDatabase();
    void authenticate(const string& otp = {});
    void lock();
    void unlock(const string& secret, const string& otp = {});
    bool isLocked() const { return locked; }
    string username() const { return login; }
    bool isAdmin() const { return administrator; }
    void revealNumbers(bool reveal);
    void confirmPassword(const string& entered);
    bool mfaEnabled();
    string beginMfa();
    void finishMfa(const string& code);
    void disableMfa(const string& code);
    vector<string> history(const string& account = {});
    vector<string> journal();
    string backup(const string& secret);
    void restoreBackup(const string& archive, const string& secret);
    void rotateKey();
    string statement(const string& account);
    string createRecovery();
    void restorePassword(const string& token);
    void changePassword(const string& newPassword);
    void add(const Deposit& deposit);
    void update(const Deposit& deposit);
    void erase(const string& account);
    vector<Deposit> list();
    size_t exportMinimum(uint64_t minimum);
    vector<Deposit> selected();
    void verify();
    bool find(const string& account, Deposit& result);
};
