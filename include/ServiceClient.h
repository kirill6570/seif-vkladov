#pragma once
#include "Deposit.h"
#include <filesystem>
#include <string>
#include <vector>

using namespace std;

class ServiceClient {
    filesystem::path socketPath;
    string login;
    string password;
    bool administrator;
    mutable string session;
    mutable bool locked = false;
    mutable string pendingId, pendingFingerprint;
    vector<string> request(const string& command, const string& argument = {},
                           bool hasArgument = false, bool list = false) const;

public:
    ServiceClient(filesystem::path socketPath, string login, string password,
                  bool administrator = false);
    ~ServiceClient();
    ServiceClient(const ServiceClient&) = delete;
    ServiceClient& operator=(const ServiceClient&) = delete;
    bool hasAdmin() const;
    void setupAdmin() const;
    void registerClient() const;
    void authenticate(const string& otp = {}) const;
    void lock();
    void unlock(const string& secret, const string& otp = {});

    bool isLocked() const {
        return locked;
    }

    string username() const {
        return login;
    }

    bool isAdmin() const {
        return administrator;
    }

    void revealNumbers(bool reveal) const;
    void confirmPassword(const string& entered) const;
    bool mfaEnabled() const;
    string beginMfa() const;
    void finishMfa(const string& code) const;
    void disableMfa(const string& code) const;
    vector<string> history(const string& account = {}) const;
    vector<string> journal() const;
    string backup(const string& secret) const;
    void restoreBackup(const string& archive, const string& secret) const;
    void rotateKey() const;
    string statement(const string& account) const;
    string createRecovery() const;
    void restorePassword(const string& token) const;
    void changePassword(const string& newPassword);
    void add(const Deposit& deposit) const;
    void update(const Deposit& deposit) const;
    void erase(const string& account) const;
    vector<Deposit> list() const;
    size_t exportMinimum(uint64_t minimum) const;
    vector<Deposit> selected() const;
    void verify() const;
    bool find(const string& account, Deposit& result) const;
};
