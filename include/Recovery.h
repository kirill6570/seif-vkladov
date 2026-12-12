#pragma once
#include "Crypto.h"
#include <filesystem>
#include <string>
using namespace std;
// Файл восстановления выдаётся отдельно; запись в каталоге базы хранит только зашифрованный ключ.
void createRecovery(const filesystem::path& folder, const filesystem::path& destination, const Key& key);
void recoverAdmin(const filesystem::path& folder, const filesystem::path& recoveryFile, const string& newPassword);
