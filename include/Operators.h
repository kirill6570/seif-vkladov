#pragma once
#include "Crypto.h"
#include <filesystem>
#include <string>
#include <vector>

using namespace std;

class Operators {
    filesystem::path folder;
    filesystem::path recordPath(const string& login) const;

public:
    explicit Operators(filesystem::path dataFolder);
    bool exists(const string& login) const;
    vector<string> list() const;
    void setPassword(const string& login, const string& password, const Key& databaseKey,
                     bool replace);
    Key login(const string& login, const string& password) const;
    void remove(const string& login);
};
