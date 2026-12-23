#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
#
# skjar-doom（SKJÁR のパネルで動かす Crispy Doom）を Pi の上でビルドして入れる。
#
#   sudo apt install -y build-essential automake autoconf libtool pkg-config python3 libsdl2-dev libsdl2-mixer-dev
#   sh build.sh                 ビルドする（build/ の下。4B で数分）
#   sudo sh build.sh install    入れる（/usr/local/bin/skjar-doom、/usr/local/lib/skjar/doom/crispy-doom、
#                               Apps タブの登録 /usr/local/share/skjar/apps/doom.app）
#
# Crispy Doom のソースはリポジトリに入れず、build/crispy-doom/ に git clone する（版は下の tag）。
# そこへ、パネル用の 90° 回転（crispy_rotate.py）と 3 画面モード（crispy_triple.py）を足す。
# software/ui の CMake には入れない：LVGL も共有コードも使わず、Crispy Doom は autotools で作るため。
set -e
here=$(cd "$(dirname "$0")" && pwd)
work=$here/build
src=$work/crispy-doom
tag=crispy-doom-7.2
engine=$src/src/crispy-doom

if [ "$1" = "install" ]; then
    if [ ! -x "$engine" ]; then
        echo "まだビルドしていない。先に sh $0" >&2
        exit 1
    fi
    install -D -m 755 "$engine" /usr/local/lib/skjar/doom/crispy-doom
    install -D -m 755 "$here/skjar-doom" /usr/local/bin/skjar-doom
    # タッチ UI の Apps タブの登録（CMake の install を走らせなくても、タブに出るように）
    install -D -m 644 "$here/doom.app" /usr/local/share/skjar/apps/doom.app
    echo "installed /usr/local/bin/skjar-doom"
    exit 0
fi

mkdir -p "$work"
[ -d "$src" ] || git clone --depth 1 --branch "$tag" https://github.com/fabiangreffrath/crispy-doom "$src"
python3 "$here/crispy_rotate.py" "$src/src/i_video.c"
python3 "$here/crispy_triple.py" "$src/src/doom"

cd "$src"
[ -f configure ] || autoreconf -fi
# 使わないものは外す：ネット対戦（SDL2_net）、文書、フォント、アイコン、MIDI 用の FluidSynth など。
# BGM は内蔵の OPL エミュレーションで鳴るので、サウンドフォントは要らない。
# SKJAR_DOOM_HOST：PC でクロスコンパイルするとき（software/os/image/）だけ、相手の機械を渡す
[ -f Makefile ] || ./configure ${SKJAR_DOOM_HOST:+--host=$SKJAR_DOOM_HOST} --disable-sdl2net --without-libsamplerate --without-libpng --without-fluidsynth \
    --disable-doc --disable-fonts --disable-icons --disable-bash-completion
make -j4
echo "built $engine"
