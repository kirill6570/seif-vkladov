#include "ServiceStore.h"
#include "Auth.h"
#include "SecurityTools.h"
#include "CredentialRules.h"
#include <filesystem>
#include <fstream>
#include <iostream>
#include <stdexcept>
#include <unistd.h>
using namespace std;
namespace fs = filesystem;

void require(bool ok, const char* message) {
    if (!ok)
        throw runtime_error(message);
}

template <class F> void rejects(F f, const char* message) {
    bool denied = false;
    try {
        f();
    } catch (const exception&) {
        denied = true;
    }
    require(denied, message);
}

int main() {
    char temp[] = "/tmp/bank-security-XXXXXX";
    if (!mkdtemp(temp))
        return 1;
    fs::path base(temp), root = base / "store";
    Key initial = deriveKey(temporaryDemoPassword(), "security-test");
    const string admin = "Сидоров Сергей Сергеевич", alice = "Иванов Иван Иванович",
                 bob = "Петров Пётр Петрович";
    string adminPass = temporaryDemoPassword(), alicePass = temporaryDemoPassword(),
           bobPass = temporaryDemoPassword(), backupPass = temporaryDemoPassword();
    try {
        const string rfcSecret = "12345678901234567890";
        require(security::totp(rfcSecret, 59, 8) == "94287082", "Нарушен вектор RFC 6238, 59.");
        require(security::totp(rfcSecret, 1111111109, 8) == "07081804",
                "Нарушен вектор RFC 6238, 1111111109.");
        require(security::totp(rfcSecret, 20000000000ULL, 8) == "65353130",
                "Нарушен вектор RFC 6238, 20000000000.");
        require(security::fromBase32(security::base32(rfcSecret)) == rfcSecret, "Нарушен Base32.");
        auto validStep = security::verifyTotp(rfcSecret, security::totp(rfcSecret, 60), -1, 60);
        require(validStep == 2, "Неверный шаг TOTP.");
        require(security::verifyTotp(rfcSecret, security::totp(rfcSecret, 60), 2, 60) == -1,
                "TOTP разрешает повтор кода.");
        require(security::verifyTotp(rfcSecret, "abcdef", -1, 60) == -1, "TOTP принял буквы.");
        Deposit d{"00000000000000000001", alice, "Срочный", "2026-01-31", 10000000, 1000, 1};
        string addId = security::hex(randomBytes(16)), backup;
        {
            ServiceStore s(root, initial);
            s.setupAdmin(admin, adminPass);
            s.registerClient(alice, alicePass);
            s.registerClient(bob, bobPass);
            auto add = [&]() {
                s.addDeposit(alice, alicePass, d);
                return vector<string>{"создан"};
            };
            require(s.executeOnce(alice, false, addId, "ADD", encode(d), add).at(0) == "создан",
                    "Ошибка операции.");
            require(s.executeOnce(alice, false, addId, "ADD", encode(d), add).at(0) == "создан",
                    "Не возвращён прежний результат.");
            require(s.clientDeposits(alice, alicePass).size() == 1, "Повторно создан вклад.");
            rejects(
                [&] {
                    s.executeOnce(alice, false, addId, "DELETE", d.account, [&] {
                        s.deleteDeposit(alice, alicePass, d.account);
                        return vector<string>{};
                    });
                },
                "ID принят с другим содержимым.");
            string failedId = security::hex(randomBytes(16));
            rejects(
                [&] {
                    s.executeOnce(alice, false, failedId, "UPDATE", "failure",
                                  [&]() -> vector<string> {
                                      auto changed = d;
                                      changed.kopecks = 1;
                                      s.updateDeposit(alice, alicePass, changed);
                                      throw runtime_error("сбой до фиксации");
                                  });
                },
                "Не сработала имитация сбоя.");
            require(s.clientDeposits(alice, alicePass)[0].kopecks == d.kopecks,
                    "Незавершённая операция изменила вклад.");
            auto statement = s.statement(alice, alicePass, false, d.account);
            require(statement.find("2026-02-28") != string::npos &&
                        statement.find("Расчётный доход") != string::npos,
                    "Неполная выписка.");
            rejects(
                [&] {
                    s.statement(bob, bobPass, false, d.account);
                },
                "Чужой клиент получил выписку.");
            require(!s.history(alice, alicePass, false).empty() &&
                        s.history(bob, bobPass, false).empty(),
                    "Нарушен доступ к истории.");
            rejects(
                [&] {
                    s.securityJournal(bob, bobPass);
                },
                "Клиент получил общий журнал.");
            string session = s.startSession(alice, alicePass, false);
            s.authorize(alice, alicePass, false, session);
            rejects(
                [&] {
                    s.authorize(bob, bobPass, false, session);
                },
                "Сеанс другого пользователя принят.");
            s.setIdleTimeoutForTests(chrono::seconds(0));
            rejects(
                [&] {
                    s.authorize(alice, alicePass, false, session);
                },
                "Сеанс не истекает.");
            s.setIdleTimeoutForTests(chrono::seconds(300));
            backup = s.createBackup(admin, adminPass, backupPass);
            require(backup.find(adminPass) == string::npos && backup.find(alice) == string::npos,
                    "Копия содержит открытые данные.");
            rejects(
                [&] {
                    s.createBackup(bob, bobPass, backupPass);
                },
                "Клиент создал общую копию.");
            s.executeOnce(admin, true, security::hex(randomBytes(16)), "ROTATE_KEY", "", [&] {
                s.rotateKey(admin, adminPass);
                return vector<string>{};
            });
            require(s.clientDeposits(alice, alicePass).at(0).kopecks == d.kopecks,
                    "Данные утрачены при смене ключа.");
            auto active = security::read(base / "store.security/active", 32);
            fs::path file =
                base / "store.versions" / active / security::hex(alice) / "deposits.bin";
            rejects(
                [&] {
                    BankStore(file, initial).each([](const Deposit&) {
                    });
                },
                "Старый ключ подходит после смены.");
            auto changed = d;
            changed.kopecks += 100;
            s.executeOnce(alice, false, security::hex(randomBytes(16)), "UPDATE", encode(changed),
                          [&] {
                              s.updateDeposit(alice, alicePass, changed);
                              return vector<string>{};
                          });
            auto restore = [&](const string& bytes, const string& secret) {
                s.executeOnce(admin, true, security::hex(randomBytes(16)), "RESTORE_BACKUP", bytes,
                              [&] {
                                  s.restoreBackup(admin, adminPass, bytes, secret);
                                  return vector<string>{};
                              });
            };
            rejects(
                [&] {
                    restore(backup, temporaryDemoPassword());
                },
                "Копия открылась с чужим паролем.");
            string damaged = backup;
            damaged.back() ^= 1;
            rejects(
                [&] {
                    restore(damaged, backupPass);
                },
                "Принята повреждённая копия.");
            require(s.clientDeposits(alice, alicePass)[0].kopecks == changed.kopecks,
                    "Ошибка восстановления изменила данные.");
            string newAdminPass = temporaryDemoPassword();
            s.changePassword(admin, adminPass, newAdminPass, true);
            adminPass = newAdminPass;
            restore(backup, backupPass);
            require(s.clientDeposits(alice, alicePass).at(0).kopecks == d.kopecks &&
                        s.authenticateAdmin(admin, adminPass),
                    "Копия не восстановлена или пароль администратора откатился.");
            string mfaSecret = security::fromBase32(s.beginMfa(admin, adminPass, true));
            string code = security::totp(mfaSecret, time(nullptr));
            rejects(
                [&] {
                    s.finishMfa(admin, adminPass, true, code);
                },
                "Включён MFA без ключа восстановления.");
            string recovery = s.createRecovery(admin, adminPass, true);
            s.finishMfa(admin, adminPass, true, code);
            require(s.mfaEnabled(admin, true), "MFA не включён.");
            s.executeOnce(admin, true, security::hex(randomBytes(16)), "ROTATE_KEY", "with-mfa",
                          [&] {
                              s.rotateKey(admin, adminPass);
                              return vector<string>{};
                          });
            require(s.mfaEnabled(admin, true), "MFA пропал при смене ключа.");
            restore(backup, backupPass);
            require(s.mfaEnabled(admin, true),
                    "Восстановление копии отключило действующий MFA администратора.");
            rejects(
                [&] {
                    s.startSession(admin, adminPass, true);
                },
                "MFA обойдён одним паролем.");
            rejects(
                [&] {
                    s.startSession(admin, adminPass, true, code);
                },
                "Повтор TOTP принят после включения.");
            string nextCode = security::totp(mfaSecret, time(nullptr) + 30);
            string mfaSession = s.startSession(admin, adminPass, true, nextCode);
            s.authorize(admin, adminPass, true, mfaSession);
            rejects(
                [&] {
                    s.startSession(admin, adminPass, true, nextCode);
                },
                "Код входа использован дважды.");
            auto mfaActive = security::read(base / "store.security/active", 32);
            require(
                security::read(base / "store.versions" / mfaActive / "admin.mfa").find(mfaSecret) ==
                    string::npos,
                "Секрет MFA записан открыто.");
            for (int i = 0; i < 5; ++i)
                rejects(
                    [&] {
                        s.startSession(admin, adminPass, true, "abcdef");
                    },
                    "Принят некорректный код MFA.");
            bool blocked = false;
            try {
                s.startSession(admin, adminPass, true, "123456");
            } catch (const exception& e) {
                blocked = string(e.what()).find("5 минут") != string::npos;
            }
            require(blocked, "Перебор кодов MFA не блокируется на пять минут.");
            adminPass = temporaryDemoPassword();
            s.restorePassword(admin, adminPass, recovery, true);
            require(!s.mfaEnabled(admin, true),
                    "Восстановление не сбросило потерянный второй фактор.");
        }
        {
            ServiceStore restarted(root, initial);
            require(restarted.clientDeposits(alice, alicePass).at(0).account == d.account,
                    "После перезапуска выбран неверный ключ или поколение.");
            auto replay = restarted.executeOnce(
                alice, false, addId, "ADD", encode(d), [&]() -> vector<string> {
                    throw runtime_error("повторное выполнение после перезапуска");
                });
            require(replay.at(0) == "создан", "Идемпотентность потеряна при перезапуске.");
            require(restarted.history(alice, alicePass, false).size() >= 2,
                    "История изменений не сохранена.");
        }
        {
            fs::path authFile = base / "history/account.bin";
            Auth auth(authFile);
            string first = temporaryDemoPassword(), second = temporaryDemoPassword();
            auth.setup(alice, first);
            auth.changePassword(alice, first, second);
            rejects(
                [&] {
                    auth.changePassword(alice, second, first);
                },
                "Повторно принят старый пароль.");
            rejects(
                [&] {
                    auth.changePassword(alice, second, second);
                },
                "Принят текущий пароль.");
            string history = security::read(authFile.string() + ".history");
            require(history.find(first) == string::npos && history.find(second) == string::npos,
                    "История содержит открытые пароли.");
            Auth restarted(authFile);
            rejects(
                [&] {
                    restarted.changePassword(alice, second, first);
                },
                "История паролей потеряна после перезапуска.");
        }
        {
            auto attemptsRoot = base / "limit-store";
            {
                ServiceStore limit(attemptsRoot, initial);
                limit.setupAdmin(admin, adminPass);
                limit.registerClient(alice, alicePass);
                for (int i = 0; i < 5; ++i)
                    require(!limit.authenticate(alice, "wrong"), "Принят неправильный пароль.");
            }
            {
                ServiceStore limit(attemptsRoot, initial);
                rejects(
                    [&] {
                        limit.authenticate(alice, alicePass);
                    },
                    "Перезапуск обошёл блокировку входа.");
            }
            auto values = security::unpack(
                unseal(security::read(attemptsRoot / ".attempts.bin"), initial, security::maxBlob));
            for (auto& value : values) {
                auto fields = security::unpack(value);
                fields[2] = to_string(time(nullptr) - 301);
                value = security::pack(fields);
            }
            security::write(attemptsRoot / ".attempts.bin", seal(security::pack(values), initial));
            {
                ServiceStore limit(attemptsRoot, initial);
                require(limit.authenticate(alice, alicePass),
                        "Блокировка не снялась после пяти минут.");
            }
        }
        fs::path log = base / "store.security/audit.bin";
        string original = security::read(log), corrupt = original;
        corrupt[corrupt.size() / 2] ^= 1;
        security::write(log, corrupt);
        rejects(
            [&] {
                ServiceStore damaged(root, initial);
            },
            "Подмена журнала не обнаружена.");
        security::write(log, original);
        auto records = security::unpack(original);
        records.pop_back();
        security::write(log, security::pack(records));
        rejects(
            [&] {
                ServiceStore truncated(root, initial);
            },
            "Удаление хвоста журнала не обнаружено.");
        fs::remove_all(base);
        clearKey(initial);
        cout << "Журнал, история, копии, восстановление, смена ключа, идемпотентность, сеансы, "
                "TOTP и выписки: успешно.\n";
        return 0;
    } catch (const exception& e) {
        cerr << e.what() << '\n';
        fs::remove_all(base);
        clearKey(initial);
        return 1;
    }
}
