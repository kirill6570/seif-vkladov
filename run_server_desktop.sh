#!/usr/bin/env bash
set -uo pipefail
cd -- "$(dirname -- "$0")"
log_dir="${XDG_CACHE_HOME:-$HOME/.cache}/bankvault"
mkdir -p "$log_dir"
if ! ./run_service_docker.sh >"$log_dir/launch.log" 2>&1; then
    zenity --error --title='Сейф вкладов' --text="Не удалось запустить приложение. Подробности: $log_dir/launch.log" --width=420 || true
    exit 1
fi
