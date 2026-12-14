#pragma once
#include <cstdint>
#include <string>
#include <vector>

using namespace std;

struct Deposit {
    string account, owner, product, opened;
    uint64_t kopecks = 0;
    uint32_t rateBasisPoints = 0, months = 0;
};

string generateAccount();
const vector<string>& bankProducts();
const vector<uint32_t>& productTerms(const string& product);
string termLabel(uint32_t months);
void validateInput(const Deposit& d, const Deposit* original = nullptr);
void validate(const Deposit& d);
string encode(const Deposit& d);
Deposit decode(const string& text);
uint64_t projectedInterest(const Deposit& d);
