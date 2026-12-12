#pragma once
#include "Crypto.h"
#include "Deposit.h"
#include <filesystem>
#include <functional>
#include <vector>

using namespace std;

class BankStore {
    filesystem::path path;
    Key key;
    void rewrite(const function<bool(Deposit&)>& transform, const Deposit* append);

public:
    BankStore(filesystem::path p, const Key& k) : path(move(p)), key(k) {
    }

    ~BankStore() {
        clearKey(key);
    }

    BankStore(const BankStore&) = delete;
    BankStore& operator=(const BankStore&) = delete;
    void create();
    bool verifyIntegrity() const;
    void copyEncrypted(const filesystem::path& target, const Key& targetKey) const;
    void each(const function<void(const Deposit&)>& visit) const;
    bool find(const string& account, Deposit& found) const;
    void add(const Deposit& d);
    void update(const Deposit& d);
    void erase(const string& account);
    size_t exportMinimum(const filesystem::path& output, uint64_t minimum) const;
    vector<Deposit> sorted(bool descending) const;
};
