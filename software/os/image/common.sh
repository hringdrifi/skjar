# image/ のスクリプトが共有する関数。build.py の作ったコンテナの中で . して使う
M=/mnt/image

# mount_image <img>：ルートを $M に、起動用のパーティションを $M/boot/firmware に載せる
mount_image() {
    local boot root bs bn rs rn
    boot=$(sfdisk -d "$1" | sed -n 's/.*img1 : start= *\([0-9]*\), size= *\([0-9]*\).*/\1 \2/p')
    root=$(sfdisk -d "$1" | sed -n 's/.*img2 : start= *\([0-9]*\), size= *\([0-9]*\).*/\1 \2/p')
    read -r bs bn <<< "$boot"
    read -r rs rn <<< "$root"
    mkdir -p $M
    trap unmount_image EXIT
    mount -o "loop,offset=$((rs * 512)),sizelimit=$((rn * 512))" "$1" $M
    mount -o "loop,offset=$((bs * 512)),sizelimit=$((bn * 512))" "$1" $M/boot/firmware
}

unmount_image() {
    mountpoint -q $M || return 0
    sync
    umount -R $M
}

# mount_chroot：イメージの中でコマンドを動かせるようにする（arm64 は QEMU が動かす）
mount_chroot() {
    mount -t proc proc $M/proc
    mount -t sysfs -o ro sysfs $M/sys
    mount --bind /dev $M/dev
    mount -t devpts devpts $M/dev/pts
    mount -t tmpfs tmpfs $M/run
    mount -t tmpfs tmpfs $M/tmp
    mount --bind /etc/resolv.conf $M/etc/resolv.conf
}

in_image() {
    chroot $M /usr/bin/env -i PATH=/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin \
        HOME=/root LC_ALL=C.UTF-8 DEBIAN_FRONTEND=noninteractive "$@"
}
