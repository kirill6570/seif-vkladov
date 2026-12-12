#!/bin/sh
set -eu
mkdir -p /var/lib/bankvault /run/bankvault
chown 10001:10002 /var/lib/bankvault /run/bankvault
chmod 0700 /var/lib/bankvault
chmod 0750 /run/bankvault
if [ ! -e /var/lib/bankvault/server.key ]; then
    umask 077
    openssl rand -out /var/lib/bankvault/server.key 32
    chown 10001:10002 /var/lib/bankvault/server.key
    chmod 0600 /var/lib/bankvault/server.key
fi
exec gosu 10001:10002 /app/bankvault_server /var/lib/bankvault/store /var/lib/bankvault/server.key /run/bankvault/service.sock
