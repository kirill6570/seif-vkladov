#pragma once
#include "Auth.h"
#include <gtk/gtk.h>
#include <filesystem>

using namespace std;
bool requestLogin(GtkWindow* parent, Auth& auth, Key& key, filesystem::path& dataFolder,
                  const filesystem::path& demoScreens = {}, bool* operatorRole = nullptr,
                  const string& demoPassword = {});
