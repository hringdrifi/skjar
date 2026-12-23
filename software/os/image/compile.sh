#!/bin/bash
# 1. UI とアプリ、Doom、オーバーレイを作り、/w/stage に入れる
set -euo pipefail

# Windows の作業コピーは CRLF なので、写して LF に直す（シェルスクリプトや systemd の設定のため）
rm -rf /w/repo && mkdir -p /w/repo/software
tar -C /repo/software --exclude='./build*' --exclude=./.deps --exclude='./apps/*/build' \
    --exclude=./os/image -cf - . | tar -C /w/repo/software -xf -
grep -rIlZ $'\r' /w/repo | xargs -0 -r sed -i 's/\r$//'
src=/w/repo/software

rm -rf /w/stage && mkdir -p /w/stage/overlays

build_software() {
    cmake -S $src -B /w/build -G Ninja -DCMAKE_BUILD_TYPE=Release \
        -DCMAKE_TOOLCHAIN_FILE=/repo/software/os/image/toolchain-arm64.cmake \
        -DFETCHCONTENT_BASE_DIR=/w/deps -DCMAKE_INSTALL_PREFIX=/usr/local
    grep -q 'ANTHY_INCLUDE_DIR:PATH=/' /w/build/CMakeCache.txt || { echo "Anthy がない" >&2; return 1; }
    cmake --build /w/build
    ctest --test-dir /w/build --output-on-failure -j8
    DESTDIR=/w/stage/root cmake --install /w/build --strip >/dev/null
}

build_doom() {
    # 取得済みのソースは残して使う（パッチは当て済みなら当て直さない）
    mkdir -p /w/doom
    ln -sfn /w/doom $src/apps/doom/build
    SKJAR_DOOM_HOST=aarch64-linux-gnu PKG_CONFIG=aarch64-linux-gnu-pkg-config sh $src/apps/doom/build.sh
    install -D -m 755 /w/doom/crispy-doom/src/crispy-doom /w/stage/doom/crispy-doom
    aarch64-linux-gnu-strip /w/stage/doom/crispy-doom
}

build_software > /w/software.log 2>&1 & software=$!
build_doom > /w/doom.log 2>&1 & doom=$!
wait $software || { tail -n 60 /w/software.log; exit 1; }
wait $doom || { tail -n 60 /w/doom.log; exit 1; }
grep 'tests passed' /w/software.log

for o in keyboard audio; do
    dtc -q -@ -I dts -O dtb -o /w/stage/overlays/skjar-$o.dtbo $src/os/overlays/skjar-$o-overlay.dts
done
touch /w/stage/ok
echo "compile: done"
