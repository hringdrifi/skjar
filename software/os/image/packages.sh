#!/bin/bash
# 2. 公式のイメージに apt のパッケージを入れる → /w/packages.img
#    packages.sh <公式のイメージ.img.xz>
set -euo pipefail
. /repo/software/os/image/common.sh

# UI とアプリが使うもの、起動画面（Plymouth）、サウンドカードのドライバのビルド（DKMS。
# カーネルのヘッダは公式のイメージに入っている）、基板の確認用。
# libegl1 と libgles2 は Doom の SDL2 が画面を開くのに使う（実行中に読み込むので、依存では入らない）
PACKAGES="libevdev2 libanthy1t64 anthy-common skkdic fonts-ipafont-gothic ffmpeg
    libsdl2-2.0-0 libsdl2-mixer-2.0-0 libegl1 libgles2 freedoom
    plymouth plymouth-themes dkms device-tree-compiler evtest i2c-tools"

img=/w/packages.tmp
# 展開したものは残して使い回す（展開は遅い）
base=/w/$(basename "$1" .xz)
[ -f "$base" ] || { xz -T0 -dc "$1" > "$base.part" && mv "$base.part" "$base"; }
cp --sparse=always "$base" $img
truncate -s +2G $img
echo ', +' | sfdisk -q -N 2 $img
rs=$(sfdisk -d $img | sed -n 's/.*tmp2 : start= *\([0-9]*\),.*/\1/p')
loop=$(losetup --show -f -o $((rs * 512)) $img)
e2fsck -fp "$loop" || [ $? -le 1 ]
resize2fs "$loop" 2>&1 | tail -n 1
losetup -d "$loop"
mv $img /w/packages.building.img

mount_image /w/packages.building.img
mount_chroot
# サービスを起動させない。initramfs は最後（install.sh）に 1 回だけ作る
printf '#!/bin/sh\nexit 101\n' > $M/usr/sbin/policy-rc.d
chmod 755 $M/usr/sbin/policy-rc.d
in_image dpkg-divert --quiet --local --rename --divert /usr/sbin/update-initramfs.real --add /usr/sbin/update-initramfs
ln -s /bin/true $M/usr/sbin/update-initramfs

# 落としたパッケージは /w/apt に残して使い回す。dpkg の 1 つごとの同期も省く（最後にまとめて同期する）
mkdir -p /w/apt/partial
mount --bind /w/apt $M/var/cache/apt/archives
in_image apt-get -q update
in_image apt-get -qy -o Dpkg::Use-Pty=0 -o Dpkg::Options::=--force-unsafe-io \
    -o APT::Keep-Downloaded-Packages=true install --no-install-recommends $PACKAGES
umount $M/var/cache/apt/archives
# cloud-init は毎回の起動で約 5 秒かかる（docs/open-items.md の「起動の速さ」）。ユーザーや Wi-Fi は
# personalize.py が書くので要らない。NetworkManager が頼る netplan.io は残す
in_image apt-get -qy purge cloud-init rpi-cloud-init-mods
in_image apt-get clean
rm -rf $M/var/lib/apt/lists/* $M/boot/firmware/{user-data,meta-data,network-config}

rm $M/usr/sbin/update-initramfs $M/usr/sbin/policy-rc.d
in_image dpkg-divert --quiet --local --rename --remove /usr/sbin/update-initramfs
unmount_image
mv /w/packages.building.img /w/packages.img
echo "packages: done"
