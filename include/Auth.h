#pragma once
#include "Crypto.h"
#include <filesystem>

using namespace std;

class Auth {
    filesystem::path path;

public:
    explicit Auth(filesystem::path p) : path(move(p)) {
    }

    bool exists() const;
    void setup(const string& login, const string& password);
    // Меняет только защиту ключа, не перезаписывая базу вкладов.
    void changePassword(const string& login, const string& oldPassword, const string& newPassword);
    void restorePassword(const string& login, const string& newPassword, const Key& key);
    Key login(const string& login, const string& password) const;
};
