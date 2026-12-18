#pragma once
#include <openssl/crypto.h>
#include <string>

struct SecretGuard {
    std::string& value;

    explicit SecretGuard(std::string& secret) : value(secret) {
    }

    ~SecretGuard() {
        if (!value.empty())
            OPENSSL_cleanse(value.data(), value.size());
    }

    SecretGuard(const SecretGuard&) = delete;
    SecretGuard& operator=(const SecretGuard&) = delete;
};
