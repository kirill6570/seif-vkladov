#include "Crypto.h"
#include <openssl/evp.h>
#include <openssl/rand.h>
#include <openssl/crypto.h>
#include <memory>
#include <stdexcept>

using namespace std;

namespace {
void check(int result) {
    if (result != 1) {
        throw runtime_error("Криптографическая операция не выполнена.");
    }
}

using Context = unique_ptr<EVP_CIPHER_CTX, decltype(&EVP_CIPHER_CTX_free)>;
const unsigned char aad[] = "BANK-RECORD-V1";
} // namespace

string randomBytes(size_t n) {
    string s(n, '\0');
    check(RAND_bytes(reinterpret_cast<unsigned char*>(s.data()), static_cast<int>(n)));
    return s;
}

Key deriveKey(const string& password, const string& salt) {
    Key key{};
    check(PKCS5_PBKDF2_HMAC(password.data(), static_cast<int>(password.size()),
                            reinterpret_cast<const unsigned char*>(salt.data()),
                            static_cast<int>(salt.size()), 210000, EVP_sha256(), 32, key.data()));
    return key;
}

void clearKey(Key& key) {
    OPENSSL_cleanse(key.data(), key.size());
}

string seal(const string& plain, const Key& key) {
    string nonce = randomBytes(12), cipher(plain.size() + 16, '\0'), tag(16, '\0');
    int n = 0, total = 0;
    Context ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!ctx) {
        throw runtime_error("Нет памяти для EVP.");
    }
    check(EVP_EncryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(),
                             reinterpret_cast<const unsigned char*>(nonce.data())));
    check(EVP_EncryptUpdate(ctx.get(), nullptr, &n, aad, sizeof(aad) - 1));
    check(EVP_EncryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(cipher.data()), &n,
                            reinterpret_cast<const unsigned char*>(plain.data()),
                            static_cast<int>(plain.size())));
    total = n;
    check(EVP_EncryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(cipher.data()) + total,
                              &n));
    total += n;
    cipher.resize(total);
    check(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_GET_TAG, 16, tag.data()));
    return nonce + tag + cipher;
}

string unseal(const string& encrypted, const Key& key, size_t maxSize) {
    if (encrypted.size() < 28 || encrypted.size() > maxSize) {
        throw runtime_error("Повреждён зашифрованный блок.");
    }
    string plain(encrypted.size(), '\0');
    int n = 0, total = 0;
    Context ctx(EVP_CIPHER_CTX_new(), EVP_CIPHER_CTX_free);
    if (!ctx) {
        throw runtime_error("Нет памяти для EVP.");
    }
    check(EVP_DecryptInit_ex(ctx.get(), EVP_aes_256_gcm(), nullptr, key.data(),
                             reinterpret_cast<const unsigned char*>(encrypted.data())));
    check(EVP_DecryptUpdate(ctx.get(), nullptr, &n, aad, sizeof(aad) - 1));
    check(EVP_DecryptUpdate(ctx.get(), reinterpret_cast<unsigned char*>(plain.data()), &n,
                            reinterpret_cast<const unsigned char*>(encrypted.data() + 28),
                            static_cast<int>(encrypted.size() - 28)));
    total = n;
    string tag = encrypted.substr(12, 16);
    check(EVP_CIPHER_CTX_ctrl(ctx.get(), EVP_CTRL_GCM_SET_TAG, 16, tag.data()));
    if (EVP_DecryptFinal_ex(ctx.get(), reinterpret_cast<unsigned char*>(plain.data()) + total,
                            &n) != 1) {
        OPENSSL_cleanse(plain.data(), plain.size());
        throw runtime_error("Неверный ключ или нарушена целостность записи.");
    }
    total += n;
    plain.resize(total);
    return plain;
}
