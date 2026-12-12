#!/usr/bin/env bash
set -euo pipefail
cd -- "$(dirname -- "$0")"
if [[ -z "${DISPLAY:-}" || -z "${XAUTHORITY:-}" || ! -f "$XAUTHORITY" ]]; then
    printf 'Нужен графический сеанс X11/XWayland с DISPLAY и XAUTHORITY.\n' >&2
    exit 1
fi
docker build -t bankvault:service .
docker volume create bankvault-service-data >/dev/null
docker volume create bankvault-service-run >/dev/null
if ! docker container inspect bankvault-course-server >/dev/null 2>&1; then
    docker run -d --name bankvault-course-server --restart unless-stopped --network none \
        --mount type=volume,src=bankvault-service-data,dst=/var/lib/bankvault \
        --mount type=volume,src=bankvault-service-run,dst=/run/bankvault \
        --entrypoint /bin/sh bankvault:service /app/container-server.sh >/dev/null
else
    if [[ "$(docker inspect -f '{{.State.Running}}' bankvault-course-server)" != true ]]; then
        docker start bankvault-course-server >/dev/null
    fi
    current_image=$(docker image inspect -f '{{.Id}}' bankvault:service)
    server_image=$(docker inspect -f '{{.Image}}' bankvault-course-server)
    if [[ "$current_image" != "$server_image" ]]; then
        old_server=$(docker exec bankvault-course-server sha256sum /app/bankvault_server /app/container-server.sh)
        new_server=$(docker run --rm --network none --entrypoint sha256sum bankvault:service /app/bankvault_server /app/container-server.sh)
        if [[ "$old_server" != "$new_server" ]]; then
            active_clients=$(docker ps --filter volume=bankvault-service-run --format '{{.Names}}' | sed '/^bankvault-course-server$/d')
            if [[ -n "$active_clients" ]]; then
                printf 'Доступно обновление. Закройте открытые окна приложения и запустите его снова.\n' >&2
                exit 1
            fi
            docker stop bankvault-course-server >/dev/null
            docker rm bankvault-course-server >/dev/null
            docker run -d --name bankvault-course-server --restart unless-stopped --network none \
                --mount type=volume,src=bankvault-service-data,dst=/var/lib/bankvault \
                --mount type=volume,src=bankvault-service-run,dst=/run/bankvault \
                --entrypoint /bin/sh bankvault:service /app/container-server.sh >/dev/null
        fi
    fi
fi
ready=false
for ((attempt=0; attempt<100; ++attempt)); do
    if docker exec bankvault-course-server test -S /run/bankvault/service.sock 2>/dev/null; then ready=true; break; fi
    if [[ "$(docker inspect -f '{{.State.Running}}' bankvault-course-server)" != true ]]; then break; fi
    sleep 0.1
done
if [[ "$ready" != true ]]; then
    printf 'Сервер не запустился. Проверьте docker logs bankvault-course-server.\n' >&2
    exit 1
fi
mkdir -p container-home
exec docker run --rm --init --user "$(id -u):$(id -g)" --group-add 10002 --network none \
    --env DISPLAY="$DISPLAY" --env XAUTHORITY=/tmp/host.Xauthority --env HOME=/home/bankvault \
    --mount type=bind,src=/tmp/.X11-unix,dst=/tmp/.X11-unix,readonly \
    --mount "type=bind,src=$XAUTHORITY,dst=/tmp/host.Xauthority,readonly" \
    --mount "type=bind,src=$PWD/container-home,dst=/home/bankvault" \
    --mount type=volume,src=bankvault-service-run,dst=/run/bankvault \
    --entrypoint /app/bankvault_service_gui bankvault:service /run/bankvault/service.sock
