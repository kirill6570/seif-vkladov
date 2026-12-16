#pragma once
#include "ServiceStore.h"
#include "SessionLock.h"

// Один экземпляр приложения на каталог. Блокировка живёт дольше хранилища.
class LocalVault {
    SessionLock lock;
    std::unique_ptr<ServiceStore> records;
public:
    static std::filesystem::path profile(bool demo);
    explicit LocalVault(const std::filesystem::path& folder);
    ServiceStore& store() { return *records; }
};
