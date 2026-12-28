#!/bin/sh
export PATH=/bin:/sbin:/usr/bin:/usr/sbin

/bin/busybox --install -s /bin 2>/dev/null || true

mount -t proc proc /proc
mount -t sysfs sysfs /sys
mount -t devtmpfs devtmpfs /dev
mkdir -p /dev/pts /dev/shm /dev/disk/by-partlabel /newroot /sys/kernel/config /sys/kernel/debug /sys/fs/pstore /tmp /run /var/run /var/lib/tqftpserv /data/vendor/tmp/tqftpserv /etc/dropbear /mnt/modem /mnt/onyxconfig /lib/firmware/qcom/qcm2290 /lib/firmware/ath10k/WCN3990/hw1.0/qcm2290 /vendor/firmware/qcom/qcm2290 /readonly/firmware

# Check cmdline for root=PARTLABEL=<label> and switch_root if valid (safe fallback to RAM!)
ROOT_PARTLABEL="$(tr ' ' '\n' < /proc/cmdline | sed -n 's/^root=PARTLABEL=//p' | head -n 1)"
if [ -n "$ROOT_PARTLABEL" ]; then
    for i in $(seq 1 40); do
        for p in /sys/class/block/mmcblk0p*; do
            [ -f "$p/uevent" ] || continue
            pname="$(grep '^PARTNAME=' "$p/uevent" | cut -d= -f2)"
            if [ "$pname" = "$ROOT_PARTLABEL" ]; then
                ROOT_DEV="/dev/$(basename "$p")"
                break 2
            fi
        done
        sleep 0.15
    done
    if [ -n "$ROOT_DEV" ] && [ -b "$ROOT_DEV" ]; then
        if mount -t ext4 -o rw,noatime,commit=60 "$ROOT_DEV" /newroot 2>/dev/null; then
            if [ -x /newroot/sbin/init ]; then
                mount --move /proc /newroot/proc
                mount --move /sys /newroot/sys
                mount --move /dev /newroot/dev
                exec /bin/switch_root /newroot /sbin/init
            fi
            umount /newroot 2>/dev/null || true
        fi
    fi
fi

# Fallback: RAM bring-up environment (unbrickable recovery shell + SSH + charge_hold)
mount -t devpts devpts /dev/pts
mount -t configfs configfs /sys/kernel/config 2>/dev/null || true
mount -t debugfs debugfs /sys/kernel/debug 2>/dev/null || true
mount -t pstore pstore /sys/fs/pstore 2>/dev/null || true

echo "c69-mainline" > /proc/sys/kernel/hostname
ip link set lo up 2>/dev/null || true

if [ -x /bin/charge_hold.sh ] && [ -f /sys/class/power_supply/onyx-c69-charger/charging_enabled ]; then
    /bin/charge_hold.sh >/dev/null 2>&1 &
fi

if [ -w /sys/class/graphics/fb0/blank ]; then
    echo 0 > /sys/class/graphics/fb0/blank 2>/dev/null || true
    echo 4 > /sys/class/graphics/fb0/blank 2>/dev/null || true
fi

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

if [ -x /usr/sbin/dropbear ]; then
    if [ ! -f /etc/dropbear/dropbear_ed25519_host_key ] && [ -x /usr/bin/dropbearkey ]; then
        /usr/bin/dropbearkey -t ed25519 -f /etc/dropbear/dropbear_ed25519_host_key >/dev/null 2>&1 || true
    fi
    /usr/sbin/dropbear -s -p 22 -P /run/dropbear.pid >/tmp/dropbear.log 2>&1 || true
fi

(
    for i in $(seq 1 30); do
        [ -e /dev/mmcblk0 ] && break
        sleep 0.2
    done
    for p in /sys/class/block/mmcblk0p*; do
        [ -f "$p/uevent" ] || continue
        name="$(grep '^PARTNAME=' "$p/uevent" | cut -d= -f2)"
        dev="/dev/$(basename "$p")"
        [ -n "$name" ] && [ -e "$dev" ] && ln -sf "$dev" "/dev/disk/by-partlabel/$name"
    done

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

    if [ -x /bin/rmtfs ] && [ -e /dev/disk/by-partlabel/modemst1 ]; then
        /bin/rmtfs -r -P >/tmp/rmtfs.log 2>&1 &
    fi
    if [ -x /bin/tqftpserv ]; then
        /bin/tqftpserv >/tmp/tqftpserv.log 2>&1 &
    fi
    sleep 1

    if [ ! -d /sys/class/net/wlan0 ] && [ -w /sys/class/remoteproc/remoteproc0/state ]; then
        state="$(cat /sys/class/remoteproc/remoteproc0/state 2>/dev/null)"
        if [ "$state" = "running" ]; then
            echo stop > /sys/class/remoteproc/remoteproc0/state 2>/dev/null || true
            sleep 1
        fi
        echo start > /sys/class/remoteproc/remoteproc0/state 2>/dev/null || true
    fi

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

    if [ -f /etc/wpa_supplicant.conf ] && [ -d /sys/class/net/wlan0 ] && [ -x /sbin/wpa_supplicant ]; then
        /sbin/wpa_supplicant -B -i wlan0 -c /etc/wpa_supplicant.conf -P /run/wpa_supplicant.pid >/tmp/wpa.log 2>&1 || true
        udhcpc -b -i wlan0 -s /usr/share/udhcpc/default.script -p /run/udhcpc.pid >/tmp/udhcpc.log 2>&1 || true
    fi
) &

while true; do
    setup_usb0
    sleep 5
done
