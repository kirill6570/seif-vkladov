#include "GuiApplication.h"
#include "BankWindow.h"
#include "AccountTools.h"
#include "GuiSupport.h"
#include "LoginDialog.h"
#include "SessionLock.h"
#include "CredentialRules.h"
#include "SecretGuard.h"
#include <exception>
#include <iostream>
#include <memory>

using namespace std;

int runGraphicalApplication(int argc, char* argv[]) {
    filesystem::path data = "data";
    filesystem::path screenshots;
    if (argc == 4 && string(argv[1]) == "--demo") {
        data = argv[2];
        screenshots = argv[3];
        if (filesystem::exists(data)) {
            cerr << "Демо требует новую отдельную папку данных.\n";
            return 1;
        }
    } else if (argc != 1) {
        cerr << "Запуск: bankvault_gui или bankvault_gui --demo NEW_DATA_DIR SCREEN_DIR\n";
        return 1;
    }
    if (!gtk_init_check(nullptr, nullptr)) {
        cerr << "Графический дисплей недоступен. Запустите приложение в сеансе Ubuntu.\n";
        return 1;
    }
    gtk_window_set_default_icon_from_file("assets/bankvault.svg", nullptr);
    installAppearance();
    Key key{};
    try {
        SessionLock session(data);
        Auth auth(data / "account.bin");
        string demoPassword;
        SecretGuard demoGuard(demoPassword);
        if (!screenshots.empty()) {
            demoPassword = temporaryDemoPassword();
            auth.setup("Короткевич Кирилл Олегович", demoPassword);
        }
        bool operatorRole = false;
        if (!requestLogin(nullptr, auth, key, data, screenshots, &operatorRole, demoPassword)) {
            return 0;
        }
        unique_ptr<SessionLock> accountSession;
        if (data != filesystem::path("data") && screenshots.empty()) {
            accountSession = make_unique<SessionLock>(data);
        }
        if ((!operatorRole || filesystem::exists(data / "client.role")) && screenshots.empty() &&
            !filesystem::exists(data / "recovery.bin") &&
            confirm(nullptr,
                    "Настроить восстановление доступа? Сохраните отдельный файл ключа в надёжном "
                    "месте. Если пароль будет забыт, этот файл понадобится для его сброса.")) {
            saveRecoveryKey(nullptr, data, key);
        }
        BankWindow window(data / "deposits.bin", key, screenshots, operatorRole);
        clearKey(key);
        return window.run();
    } catch (const exception& error) {
        clearKey(key);
        notify(nullptr, error.what(), true);
        return 1;
    }
}
