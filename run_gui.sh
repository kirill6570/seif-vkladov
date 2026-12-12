#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
cmake -S . -B build
cmake --build build --target bankvault_gui -j2
# VS Code Snap передаёт свои GTK-схемы; системное приложение использует системные.
unset GTK_PATH GTK_EXE_PREFIX GTK_IM_MODULE_FILE GIO_MODULE_DIR GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
export GSETTINGS_SCHEMA_DIR=/usr/share/glib-2.0/schemas
export XDG_DATA_DIRS=/usr/local/share:/usr/share
exec ./build/bankvault_gui
