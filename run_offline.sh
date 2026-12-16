#!/usr/bin/env bash
set -eu
umask 077
cd -- "$(dirname -- "$0")"
unset GTK_PATH GTK_EXE_PREFIX GTK_IM_MODULE_FILE GIO_MODULE_DIR GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
export GSETTINGS_SCHEMA_DIR=/usr/share/glib-2.0/schemas
export XDG_DATA_DIRS=/usr/local/share:/usr/share
if [[ ! -x build-offline/bankvault_offline ]]; then
  message='Не найден исполняемый файл. Соберите проект по инструкции в папке standalone.'
  echo "$message" >&2
  if command -v zenity >/dev/null; then zenity --error --text="$message" --title="Сейф вкладов"; fi
  exit 1
fi
exec ./build-offline/bankvault_offline "$@"
