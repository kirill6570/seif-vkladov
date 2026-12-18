#pragma once
#include "DesktopSession.h"
#include <gtk/gtk.h>
#include <optional>
#include <filesystem>
std::optional<std::string> askSecret(GtkWindow* parent, const std::string& title,
                                     const std::string& explanation, bool repeat = false,
                                     bool code = false);
void authenticateWithCode(DesktopSession& client, GtkWindow* parent);
bool confirmIdentity(DesktopSession& client, GtkWindow* parent);
void showSecurityText(GtkWindow* parent, const std::string& title,
                      const std::vector<std::string>& entries);
void exportStatementPdf(const std::filesystem::path& path, const std::string& text);
