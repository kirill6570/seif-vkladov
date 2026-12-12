#pragma once

// Именованные команды главного меню.
enum class MenuAction {
    Exit = 0,
    CreateDatabase = 1,
    ViewDeposits = 2,
    AddDeposit = 3,
    FindDeposit = 4,
    UpdateDeposit = 5,
    DeleteDeposit = 6,
    ExportSelectedDeposits = 7,
    ViewSelectedDeposits = 8,
    SortDeposits = 9,
    CalculateInterest = 10
};

// Порядок сортировки вкладов по сумме.
enum class SortOrder {
    Ascending = 1,
    Descending = 2
};
