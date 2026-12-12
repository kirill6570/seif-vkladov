#pragma once
#include <string>

// These rules apply when creating credentials; legacy accounts can still sign in.
void validateNewLogin(const std::string& login);
void validateNewPassword(const std::string& password);
std::string temporaryDemoPassword();
