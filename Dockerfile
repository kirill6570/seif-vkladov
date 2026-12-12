FROM ubuntu:24.04 AS build
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends build-essential cmake pkg-config libssl-dev libgtk-3-dev ca-certificates && rm -rf /var/lib/apt/lists/*
WORKDIR /src
COPY CMakeLists.txt main.cpp ./
COPY include ./include
COPY src ./src
COPY gui ./gui
RUN cmake -S . -B build -DBUILD_TESTING=OFF && cmake --build build --target bankvault_gui bankvault_service_gui bankvault_server -j2

FROM ubuntu:24.04
ENV DEBIAN_FRONTEND=noninteractive
RUN apt-get update && apt-get install -y --no-install-recommends libgtk-3-0t64 libssl3t64 librsvg2-common fonts-dejavu-core ca-certificates openssl gosu locales language-pack-gnome-ru && locale-gen ru_RU.UTF-8 && rm -rf /var/lib/apt/lists/*
RUN groupadd --gid 10002 bankvault-access && useradd --system --uid 10001 --gid 10002 --no-create-home bankvault-svc
WORKDIR /app
COPY --from=build /src/build/bankvault_gui /app/bankvault_gui
COPY --from=build /src/build/bankvault_service_gui /app/bankvault_service_gui
COPY --from=build /src/build/bankvault_server /app/bankvault_server
COPY deploy/container-server.sh /app/container-server.sh
COPY assets /app/assets
ENV HOME=/tmp LANG=ru_RU.UTF-8 LANGUAGE=ru_RU:ru LC_ALL=ru_RU.UTF-8
ENTRYPOINT ["/app/bankvault_gui"]
