#!/bin/sh
# SKJÁR 用の Doom（doomgeneric ＋ doomgeneric_skjar.c）を Pi の上でビルドする。個人用。
#   sh build.sh          → 同じフォルダに skjar-doom ができる
# doomgeneric のソースがなければ、同じフォルダの doomgeneric/ に git clone する。
# 別の場所にあるなら DOOMGENERIC=<そのフォルダ> で渡す。
set -e
here=$(cd "$(dirname "$0")" && pwd)
src=${DOOMGENERIC:-$here/doomgeneric}
[ -d "$src" ] || git clone --depth 1 https://github.com/ozkl/doomgeneric "$src"

# doomgeneric の Makefile の SRC_DOOM と同じ一覧（最後の doomgeneric_xlib だけ除く）
names="dummy am_map doomdef doomstat dstrings d_event d_items d_iwad d_loop d_main d_mode d_net
f_finale f_wipe g_game hu_lib hu_stuff info i_cdmus i_endoom i_joystick i_scale i_sound i_system
i_timer memio m_argv m_bbox m_cheat m_config m_controls m_fixed m_menu m_misc m_random p_ceilng
p_doors p_enemy p_floor p_inter p_lights p_map p_maputl p_mobj p_plats p_pspr p_saveg p_setup
p_sight p_spec p_switch p_telept p_tick p_user r_bsp r_data r_draw r_main r_plane r_segs r_sky
r_things sha1 sounds statdump st_lib st_stuff s_sound tables v_video wi_stuff w_checksum w_file
w_main w_wad z_zone w_file_stdc i_input i_video doomgeneric"

# 音：doomgeneric に入っている SDL2_mixer 用の部品を足す（Makefile.sdl と同じ 3 つ）。
# SDL は音にだけ使い、画面とキーは doomgeneric_skjar.c のまま。
#   sudo apt install -y libsdl2-dev libsdl2-mixer-dev timgm6mb-soundfont
# NOSOUND=1 sh build.sh なら、音なしでビルドする（SDL は要らない）。
sound_flags=""
sound_libs=""
if [ -z "$NOSOUND" ]; then
    if ! command -v sdl2-config >/dev/null; then
        echo "sdl2-config がない。sudo apt install -y libsdl2-dev libsdl2-mixer-dev timgm6mb-soundfont" >&2
        exit 1
    fi
    names="$names mus2mid i_sdlmusic i_sdlsound"
    sound_flags="-DFEATURE_SOUND $(sdl2-config --cflags)"
    sound_libs="$(sdl2-config --libs) -lSDL2_mixer"
fi

cd "$src/doomgeneric"
files=""
for n in $names; do files="$files $n.c"; done

# -std=gnu99：新しい gcc の初期値（C23）では、Doom の boolean（false / true の enum）が通らない。
# -Wno-error=...：新しい gcc でエラーになった、古い書き方を警告に戻す。
gcc -O2 -std=gnu99 -w \
    -Wno-error=implicit-function-declaration -Wno-error=incompatible-pointer-types -Wno-error=int-conversion \
    -DNORMALUNIX -DLINUX -DSNDSERV -D_DEFAULT_SOURCE -I. $sound_flags \
    -o "$here/skjar-doom" $files "$here/doomgeneric_skjar.c" -lm $sound_libs
echo "built $here/skjar-doom"
