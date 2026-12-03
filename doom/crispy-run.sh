#!/bin/sh
# SKJÁR のパネルで、Crispy Doom をワイド画面で動かす。個人用。UI を閉じてから動かす。
#   sudo ~/skjar-doom/crispy-run.sh ~/doom1.wad [Crispy Doom の引数...]
#
# 環境変数（なければ右の値）：
#   SKJAR_ROTATE=90   ：絵の向き。UI の --rotate と同じ。逆さまなら 270。HDMI のモニターなら 0
#   AUDIODEV          ：音を出す ALSA のデバイス（例：plughw:1,0）。なければ default
#
# 設定は、同じフォルダの crispy.cfg と crispy-extra.cfg。なければ下の内容で作る。
# 終了時に Crispy Doom が全項目を書き足すので、キーの割り当てなどはそこを書き換える
# （キーの値はスキャンコード。例：Q = 16、E = 18、W = 17、A = 30、S = 31、D = 32）。
here=$(cd "$(dirname "$0")" && pwd)
if [ $# -lt 1 ]; then
    echo "usage: $0 <IWAD> [options...]" >&2
    exit 1
fi
wad=$1
shift

if [ ! -f "$here/crispy.cfg" ]; then
    # 武器の切り替え：Q で前、E で次。タッチパネルを触っても視点が動かないよう、マウスは使わない
    cat > "$here/crispy.cfg" <<'EOF'
key_prevweapon                16
key_nextweapon                18
use_mouse                     0
EOF
fi
if [ ! -f "$here/crispy-extra.cfg" ]; then
    # ワイド：21:9（4。視野 約 121°、パネル上で幅 約 1120）。画面の比率に合わせる（1）と全幅の 4:1
    # （約 143°）になるが、端の絵が横に大きく伸びる（2026-12-03、4B とパネルで見て 4 にした）。
    # 3 は 16:9（約 106°）。高解像度（hires）は切る：CM0 には重い
    cat > "$here/crispy-extra.cfg" <<'EOF'
fullscreen                    1
aspect_ratio_correct          1
crispy_widescreen             4
crispy_hires                  0
EOF
fi
mkdir -p "$here/saves"

export SKJAR_ROTATE="${SKJAR_ROTATE:-90}"
export SDL_VIDEODRIVER=kmsdrm           # X も Wayland もなしで、画面に直接出す
export SDL_AUDIODRIVER=alsa
export SDL_TOUCH_MOUSE_EVENTS=0         # タッチをマウスの動きにしない

exec "$here/skjar-crispy-doom" -iwad "$wad" -config "$here/crispy.cfg" -extraconfig "$here/crispy-extra.cfg" \
    -savedir "$here/saves/" "$@"
