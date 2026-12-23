#!/bin/bash
# 4. /w/skjar-base.img に個人の設定（標準入力の JSON）を入れる → /w/skjar-cm0.img、/out/<名前>.img.zst
#    personalize.sh <出力の名前>
set -euo pipefail
. /repo/software/os/image/common.sh
img=/w/skjar-cm0.img
rm -f $img
cp --sparse=always /w/skjar-base.img $img
mount_image $img
mount_chroot
python3 /repo/software/os/image/personalize.py
bash /repo/software/os/image/check.sh
unmount_image
zstd -q -f -T0 -3 $img -o "/out/$1.img.zst"
echo "personalize: done"
