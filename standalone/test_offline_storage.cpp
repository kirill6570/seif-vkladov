#include "LocalSession.h"
#include "LocalVault.h"
#include "CredentialRules.h"
#include <iostream>
#include <ctime>
#include <sys/stat.h>

namespace fs = std::filesystem;

void check(bool ok, const char* what) {
    if (!ok)
        throw std::runtime_error(what);
}

template <class Action> void rejected(Action operation) {
    try {
        operation();
    } catch (const std::exception&) {
        return;
    }
    throw std::runtime_error("Недопустимая операция не была отклонена.");
}

int main() {
    char name[] = "/tmp/offline-test-XXXXXX";
    if (!mkdtemp(name))
        return 1;
    fs::path dir(name);
    const string admin = "Сидоров Сергей Сергеевич", user = "Орлов Антон Сергеевич";
    auto a = temporaryDemoPassword(), b = temporaryDemoPassword(), c = temporaryDemoPassword();
    string backupSecret = temporaryDemoPassword(), recovery, seed, archive;
    auto number = generateAccount();
    try {
        {
            LocalVault vault(dir);
            rejected([&] {
                LocalVault duplicate(dir);
            });
            auto& db = vault.store();
            LocalSession owner(db, admin, a, true);
            owner.setupAdmin();
            owner.authenticate();
            rejected([&] {
                owner.setupAdmin();
            });
            LocalSession client(db, user, b);
            client.registerClient();
            client.authenticate();
            rejected([&] {
                client.journal();
            });
            rejected([&] {
                client.rotateKey();
            });
            rejected([&] {
                client.backup(backupSecret);
            });
            check(client.needsDatabase(), "Ожидается команда создания базы.");
            rejected([&] {
                owner.createDatabase();
            });
            check(owner.list().empty(), "Профиль без базы мешает просмотру.");
            auto pendingCopy = owner.backup(backupSecret);
            owner.restoreBackup(pendingCopy, backupSecret);
            owner.unlock(a);
            client.authenticate();
            check(client.needsDatabase(), "Состояние новой записи потеряно.");
            client.createDatabase();
            check(!client.needsDatabase() && client.list().empty(), "Новая база не пуста.");
            Deposit first{number, user, "Долгосрочный", "2026-12-14", 5000000, 1000, 12};
            check(number.size() == 20 && projectedInterest(first) == 500000, "Расчёт дохода.");
            rejected([&] {
                owner.add(first);
            });
            auto savings = first;
            savings.product = "Детская копилка";
            rejected([&] {
                client.add(savings);
            });
            savings.months = 0;
            client.add(savings);
            check(client.list().at(0).months == 0, "Срок бессрочного счёта.");
            check(projectedInterest(savings) == 41667, "Оценка дохода за месяц.");
            const auto statement = client.statement(number);
            check(statement.find("Бессрочно") != string::npos &&
                      statement.find("Дата окончания") == string::npos &&
                      statement.find("416,67") != string::npos,
                  "Выписка счёта.");
            auto legacy = first;
            legacy.product = "Накопительный";
            auto edited = decode(encode(legacy));
            edited.kopecks += 100;
            validateInput(edited, &legacy);
            rejected([&] {
                validateInput(edited);
            });
            edited.months = 5;
            rejected([&] {
                validateInput(edited, &legacy);
            });
            client.update(first);
            rejected([&] {
                client.add(first);
            });
            rejected([&] {
                client.createDatabase();
            });
            check(client.list().at(0).account == number, "Повторное создание заменило данные.");
            auto boundary = first;
            boundary.rateBasisPoints = 4000;
            client.update(boundary);
            check(client.list().at(0).rateBasisPoints == 4000, "Ставка 40% не сохранена.");
            auto aboveBoundary = first;
            aboveBoundary.rateBasisPoints = 4001;
            rejected([&] {
                client.update(aboveBoundary);
            });
            check(client.list().at(0).rateBasisPoints == 4000,
                  "Отклонённая ставка изменила запись.");
            client.update(first);
            auto wrong = first;
            wrong.rateBasisPoints = 20000;
            rejected([&] {
                client.update(wrong);
            });
            wrong = first;
            wrong.owner = "0(*8?:№%?*??:";
            rejected([&] {
                client.update(wrong);
            });
            check(client.exportMinimum(5000000) == 1 && client.selected().size() == 1, "Выборка.");
            check(owner.list().size() == 1, "Список администратора.");
            client.verify();
            client.lock();
            rejected([&] {
                client.list();
            });
            client.unlock(b);
            client.changePassword(c);
            client.authenticate();
            rejected([&] {
                client.changePassword(b);
            });
            archive = owner.backup(backupSecret);
            first.kopecks = 5500000;
            client.update(first);
            Deposit found;
            check(client.find(number, found) && found.kopecks == 5500000, "Изменение.");
            client.erase(number);
            check(client.list().empty(), "Удаление.");
            owner.restoreBackup(archive, backupSecret);
            owner.unlock(a);
            check(owner.list().at(0).kopecks == 5000000, "Восстановление копии.");
            owner.rotateKey();
            owner.unlock(a);
            check(!owner.journal().empty(), "Журнал.");
        }
        {
            LocalVault vault(dir);
            LocalSession client(vault.store(), user, c);
            client.authenticate();
            client.verify();
            check(client.list().at(0).account == number, "Повторный запуск.");
            check(client.selected().at(0).account == number, "Сохранение выборки.");
            recovery = client.createRecovery();
            seed = security::fromBase32(client.beginMfa());
            client.finishMfa(security::totp(seed, time(nullptr)));
            check(client.mfaEnabled(), "Второй фактор.");
        }
        {
            LocalVault vault(dir);
            LocalSession client(vault.store(), user, c);
            rejected([&] {
                client.authenticate();
            });
            client.authenticate(security::totp(seed, time(nullptr) + 30));
            check(client.list().size() == 1, "Повторный вход с кодом.");
            LocalSession reset(vault.store(), user, temporaryDemoPassword());
            reset.restorePassword(recovery);
            reset.authenticate();
            check(!reset.mfaEnabled() && reset.list().size() == 1, "Восстановление доступа.");
            reset.erase(number);
        }
        {
            LocalVault vault(dir);
            LocalSession owner(vault.store(), admin, a, true);
            owner.authenticate();
            check(owner.list().empty(), "Удалённый вклад появился повторно.");
        }
        fs::rename(dir / "vault.key", dir / "test.key");
        rejected([&] {
            LocalVault missing(dir);
        });
        check(!fs::exists(dir / "vault.key"), "Потерянный ключ перезаписан.");
        cout << "Автономная проверка выполнена." << endl;
    } catch (const exception& e) {
        cerr << e.what() << endl;
        fs::remove_all(dir);
        return 1;
    }
    fs::remove_all(dir);
}
