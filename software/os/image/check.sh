#!/bin/bash
# できたイメージの中身を確かめる（personalize.sh から、マウントしたまま呼ばれる）。1 つでも違えば失敗
. /repo/software/os/image/common.sh
bad=0
check() {
    if eval "$2" > /dev/null 2>&1; then echo "  ok   $1"; else echo "  FAIL $1"; bad=1; fi
}
b=$M/boot/firmware
user=$(in_image getent passwd 1000 | cut -d: -f1)

check "カーネルと CM0 のデバイスツリー" "[ -s $b/kernel8.img ] && [ -s $b/bcm2710-rpi-cm0.dtb ]"
for o in $(sed -n 's/^dtoverlay=\([^,]*\).*/\1/p' $b/config.txt | tr -d '\r' | sort -u); do
    check "オーバーレイ $o" "[ -s $b/overlays/$o.dtbo ]"
done
check "設定ファイルに CR がない" "! grep -rIlq $'\r' $b/config.txt $b/cmdline.txt $M/etc/systemd/system $M/usr/local/bin/skjar $M/usr/local/bin/skjar-doom $M/usr/local/lib/skjar/skjar-mixer-init $M/etc/udev/rules.d $M/etc/systemd/system-preset $M/etc/asound.conf"
check "cmdline.txt が 1 行で、UART のコンソールがない" "[ \$(wc -l < $b/cmdline.txt) = 1 ] && ! grep -qE 'serial0|ttyS0|ttyAMA0' $b/cmdline.txt"
check "root= がこのイメージのパーティション" "grep -q \"root=PARTUUID=\$(awk '\$2 == \"/\" { sub(\"PARTUUID=\", \"\", \$1); print \$1 }' $M/etc/fstab)\" $b/cmdline.txt"
check "initramfs に起動画面、パーティションの拡張、fsck がある" "in_image lsinitramfs /boot/firmware/initramfs8 > /tmp/ir && grep -q themes/skjar/skjar.script /tmp/ir && grep -q resize_early /tmp/ir && grep -qx usr/sbin/fsck /tmp/ir"
for m in i2c-bcm2835 i2c-mux-pinctrl waveshare-panel-regulator panel-waveshare-dsi-v2 vc4; do
    check "initramfs にパネルのドライバ $m" "grep -q /$m.ko /tmp/ir"
done
for k in $M/lib/modules/*-rpi-v8; do
    check "サウンドカードのドライバ（$(basename $k)）" "in_image modinfo -k $(basename $k) snd-soc-skjar"
    for m in snd-soc-tlv320aic31xx snd-soc-ics43432 rtc-pcf8563 i2c-hid-of dwc2; do
        check "カーネルのモジュール $m" "in_image modinfo -k $(basename $k) $m"
    done
done
for f in $M/usr/local/bin/skjar-* $M/usr/local/lib/skjar/doom/crispy-doom; do
    p=${f#$M}
    head -c 4 "$f" | grep -q ELF || continue
    check "ライブラリが揃う $p" "in_image ldd $p > /tmp/ldd && ! grep -q 'not found' /tmp/ldd"
done
# SDL2 が実行中に読み込むので、上の ldd では分からない
for l in libEGL.so.1 libGLESv2.so.2; do
    check "Doom の画面のライブラリ $l" "in_image sh -c 'ldconfig -p | grep -qF $l'"
done
for a in $M/usr/local/share/skjar/apps/*.app; do
    e=$(sed -n 's/^exec=\([^ ]*\).*/\1/p' "$a" | tr -d '\r')
    check "Apps タブの $e" "in_image sh -c 'command -v $e'"
done
check "Anthy の変換ライブラリ" "ls $M/usr/lib/aarch64-linux-gnu/libanthy.so.[12]"
check "SKK の辞書、IPA ゴシック、ffmpeg" "[ -s $M/usr/share/skk/SKK-JISYO.L ] && [ -s $M/usr/share/fonts/opentype/ipafont-gothic/ipag.ttf ] && [ -x $M/usr/bin/ffmpeg ]"
check "systemd のユニットの書き方" "in_image systemd-analyze verify --man=no skjar-ui@boot.service skjar-drp.service skjar-mixer.service skjar-news.path skjar-weather.path > /tmp/v 2>&1; ! grep -E 'skjar' /tmp/v"
check "起動時に始まるユニット" "[ -L $M/etc/systemd/system/multi-user.target.wants/skjar-ui@boot.service ] && [ -L $M/etc/systemd/system/timers.target.wants/skjar-news.timer ]"
check "ログイン画面が UI と一緒に始まらない" "[ ! -L $M/etc/systemd/system/getty.target.wants/getty@tty1.service ] && grep -qx 'disable getty@.service' $M/etc/systemd/system-preset/50-skjar.preset"
check "ミキサーの初期設定" "[ -x $M/usr/local/lib/skjar/skjar-mixer-init ] && [ -x $M/usr/sbin/alsactl ] && [ ! -e $M/var/lib/skjar/mixer-set ] && in_image udevadm verify /etc/udev/rules.d/91-skjar-mixer.rules"
check "cloud-init がない" "[ ! -e $M/usr/bin/cloud-init ]"
check "最初のユーザー $user のログインとグループ" "[ $user != pi ] && grep -q '^$user:\\\$6\\\$' $M/etc/shadow && in_image id -nG $user | grep -w sudo | grep -w video | grep -w input | grep -w audio | grep -qw dialout"
check "最初の起動の質問が止まっている" "[ ! -e $M/etc/systemd/system/multi-user.target.wants/userconfig.service ]"
check "最初の起動の印と、SSH のホスト鍵がまだないこと" "grep -qx uninitialized $M/etc/machine-id && ! ls $M/etc/ssh/ssh_host_*"
check "Wi-Fi の設定は root だけが読める" "[ ! -e $M/etc/NetworkManager/system-connections/wifi.nmconnection ] || [ \$(stat -c %a:%u $M/etc/NetworkManager/system-connections/wifi.nmconnection) = 600:0 ]"
check "Wi-Fi が切られていない" "[ ! -e $M/etc/NetworkManager/system-connections/wifi.nmconnection ] || { grep -qx WirelessEnabled=true $M/var/lib/NetworkManager/NetworkManager.state && grep -q 'rfkill unblock wifi' $M/etc/systemd/system/NetworkManager.service.d/skjar-wifi.conf && [ -x $M/usr/sbin/rfkill ]; }"
check "ビルドの後始末" "[ ! -e $M/usr/sbin/policy-rc.d ] && [ ! -L $M/usr/sbin/update-initramfs ]"
[ $bad = 0 ] || { cat /tmp/v 2>/dev/null; exit 1; }
