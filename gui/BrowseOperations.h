#pragma once

#include "BankStore.h"
#include <gtk/gtk.h>
#include <cstddef>
#include <cstdint>
#include <functional>

using namespace std;
enum class BrowseOrder {
    Original,
    Ascending,
    Descending
};

struct BrowseOptions {
    BrowseOrder order = BrowseOrder::Original;
    bool minimumEnabled = false;
    uint64_t minimumKopecks = 0;
};

bool requestBrowseOptions(GtkWindow* parent, BrowseOptions& options);
size_t browseDeposits(const BankStore& store, const BrowseOptions& options,
                      const function<void(const Deposit&)>& visit);
