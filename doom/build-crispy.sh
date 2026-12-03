#!/bin/sh
# SKJÁR 用の Crispy Doom（ワイド画面）を Pi の上でビルドする。個人用。
#   sudo apt install -y build-essential automake autoconf libtool pkg-config python3 libsdl2-dev libsdl2-mixer-dev
#   sh build-crispy.sh      → 同じフォルダに skjar-crispy-doom ができる
# Crispy Doom のソースがなければ、同じフォルダの crispy-doom/ に git clone する（版は下の tag）。
# パネル用の 90° 回転は crispy_rotate.py が src/i_video.c に足す。
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=$here/crispy-doom
tag=crispy-doom-7.2

[ -d "$src" ] || git clone --depth 1 --branch "$tag" https://github.com/fabiangreffrath/crispy-doom "$src"
python3 "$here/crispy_rotate.py" "$src/src/i_video.c"

cd "$src"
[ -f configure ] || autoreconf -fi
# 使わないものは外す：ネット対戦（SDL2_net）、文書、フォント、アイコン、MIDI 用の FluidSynth など。
# BGM は内蔵の OPL エミュレーションで鳴るので、サウンドフォントは要らない。
[ -f Makefile ] || ./configure --disable-sdl2net --without-libsamplerate --without-libpng --without-fluidsynth \
    --disable-doc --disable-fonts --disable-icons --disable-bash-completion
make -j4
cp src/crispy-doom "$here/skjar-crispy-doom"
echo "built $here/skjar-crispy-doom"
