#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin

/bin/busybox --install -s /bin 2>/dev/null || true

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
mkdir -p /dev/pts /dev/shm /sys/kernel/config /sys/kernel/debug /sys/fs/pstore /tmp /mnt/modem /lib/firmware/qcom/qcm2290 /lib/firmware/ath10k/WCN3990/hw1.0/qcm2290
mount -t devpts devpts /dev/pts
mount -t configfs configfs /sys/kernel/config 2>/dev/null || true
mount -t debugfs debugfs /sys/kernel/debug 2>/dev/null || true
mount -t pstore pstore /sys/fs/pstore 2>/dev/null || true

echo "c69-mainline" > /proc/sys/kernel/hostname

# Stage WCN3990 / MPSS firmware symlinks from read-only modem_a (mmcblk0p24)
# Wait briefly for eMMC partition nodes
for i in $(seq 1 20); do
    [ -e /dev/mmcblk0p24 ] && break
    sleep 0.2
done
if [ -e /dev/mmcblk0p24 ]; then
    if mount -t vfat -o ro /dev/mmcblk0p24 /mnt/modem 2>/dev/null; then
        for f in /mnt/modem/image/modem.*; do
            [ -e "$f" ] && ln -sf "$f" /lib/firmware/qcom/qcm2290/
        done
        [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /lib/firmware/ath10k/WCN3990/hw1.0/qcm2290/wlanmdsp.mbn
        [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /lib/firmware/ath10k/WCN3990/hw1.0/wlanmdsp.mbn
        [ -e /mnt/modem/image/bdwlan.bin ] && ln -sf /mnt/modem/image/bdwlan.bin /lib/firmware/ath10k/WCN3990/hw1.0/board.bin
    fi
fi

# Bring up USB-C g_ether link (172.16.42.1/24)
for i in $(seq 1 40); do
    if [ -d /sys/class/net/usb0 ]; then
        ip addr add 172.16.42.1/24 dev usb0 2>/dev/null || ifconfig usb0 172.16.42.1 netmask 255.255.255.0 up
        ip link set usb0 up 2>/dev/null || true
        break
    fi
    sleep 0.25
done

# Start root TCP shell listener on USB link (172.16.42.1:23)
/bin/usb_shd &

while true; do
    if [ -d /sys/class/net/usb0 ] && ! ip addr show usb0 2>/dev/null | grep -q 172.16.42.1; then
        ip addr add 172.16.42.1/24 dev usb0 2>/dev/null || ifconfig usb0 172.16.42.1 netmask 255.255.255.0 up
        ip link set usb0 up 2>/dev/null || true
    fi
    sleep 5
done
