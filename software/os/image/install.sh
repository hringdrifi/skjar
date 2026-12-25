#!/bin/bash
# 3. SKJÁR のものを入れる：/w/packages.img ＋ /w/stage → /w/skjar-base.img（個人の設定はまだ入らない）
set -euo pipefail
. /repo/software/os/image/common.sh
os=/w/repo/software/os
ui=/w/repo/software/ui
[ -f /w/stage/ok ] || { echo "先に compile.sh" >&2; exit 1; }

cp --sparse=always /w/packages.img /w/base.building.img
mount_image /w/base.building.img
mount_chroot

# UI とアプリ
cp -a --no-preserve=ownership /w/stage/root/. $M/
install -D -m 755 /w/stage/doom/crispy-doom $M/usr/local/lib/skjar/doom/crispy-doom
install -D -m 755 /w/repo/software/apps/doom/skjar-doom $M/usr/local/bin/skjar-doom
install -m 755 $os/bin/skjar $M/usr/local/bin/skjar
install -D -m 755 -t $M/usr/local/lib/skjar $ui/tools/fetch_news.py $ui/tools/fetch_weather.py
# path ユニットの見張る先（UI が最初に作るまでないと、見張りが親のフォルダになる）
install -d -m 700 $M/root/.config
install -d $M/root/.config/skjar

# 起動の設定（config.txt は丸ごと差し替え、cmdline.txt は公式のものに足す）
install -m 755 /w/stage/overlays/*.dtbo $M/boot/firmware/overlays/
install -m 755 $os/config.txt $M/boot/firmware/config.txt
cmdline=$M/boot/firmware/cmdline.txt
sed -i -E '1 s/console=(serial0|ttyAMA0|ttyS0),[0-9]+ ?//g; 1 s/[[:space:]]*$//' $cmdline
sed -i '1 s/$/ video=DSI-1:480x1920-32@60 fbcon=rotate:3 quiet splash plymouth.ignore-serial-consoles logo.nologo vt.global_cursor_default=0/' $cmdline
sed -i 's/^FONTFACE=.*/FONTFACE="Terminus"/; s/^FONTSIZE=.*/FONTSIZE="16x32"/' $M/etc/default/console-setup

# systemd
sd=$M/etc/systemd/system
install -m 644 -t $sd $os/systemd/skjar-ui@.service $os/systemd/skjar-drp.service \
    $os/systemd/skjar-{news,weather}.{service,timer,path}
install -D -m 644 -t $sd/getty@tty1.service.d $os/systemd/getty@tty1.service.d/skjar-drp.conf
install -D -m 644 $os/splash/plymouth/skjar-ui-splash.conf "$sd/skjar-ui@.service.d/splash.conf"
install -D -m 644 -t $M/etc/systemd/system.conf.d $os/systemd/skjar-watchdog.conf
# ログイン画面（getty@tty1）は、最初の起動のときに systemd の既定の設定（preset）で有効になる。UI と取り合って
# UI が出なくなるので、preset のほうで止める（UI が終われば、UI のユニットが立ち上げる）
install -D -m 644 -t $M/etc/systemd/system-preset $os/systemd/system-preset/50-skjar.preset
in_image systemctl enable skjar-ui@boot.service skjar-news.timer skjar-news.path \
    skjar-weather.timer skjar-weather.path
in_image systemctl disable serial-getty@ttyS0.service

# 音：ALSA の既定のデバイスと、最初の 1 回だけのミキサーの設定、カードと DAC のドライバ
install -m 644 -t $sd $os/systemd/skjar-mixer.service
install -D -m 644 -t $M/etc/udev/rules.d $os/udev/91-skjar-mixer.rules
install -D -m 755 -t $M/usr/local/lib/skjar $os/bin/skjar-mixer-init
install -m 644 $os/asound.conf $M/etc/asound.conf
install -D -m 644 -t $M/usr/src/skjar-sound-0.1 $os/drivers/skjar-sound/{Makefile,dkms.conf,snd-soc-skjar.c}
install -D -m 644 -t $M/usr/src/skjar-tlv320aic31xx-6.18 $os/drivers/tlv320aic31xx/{Makefile,dkms.conf,tlv320aic31xx.c,tlv320aic31xx.h}
for k in $M/lib/modules/*-rpi-v8; do
    in_image dkms install --no-depmod skjar-tlv320aic31xx/6.18 -k "$(basename "$k")"
    in_image dkms install --no-depmod skjar-sound/0.1 -k "$(basename "$k")"
    in_image depmod "$(basename "$k")"
done

# 起動画面。initramfs はここで作る（CM0 の使う v8 のカーネルだけ）
install -D -m 644 -t $M/usr/share/plymouth/themes/skjar $os/splash/out/theme/skjar/*
in_image plymouth-set-default-theme skjar
# ルートの種類は、ビルド中は調べられない（パーティションのデバイスがない）ので教える。ないと、起動時の fsck が入らない
echo 'FSTYPE=ext4' > $M/etc/initramfs-tools/conf.d/skjar
# パネルのドライバも、ビルド中は見えないので教える。ないと、パネルが出るのが起動から約 15 秒後になり、Plymouth が
# 待ちきれず、ファームウェアの仮の画面（656 × 416 の横長）に合わせてしまう（起動画面の向きが違う。2026-12-25、CM0）
cat >> $M/etc/initramfs-tools/modules <<'MODULES'
i2c-bcm2835
i2c-mux-pinctrl
waveshare-panel-regulator
panel-waveshare-dsi-v2
vc4
MODULES
for k in $M/lib/modules/*-rpi-v8; do
    in_image update-initramfs -u -k "$(basename "$k")"
done

# 最初の起動の扱い（SSH のホスト鍵を作る、パーティションを広げる）が動くように、公式のイメージの値に戻す
echo uninitialized > $M/etc/machine-id
rm -f $M/etc/ssh/ssh_host_*
unmount_image
mv /w/base.building.img /w/skjar-base.img
echo "install: done"
