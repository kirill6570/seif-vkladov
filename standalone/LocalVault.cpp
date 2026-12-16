#include "LocalVault.h"
#include "SecretGuard.h"
#include <algorithm>
#include <cstdlib>
#include <sys/stat.h>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {
fs::path privateFolder(const fs::path& folder) {
    if (!folder.is_absolute()) throw std::runtime_error("Нужен полный путь к папке данных.");
    fs::create_directories(folder);
    struct stat info{};
    if (lstat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode) || info.st_uid != geteuid())
        throw std::runtime_error("Нет доступа к личному каталогу данных.");
    fs::permissions(folder, fs::perms::owner_all);
    return folder;
}
}

fs::path LocalVault::profile(bool demo) {
    const char* home = std::getenv("HOME");
    if (!home || !*home) throw std::runtime_error("Не найден домашний каталог.");
    fs::path base = fs::path(home) / ".local/share";
    return demo ? base / "seif-vkladov-demo/desktop" : base / "seif-vkladov/desktop";
}

LocalVault::LocalVault(const fs::path& folder) : lock(privateFolder(folder)) {
    // Файл старого демонстрационного профиля можно использовать без преобразования.
    auto keyPath = folder / "vault.key";
    if (!fs::exists(keyPath) && fs::exists(folder / "server.key")) keyPath = folder / "server.key";
    if (!fs::exists(keyPath)) {
        for (const auto& entry : fs::directory_iterator(folder)) {
            const auto name = entry.path().filename();
            if (name != ".session.lock" && name != "run.lock" && name != "config")
                throw std::runtime_error("Отсутствует ключ существующего хранилища. Восстановите его из копии.");
        }
        auto fresh = randomBytes(32);
        SecretGuard clean(fresh);
        security::write(keyPath, fresh);
    }
    struct stat st{};
    if (lstat(keyPath.c_str(), &st) || !S_ISREG(st.st_mode) || st.st_uid != geteuid()
        || (st.st_mode & 0077) || st.st_size != 32)
        throw std::runtime_error("Файл ключа повреждён или у него неверные права доступа.");
    auto bytes = security::read(keyPath, 32);
    SecretGuard clean(bytes);
    if (bytes.size() != 32) throw std::runtime_error("Ошибка чтения ключа.");
    Key key{};
    std::copy(bytes.begin(), bytes.end(), key.begin());
    try { records = std::make_unique<ServiceStore>(folder / "store", key); }
    catch (...) { clearKey(key); throw; }
    clearKey(key);
}
