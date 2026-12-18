#pragma once
#include "BankStore.h"
#include "SecurityTools.h"
#include <memory>
#include <functional>
#include <filesystem>
#include <string>
#include <vector>
#include <chrono>
#include <unordered_map>

using namespace std;

class ServiceStore {
    filesystem::path root;
    Key key;
    filesystem::path originalRoot, versions, control;
    std::unique_ptr<security::AuditLog> audit;
    bool transactionActive = false;
    std::vector<std::vector<std::string>> pendingAudit;

    struct Session {
        std::string login;
        bool admin;
        std::chrono::steady_clock::time_point last;
    };

    std::unordered_map<std::string, Session> sessions;

    struct MfaPending {
        std::string secret;
        std::chrono::steady_clock::time_point created;
    };

    std::unordered_map<std::string, MfaPending> pendingMfa;
    std::chrono::seconds idleTimeout{300};
    filesystem::path mfaPath(const string& login, bool admin) const;
    void event(const string& login, bool admin, const string& action, const string& account = {},
               const string& before = {}, const string& after = {},
               const string& result = "Успешно");
    void flushAudit();
    void invalidateSessions(const string& login, bool admin);
    void validateTree(const filesystem::path& path, const Key& dataKey) const;
    void publish(const filesystem::path& stage);

    struct Attempts {
        unsigned failures = 0;
        int64_t unixLast = 0;
        std::chrono::steady_clock::time_point last{};
    };

    mutable std::unordered_map<std::string, Attempts> attempts;
    void saveAttempts() const;
    void loadAttempts();
    void checkAttempts(const std::string& name) const;
    void failedAttempt(const std::string& name) const;
    filesystem::path accountPath(const string& login) const;
    void requireClient(const string& login, const string& password) const;
    void requireAdmin(const string& login, const string& password) const;

public:
    ServiceStore(filesystem::path root, const Key& key);
    ~ServiceStore();
    ServiceStore(const ServiceStore&) = delete;
    ServiceStore& operator=(const ServiceStore&) = delete;
    vector<string> executeOnce(const string& login, bool admin, const string& id,
                               const string& command, const string& argument,
                               const function<vector<string>()>& operation);
    string startSession(const string& login, const string& password, bool admin,
                        const string& otp = {});
    void authorize(const string& login, const string& password, bool admin, const string& token);
    void revokeOtherSessions(const string& token);
    void endSession(const string& token);

    void setIdleTimeoutForTests(std::chrono::seconds timeout) {
        idleTimeout = timeout;
    }

    void securityEvent(const string& login, bool admin, const string& action,
                       const string& result = "Успешно");
    void confirmPassword(const string& login, const string& currentPassword, bool admin,
                         const string& entered) const;
    bool mfaEnabled(const string& login, bool admin) const;
    string beginMfa(const string& login, const string& password, bool admin);
    void finishMfa(const string& login, const string& password, bool admin, const string& otp);
    void disableMfa(const string& login, const string& password, bool admin, const string& otp);
    vector<string> history(const string& login, const string& password, bool admin,
                           const string& account = {}) const;
    vector<string> securityJournal(const string& login, const string& password) const;
    string createBackup(const string& login, const string& password, const string& backupPassword);
    void restoreBackup(const string& login, const string& password, const string& archive,
                       const string& backupPassword);
    void rotateKey(const string& login, const string& password);
    string statement(const string& login, const string& password, bool admin,
                     const string& account);
    void setupAdmin(const string& login, const string& password);
#ifdef BANKVAULT_OFFLINE
    static bool databasePending(const filesystem::path& folder);
    bool needsDatabase(const string& login) const;
    void createDatabase(const string& login, const string& password);
#endif
    void registerClient(const string& login, const string& password);
    bool authenticate(const string& login, const string& password) const;
    bool authenticateAdmin(const string& login, const string& password) const;
    bool hasAdmin() const;
    string createRecovery(const string& login, const string& password, bool admin);
    void restorePassword(const string& login, const string& password, const string& token,
                         bool admin);
    void changePassword(const string& login, const string& oldPassword, const string& newPassword,
                        bool admin);
    void addDeposit(const string& login, const string& password, const Deposit& deposit);
    void updateDeposit(const string& login, const string& password, const Deposit& deposit);
    void deleteDeposit(const string& login, const string& password, const string& account);
    vector<Deposit> clientDeposits(const string& login, const string& password) const;
    vector<Deposit> allDeposits(const string& login, const string& password) const;
    size_t exportMinimum(const string& login, const string& password, uint64_t minimum, bool admin);
    vector<Deposit> selectedDeposits(const string& login, const string& password, bool admin) const;
    void verify(const string& login, const string& password, bool admin) const;
    bool find(const string& login, const string& password, const string& account, bool admin,
              Deposit& result) const;
};
