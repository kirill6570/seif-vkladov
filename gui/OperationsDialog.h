#pragma once
#include "BankStore.h"
#include <gtk/gtk.h>
void showSearchDialog(GtkWindow* parent, BankStore& store);
void showInterestDialog(GtkWindow* parent, BankStore& store);
