#pragma once
#include "Deposit.h"
#include <string>

using namespace std;
string ask(const string& prompt);
string password();
uint64_t number(const string& prompt, uint64_t low, uint64_t high);
Deposit inputDeposit(const string& account = "");
void show(const Deposit& d);
void identity();
