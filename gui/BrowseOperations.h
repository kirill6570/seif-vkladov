#pragma once

#include "BankStore.h"
#include <gtk/gtk.h>
#include <cstddef>
#include <cstdint>
#include <functional>

using namespace std;

// Порядок влияет только на отображение, файл при этом не меняется.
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

// Возвращает false при отмене; при сбросе возвращает исходные параметры.
bool requestBrowseOptions(GtkWindow* parent, BrowseOptions& options);

// Вызывает обработчик для каждой подходящей записи и возвращает их число.
size_t browseDeposits(const BankStore& store, const BrowseOptions& options,
                      const function<void(const Deposit&)>& visit);
