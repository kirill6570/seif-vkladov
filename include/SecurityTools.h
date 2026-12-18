#pragma once
#include "Crypto.h"
#include <filesystem>
#include <vector>
#include <cstdint>

namespace security {
constexpr size_t maxBlob = 32 * 1024 * 1024;
std::string pack(const std::vector<std::string>& values);
std::vector<std::string> unpack(const std::string& bytes);
std::string read(const std::filesystem::path& path, size_t limit = maxBlob);
void write(const std::filesystem::path& path, const std::string& bytes);
std::string hex(const std::string& bytes);
std::string hash(const std::string& bytes);
std::string mac(const Key& key, const std::string& bytes);
std::string stamp();
std::string base32(const std::string& bytes);
std::string fromBase32(const std::string& text);
std::string totp(const std::string& secret, uint64_t seconds, unsigned digits = 6);
int64_t verifyTotp(const std::string& secret, const std::string& code, int64_t lastStep,
                   uint64_t seconds);

class AuditLog {
    std::filesystem::path folder;
    Key key{};
    std::vector<std::string> load() const;

public:
    explicit AuditLog(std::filesystem::path folder);
    ~AuditLog();
    void append(const std::vector<std::string>& fields);
    std::vector<std::vector<std::string>> entries() const;
};
}
