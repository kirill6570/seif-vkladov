#pragma once
#include "BankStore.h"
#include <gtk/gtk.h>

// Поиск и расчёт используют ту же базу, что открыта в главном окне.
void showSearchDialog(GtkWindow* parent, BankStore& store);
void showInterestDialog(GtkWindow* parent, BankStore& store);
