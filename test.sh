#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
unset GTK_PATH GTK_EXE_PREFIX GTK_IM_MODULE_FILE GIO_MODULE_DIR GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
export GSETTINGS_SCHEMA_DIR=/usr/share/glib-2.0/schemas
export XDG_DATA_DIRS=/usr/local/share:/usr/share
cmake -S . -B build
cmake --build build -j2
ctest --test-dir build --output-on-failure
