#!/usr/bin/env bash
# Даже на носителе с noexec в домашнюю папку копируется только исполняемый файл.
set -eu
umask 077
cd -- "$(dirname -- "$0")/.."
bin=$1
if [[ $(uname -sm) != 'Linux x86_64' ]]; then
    echo 'Для этой сборки нужен Linux x86-64. Сайт доступен через файл 01.' >&2
    exit 1
fi
if [[ ! -f "$bin/bankvault_offline" ]]; then
    echo 'Не найден файл bankvault_offline. Распакуйте весь комплект вместе с папкой 05.' >&2
    exit 1
fi
unset GTK_PATH GTK_EXE_PREFIX GTK_IM_MODULE_FILE GIO_MODULE_DIR GDK_PIXBUF_MODULE_FILE GDK_PIXBUF_MODULEDIR
export XDG_CONFIG_HOME="$HOME/.local/share/seif-vkladov-demo/desktop/config"
cache="$HOME/.cache/seif-vkladov-demo"
mkdir -p "$cache"
run=$(mktemp -d "$cache/offline.XXXXXXXX")
cleanup() {
    if [[ -f "$run/app" ]]; then unlink "$run/app"; fi
    rmdir "$run"
}
trap cleanup EXIT
install -m 700 "$bin/bankvault_offline" "$run/app"
"$run/app" --demo
