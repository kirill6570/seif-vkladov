#pragma once
#include <array>
#include <string>

using namespace std;
using Key = array<unsigned char, 32>;
string randomBytes(size_t n);
Key deriveKey(const string& password, const string& salt);
string seal(const string& plain, const Key& key);
string unseal(const string& encrypted, const Key& key, size_t maxSize = 2048);
void clearKey(Key& key);
