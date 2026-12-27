#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin

/bin/busybox --install -s /bin 2>/dev/null || true

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
mkdir -p /dev/pts /dev/shm /dev/disk/by-partlabel /sys/kernel/config /sys/kernel/debug /sys/fs/pstore /tmp /run /var/run /var/lib/tqftpserv /data/vendor/tmp/tqftpserv /etc/dropbear /mnt/modem /mnt/onyxconfig /lib/firmware/qcom/qcm2290 /lib/firmware/ath10k/WCN3990/hw1.0/qcm2290 /vendor/firmware/qcom/qcm2290 /readonly/firmware
mount -t devpts devpts /dev/pts
mount -t configfs configfs /sys/kernel/config 2>/dev/null || true
mount -t debugfs debugfs /sys/kernel/debug 2>/dev/null || true
mount -t pstore pstore /sys/fs/pstore 2>/dev/null || true

echo "c69-mainline" > /proc/sys/kernel/hostname
ip link set lo up 2>/dev/null || true

# Start PM2250 SMBLite charge-hold safeguard immediately (RAM log only)
if [ -x /bin/charge_hold.sh ] && [ -f /sys/class/power_supply/onyx-c69-charger/charging_enabled ]; then
    /bin/charge_hold.sh >/dev/null 2>&1 &
fi

# Put display pipeline + MXO4300 FPGA into true idle sleep on headless boot
# (transition 0 -> 4 forces DRM fbdev helper to call panel disable/unprepare)
if [ -w /sys/class/graphics/fb0/blank ]; then
    echo 0 > /sys/class/graphics/fb0/blank 2>/dev/null || true
    echo 4 > /sys/class/graphics/fb0/blank 2>/dev/null || true
fi

# Bring up USB-C g_ether link (172.16.42.1/24) early as recovery/bring-up interface
setup_usb0() {
    if [ -d /sys/class/net/usb0 ] && ! ip addr show usb0 2>/dev/null | grep -q 172.16.42.1; then
        ip addr add 172.16.42.1/24 dev usb0 2>/dev/null || ifconfig usb0 172.16.42.1 netmask 255.255.255.0 up
        ip link set usb0 up 2>/dev/null || true
    fi
}

for i in $(seq 1 40); do
    if [ -d /sys/class/net/usb0 ]; then
        setup_usb0
        break
    fi
    sleep 0.25
done

# Start key-only Dropbear SSH (replaces unauthenticated usb_shd.c)
if [ -x /usr/sbin/dropbear ]; then
    if [ ! -f /etc/dropbear/dropbear_ed25519_host_key ] && [ -x /usr/bin/dropbearkey ]; then
        /usr/bin/dropbearkey -t ed25519 -f /etc/dropbear/dropbear_ed25519_host_key >/dev/null 2>&1 || true
    fi
    /usr/sbin/dropbear -s -p 22 -P /run/dropbear.pid >/tmp/dropbear.log 2>&1 || true
fi

# Stage eMMC partlabel symlinks, firmware, factory MAC, rmtfs (RO) & Wi-Fi in background
(
    for i in $(seq 1 30); do
        [ -e /dev/mmcblk0p24 ] && [ -e /dev/mmcblk0p76 ] && break
        sleep 0.2
    done

    for p in /sys/class/block/mmcblk0p*; do
        [ -f "$p/uevent" ] || continue
        name="$(grep '^PARTNAME=' "$p/uevent" | cut -d= -f2)"
        dev="/dev/$(basename "$p")"
        [ -n "$name" ] && [ -e "$dev" ] && ln -sf "$dev" "/dev/disk/by-partlabel/$name"
    done

    # Read factory Wi-Fi MAC strictly read-only without printing it to logs
    FACTORY_MAC=""
    if [ -e /dev/disk/by-partlabel/onyxconfig ]; then
        if mount -t ext4 -o ro /dev/disk/by-partlabel/onyxconfig /mnt/onyxconfig 2>/dev/null; then
            if [ -r /mnt/onyxconfig/mac_address ]; then
                cand="$(tr -d '\r\n ' < /mnt/onyxconfig/mac_address)"
                if echo "$cand" | grep -Eq '^[0-9a-fA-F]{2}(:[0-9a-fA-F]{2}){5}$'; then
                    FACTORY_MAC="$cand"
                fi
            fi
            umount /mnt/onyxconfig 2>/dev/null || true
        fi
    fi

    # Stage WCN3990 / MPSS firmware symlinks from read-only modem_a
    if [ -e /dev/disk/by-partlabel/modem_a ]; then
        if mount -t vfat -o ro /dev/disk/by-partlabel/modem_a /mnt/modem 2>/dev/null; then
            for f in /mnt/modem/image/modem.*; do
                [ -e "$f" ] && ln -sf "$f" /lib/firmware/qcom/qcm2290/
            done
            ln -sf /mnt/modem/image /readonly/firmware/image 2>/dev/null || true
            [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /lib/firmware/ath10k/WCN3990/hw1.0/qcm2290/wlanmdsp.mbn
            [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /lib/firmware/ath10k/WCN3990/hw1.0/wlanmdsp.mbn
            [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /lib/firmware/qcom/qcm2290/wlanmdsp.mbn
            [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /vendor/firmware/qcom/qcm2290/wlanmdsp.mbn
            [ -e /mnt/modem/image/wlanmdsp.mbn ] && ln -sf /mnt/modem/image/wlanmdsp.mbn /vendor/firmware/wlanmdsp.mbn
            [ -e /mnt/modem/image/bdwlan.bin ] && ln -sf /mnt/modem/image/bdwlan.bin /lib/firmware/ath10k/WCN3990/hw1.0/board.bin
            [ -e /mnt/modem/image/bdwlan.bin ] && ln -sf /mnt/modem/image/bdwlan.bin /lib/firmware/qcom/qcm2290/bdwlan.bin
            [ -e /mnt/modem/image/bdwlan.bin ] && ln -sf /mnt/modem/image/bdwlan.bin /vendor/firmware/qcom/qcm2290/bdwlan.bin
            [ -e /mnt/modem/image/bdwlan.bin ] && ln -sf /mnt/modem/image/bdwlan.bin /vendor/firmware/bdwlan.bin
        fi
    fi

    # Start read-only rmtfs + tqftpserv for WCN3990 / MPSS
    if [ -x /bin/rmtfs ] && [ -e /dev/disk/by-partlabel/modemst1 ]; then
        /bin/rmtfs -r -P >/tmp/rmtfs.log 2>&1 &
    fi
    if [ -x /bin/tqftpserv ]; then
        /bin/tqftpserv >/tmp/tqftpserv.log 2>&1 &
    fi
    sleep 1

    # Start/restart MPSS remoteproc if wlan0 isn't already registered
    if [ ! -d /sys/class/net/wlan0 ] && [ -w /sys/class/remoteproc/remoteproc0/state ]; then
        state="$(cat /sys/class/remoteproc/remoteproc0/state 2>/dev/null)"
        if [ "$state" = "running" ]; then
            echo stop > /sys/class/remoteproc/remoteproc0/state 2>/dev/null || true
            sleep 1
        fi
        echo start > /sys/class/remoteproc/remoteproc0/state 2>/dev/null || true
    fi

    # Wait for wlan0, apply factory MAC before bringing link up, enable power_save
    for i in $(seq 1 40); do
        if [ -d /sys/class/net/wlan0 ]; then
            ip link set wlan0 down 2>/dev/null || true
            if [ -n "$FACTORY_MAC" ]; then
                ip link set wlan0 address "$FACTORY_MAC" 2>/dev/null || true
            fi
            ip link set wlan0 up 2>/dev/null || true
            if [ -x /usr/sbin/iw ]; then
                /usr/sbin/iw dev wlan0 set power_save on 2>/dev/null || true
            fi
            break
        fi
        sleep 0.5
    done
    unset FACTORY_MAC cand

    # If a local wpa_supplicant.conf is present, associate & request DHCP automatically
    if [ -f /etc/wpa_supplicant.conf ] && [ -d /sys/class/net/wlan0 ] && [ -x /sbin/wpa_supplicant ]; then
        /sbin/wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf -P /run/wpa_supplicant.pid >/tmp/wpa.log 2>&1 || true
        udhcpc -b -i wlan0 -s /usr/share/udhcpc/default.script -p /run/udhcpc.pid >/tmp/udhcpc.log 2>&1 || true
    fi
) &

while true; do
    setup_usb0
    sleep 5
done
