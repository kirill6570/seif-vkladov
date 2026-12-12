#pragma once
#include <gtk/gtk.h>
#include <cstdint>
#include <filesystem>
#include <string>

using namespace std;

GtkWidget* textLabel(const string& text, const char* style = nullptr);
GtkWidget* verticalBox(int spacing = 12);
void setMargins(GtkWidget* widget, int value);
string userErrorMessage(const string& text);
void notify(GtkWindow* parent, const string& text, bool error = false);
bool confirm(GtkWindow* parent, const string& text);
uint64_t readUnsigned(GtkWidget* entry, const string& name);
uint64_t readDecimal(GtkWidget* entry, const string& name);
string money(uint64_t kopecks);
string currentStamp();
void installAppearance();
void captureWidget(GtkWidget* widget, const filesystem::path& file);

GtkWidget* themeSwitch();
