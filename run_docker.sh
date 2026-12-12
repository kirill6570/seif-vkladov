#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
if [[ -z "${DISPLAY:-}" || -z "${XAUTHORITY:-}" || ! -f "$XAUTHORITY" ]]; then
  echo 'Нужен графический сеанс X11/XWayland с установленными DISPLAY и XAUTHORITY.' >&2
  exit 1
fi
mkdir -p data bankvault-accounts container-home
docker build -t bankvault:coursework .
exec docker run --rm --init --user "$(id -u):$(id -g)" \
  --network none \
  --env DISPLAY="$DISPLAY" --env XAUTHORITY=/tmp/host.Xauthority --env HOME=/home/bankvault \
  --mount type=bind,src=/etc/localtime,dst=/etc/localtime,readonly \
  --mount type=bind,src=/tmp/.X11-unix,dst=/tmp/.X11-unix,readonly \
  --mount "type=bind,src=$XAUTHORITY,dst=/tmp/host.Xauthority,readonly" \
  --mount "type=bind,src=$PWD/data,dst=/app/data" \
  --mount "type=bind,src=$PWD/bankvault-accounts,dst=/app/bankvault-accounts" \
  --mount "type=bind,src=$PWD/container-home,dst=/home/bankvault" \
  bankvault:coursework
