#pragma once
#include "BankStore.h"
#include "BrowseOperations.h"
#include <gtk/gtk.h>
#include <filesystem>

using namespace std;

enum class WindowAction {
    CreateDatabase,
    AddDeposit,
    EditDeposit,
    DeleteDeposit,
    SearchDeposit,
    CalculateInterest,
    RefreshDeposits,
    BrowseDeposits,
    ExportDeposits,
    ViewExport,
    ViewDatabase,
    VerifyIntegrity,
    ChangePassword,
    ManageOperators,
    CreateRecoveryKey,
    ShowMaturities,
    ExitApplication
};

class BankWindow {
    GtkWidget* window = nullptr;
    GtkWidget* table = nullptr;
    GtkListStore* rows = nullptr;
    GtkWidget* status = nullptr;
    GtkWidget* count = nullptr;
    GtkWidget* createButton = nullptr;
    GtkWidget* addButton = nullptr;
    GtkWidget* editButton = nullptr;
    GtkWidget* deleteButton = nullptr;
    GtkWidget* searchButton = nullptr;
    GtkWidget* interestButton = nullptr;
    BrowseOptions browseOptions;
    bool viewingExport = false;
    BankStore store;
    BankStore exported;
    filesystem::path database;
    filesystem::path demoScreens;
    bool demoFailed = false;
    bool operatorRole = false;
    Key sessionKey{};

    void appendRow(const Deposit& deposit);
    bool selectedDeposit(Deposit& deposit);
    void updateSelectionButtons();
    void refresh();
    void dispatch(WindowAction action);
    void setStatus(const string& text);
    void runDemo();

public:
    BankWindow(const filesystem::path& file, const Key& key,
               filesystem::path screenshots = {}, bool isOperator = false);
    ~BankWindow();
    int run();
};
