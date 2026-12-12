#pragma once
#include "Deposit.h"
#include <gtk/gtk.h>
#include <filesystem>
#include <functional>

using namespace std;

bool requestDeposit(GtkWindow* parent, Deposit& deposit,
                    const filesystem::path& demoScreens = {}, bool editing = false,
                    const function<void(const Deposit&)>& save = {});
