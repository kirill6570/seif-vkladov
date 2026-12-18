#include "CredentialRules.h"
#include "Crypto.h"
#include "SecretGuard.h"
#include <cstdint>
#include <stdexcept>

namespace {
uint32_t next(const std::string& text, size_t& index) {
    unsigned char lead = static_cast<unsigned char>(text[index++]);
    if (lead < 0x80)
        return lead;
    int tail = lead >= 0xc2 && lead <= 0xdf   ? 1
               : lead >= 0xe0 && lead <= 0xef ? 2
               : lead >= 0xf0 && lead <= 0xf4 ? 3
                                              : -1;
    if (tail < 0 || index + tail > text.size())
        throw std::runtime_error("Некорректная кодировка текста.");
    uint32_t value = lead & ((1u << (6 - tail)) - 1);
    for (int i = 0; i < tail; ++i) {
        unsigned char c = static_cast<unsigned char>(text[index++]);
        if ((c & 0xc0) != 0x80)
            throw std::runtime_error("Некорректная кодировка текста.");
        value = (value << 6) | (c & 0x3f);
    }
    if ((tail == 1 && value < 0x80) || (tail == 2 && value < 0x800) ||
        (tail == 3 && value < 0x10000) || (value >= 0xd800 && value <= 0xdfff) || value > 0x10ffff)
        throw std::runtime_error("Некорректная кодировка текста.");
    return value;
}
}

void validateNewLogin(const std::string& login) {
    const char* format =
        "Введите фамилию, имя и отчество полностью. Каждое слово — с заглавной буквы. Цифры и "
        "специальные знаки недопустимы; не смешивайте русский и латинский алфавиты.";
    const char* spaces = "Недопустимое количество пробелов. Между фамилией, именем и отчеством "
                         "нужен один пробел; в начале и конце пробелов быть не должно.";
    if (login.empty() || login.size() > 120)
        throw std::runtime_error(format);
    size_t count = 0, index = 0, wordLength = 0, words = 1;
    int script = 0;
    while (index < login.size()) {
        uint32_t c;
        try {
            c = next(login, index);
        } catch (...) {
            throw std::runtime_error(format);
        }
        ++count;
        if (c == ' ') {
            if (!wordLength || index == login.size())
                throw std::runtime_error(spaces);
            if (wordLength < 2)
                throw std::runtime_error(format);
            ++words;
            wordLength = 0;
            continue;
        }
        if (c == 0xa0 || c == 0x2007 || c == 0x202f || c == '\t' || c == '\n' || c == '\r')
            throw std::runtime_error(spaces);
        bool upper = (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x42f) || c == 0x401;
        int current = ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'))         ? 1
                      : ((c >= 0x410 && c <= 0x44f) || c == 0x401 || c == 0x451) ? 2
                                                                                 : 0;
        if (!current || (script && script != current))
            throw std::runtime_error(format);
        if ((!wordLength && !upper) || (wordLength && upper))
            throw std::runtime_error(format);
        script = current;
        ++wordLength;
        if (wordLength > 40)
            throw std::runtime_error(format);
    }
    if (words != 3 || wordLength < 2 || count > 60)
        throw std::runtime_error(format);
}

void validateNewPassword(const std::string& password) {
    const char* message =
        "Пароль должен содержать от 8 до 16 символов, включая буквы и цифры. Не используйте только "
        "пробелы или один повторяющийся символ. Переносы строк и управляющие символы недопустимы.";
    if (password.size() > 64)
        throw std::runtime_error(message);
    size_t index = 0, count = 0;
    bool different = false, visible = false, letter = false, digit = false;
    uint32_t first = 0;
    while (index < password.size()) {
        uint32_t c;
        try {
            c = next(password, index);
        } catch (...) {
            throw std::runtime_error(message);
        }
        if (c < 0x20 || (c >= 0x7f && c <= 0x9f) || c == 0x2028 || c == 0x2029)
            throw std::runtime_error(message);
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= 0x410 && c <= 0x44f) ||
            c == 0x401 || c == 0x451)
            letter = true;
        if (c >= '0' && c <= '9')
            digit = true;
        if (!count)
            first = c;
        if (c != first)
            different = true;
        if (c != ' ' && c != 0xa0)
            visible = true;
        ++count;
    }
    if (count < 8 || count > 16 || !different || !visible || !letter || !digit)
        throw std::runtime_error(message);
}

std::string temporaryDemoPassword() {
    std::string bytes = randomBytes(8);
    SecretGuard guard(bytes);
    const char* hex = "0123456789abcdef";
    std::string result;
    result.reserve(16);
    for (unsigned char c : bytes) {
        result += hex[c >> 4];
        result += hex[c & 15];
    }
    if (result.find_first_of("abcdef") == std::string::npos)
        result[0] = 'a';
    if (result.find_first_of("0123456789") == std::string::npos)
        result[1] = '7';
    return result;
}
