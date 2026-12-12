#!/usr/bin/env bash
set -euo pipefail

if [[ ${EUID} -ne 0 || -z ${SUDO_USER:-} ]]; then
    printf 'Запустите установку через sudo из своей учётной записи.\n' >&2
    exit 1
fi
script_dir=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
project_dir=$(dirname -- "$script_dir")
if [[ ! -x "$project_dir/build/bankvault_server" ]]; then
    printf 'Сначала соберите проект командой cmake --build build.\n' >&2
    exit 1
fi
if ! getent group bankvault-access >/dev/null; then groupadd --system bankvault-access; fi
if ! id bankvault-svc >/dev/null 2>&1; then
    useradd --system --no-create-home --shell /usr/sbin/nologin --gid bankvault-access bankvault-svc
fi
usermod -aG bankvault-access "$SUDO_USER"
install -d -m 0755 /usr/local/libexec/bankvault
install -m 0755 "$project_dir/build/bankvault_server" /usr/local/libexec/bankvault/bankvault_server
install -d -o bankvault-svc -g bankvault-access -m 0700 /var/lib/bankvault
if [[ ! -e /var/lib/bankvault/server.key ]]; then
    umask 077
    openssl rand -out /var/lib/bankvault/server.key 32
    chown bankvault-svc:bankvault-access /var/lib/bankvault/server.key
    chmod 0600 /var/lib/bankvault/server.key
fi
install -m 0644 "$script_dir/bankvault.service" /etc/systemd/system/bankvault.service
systemctl daemon-reload
systemctl enable --now bankvault.service
printf 'Сервер установлен. Для применения доступа к группе может понадобиться выйти из системы и войти снова.\n'
