#pragma once
#include "BankStore.h"
#include <gtk/gtk.h>

using namespace std;

void saveRecoveryKey(GtkWindow* parent, const filesystem::path& folder, const Key& key);
void manageOperators(GtkWindow* parent, const filesystem::path& folder, const Key& key);
bool changePassword(GtkWindow* parent, const filesystem::path& folder);
void showMaturities(GtkWindow* parent, const BankStore& store);
void showMaturities(GtkWindow* parent, const vector<Deposit>& deposits);
