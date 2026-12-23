# イメージを作る道具（build.py が使う）。amd64 で動かし、CM0（arm64）向けにクロスコンパイルする。
# ライブラリは Debian trixie の arm64 版。Raspberry Pi OS（trixie）と同じ版で作るため。
FROM --platform=linux/amd64 debian:trixie-slim
RUN dpkg --add-architecture arm64 && apt-get update -qq \
 && DEBIAN_FRONTEND=noninteractive apt-get install -y -qq --no-install-recommends \
        ca-certificates git cmake make ninja-build pkgconf python3 \
        crossbuild-essential-arm64 automake autoconf libtool device-tree-compiler \
        libevdev-dev:arm64 libanthy-dev:arm64 libsdl2-dev:arm64 libsdl2-mixer-dev:arm64 \
        xz-utils zstd fdisk e2fsprogs dosfstools openssl \
 && rm -rf /var/lib/apt/lists/*
