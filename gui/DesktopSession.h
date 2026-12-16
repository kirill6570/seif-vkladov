#pragma once

#ifdef BANKVAULT_OFFLINE
#include "LocalVault.h"
#include "LocalSession.h"
using DesktopSession = LocalSession;
using DesktopSource = ServiceStore&;
#else
#include "ServiceClient.h"
using DesktopSession = ServiceClient;
using DesktopSource = const std::filesystem::path&;
#endif
