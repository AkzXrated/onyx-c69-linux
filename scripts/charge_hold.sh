#!/bin/sh
# Minimal 24x7 battery charge-hold & low-battery safeguard for Onyx Boox C69HD
# (PM2250 SMBLite).
#
# Keeps USBIN active (0x1340 untouched) so wall power feeds VPH_PWR directly,
# while toggling CHGR_CHARGING_ENABLE_CMD (0x1046 bit 0) via charging_enabled:
#   - disables charging when VBAT >= HIGH_UV (default 3.95 V)
#     or (while USB online & valid reading) chg_temp >= MAX_CHG_TEMP_MC (65 C)
#     or die_temp >= MAX_DIE_TEMP_MC (75 C)
#   - re-enables charging when VBAT <= LOW_UV (default 3.75 V) and thermals OK
#   - ignores PM2250 unpowered chg_temp sentinel (~377.5 C) when USB offline
#   - shuts down cleanly after LOW_BATT_HITS consecutive polls <= SHUTDOWN_UV
#     while discharging (prevents deep-discharge cell damage)
#   - re-enables charging on clean exit/TERM/INT unless over-temp latched
#
# Logs to RAM (/tmp/charge_hold.log) to avoid eMMC wear.
# Usage: charge_hold.sh [--once]

PSY=/sys/class/power_supply/onyx-c69-charger
IIO=/sys/bus/iio/devices/iio:device0

HIGH_UV="${HIGH_UV:-3950000}"
LOW_UV="${LOW_UV:-3750000}"
SHUTDOWN_UV="${SHUTDOWN_UV:-3500000}"
LOW_BATT_HITS="${LOW_BATT_HITS:-2}"
MAX_CHG_TEMP_MC="${MAX_CHG_TEMP_MC:-65000}"
MAX_DIE_TEMP_MC="${MAX_DIE_TEMP_MC:-75000}"
INTERVAL="${INTERVAL:-60}"
LOG="${LOG:-/tmp/charge_hold.log}"
ONCE=0
low_hits=0
thermal_fault=0

[ "$1" = "--once" ] && ONCE=1

if [ ! -f "$PSY/charging_enabled" ] || [ ! -f "$PSY/voltage_now" ]; then
    echo "charge_hold: missing $PSY sysfs interface" >&2
    exit 1
fi

read_file() {
    if [ -r "$1" ]; then
        cat "$1"
    else
        echo ""
    fi
}

cleanup() {
    if [ "$ONCE" -eq 0 ] && [ "$thermal_fault" -eq 0 ] && [ -w "$PSY/charging_enabled" ]; then
        echo 1 > "$PSY/charging_enabled" 2>/dev/null || true
    fi
}
trap cleanup EXIT TERM INT

check_once() {
    vbat="$(read_file "$PSY/voltage_now")"
    online="$(read_file "$PSY/online")"
    en="$(read_file "$PSY/charging_enabled")"
    st="$(read_file "$PSY/status")"
    raw="$(read_file "$PSY/charge_status_raw")"
    vbus="$(read_file "$IIO/in_voltage_usb_in_v_div_16_input")"
    vph="$(read_file "$IIO/in_voltage_vph_pwr_input")"
    chg_t="$(read_file "$IIO/in_temp_chg_temp_input")"
    die_t="$(read_file "$IIO/in_temp_die_temp_input")"
    ts="$(date -u +%Y-%m-%dT%H:%M:%SZ 2>/dev/null || cut -d' ' -f1 /proc/uptime)"

    # PM2250 chg_temp reads ~377500 mC sentinel when USBIN is absent; only trust while online
    chg_valid=0
    if [ "$online" = "1" ] && [ -n "$chg_t" ] && [ "$chg_t" -lt 150000 ] 2>/dev/null; then
        chg_valid=1
    fi

    action="keep"
    thermal_fault=0
    if [ "$chg_valid" -eq 1 ] && [ "$chg_t" -ge "$MAX_CHG_TEMP_MC" ] 2>/dev/null; then
        thermal_fault=1
        if [ "$en" != "0" ]; then
            echo 0 > "$PSY/charging_enabled"
            en=0
            action="disable(chg_temp)"
        fi
    elif [ -n "$die_t" ] && [ "$die_t" -ge "$MAX_DIE_TEMP_MC" ] 2>/dev/null; then
        thermal_fault=1
        if [ "$en" != "0" ]; then
            echo 0 > "$PSY/charging_enabled"
            en=0
            action="disable(die_temp)"
        fi
    elif [ -n "$vbat" ] && [ "$vbat" -ge "$HIGH_UV" ] 2>/dev/null; then
        if [ "$en" != "0" ]; then
            echo 0 > "$PSY/charging_enabled"
            en=0
            action="disable(vbat_high)"
        fi
    elif [ -n "$vbat" ] && [ "$vbat" -le "$LOW_UV" ] 2>/dev/null; then
        cool_ok=1
        if [ "$chg_valid" -eq 1 ] && [ "$chg_t" -ge $((MAX_CHG_TEMP_MC - 5000)) ] 2>/dev/null; then
            cool_ok=0
        fi
        if [ "$cool_ok" -eq 1 ] && [ "$en" != "1" ]; then
            echo 1 > "$PSY/charging_enabled"
            en=1
            action="enable(vbat_low)"
        fi
    fi

    # Clean low-battery shutdown while discharging (avoid deep-discharge damage)
    if [ "$online" = "0" ] && [ -n "$vbat" ] && [ "$vbat" -le "$SHUTDOWN_UV" ] 2>/dev/null; then
        low_hits=$((low_hits + 1))
        if [ "$low_hits" -ge "$LOW_BATT_HITS" ]; then
            action="poweroff(vbat_crit_${low_hits})"
        else
            action="warn(vbat_crit_${low_hits})"
        fi
    else
        low_hits=0
    fi

    line="$ts vbat=${vbat:-?}uV vbus=${vbus:-?}uV vph=${vph:-?}uV chg_t=${chg_t:-?}mC(v=$chg_valid) die_t=${die_t:-?}mC en=${en:-?} st=${st:-?} action=$action [$raw]"
    echo "$line"
    if [ "$ONCE" -eq 0 ]; then
        echo "$line" >> "$LOG"
        if [ "$(wc -l < "$LOG" 2>/dev/null || echo 0)" -gt 240 ]; then
            tail -n 180 "$LOG" > "$LOG.tmp" && mv "$LOG.tmp" "$LOG"
        fi
    fi

    if [ "$ONCE" -eq 0 ] && [ "$online" = "0" ] && [ "$low_hits" -ge "$LOW_BATT_HITS" ]; then
        # Re-enable charging before powering off so plugging in charges cleanly
        echo 1 > "$PSY/charging_enabled" 2>/dev/null || true
        sync
        poweroff -f 2>/dev/null || poweroff
        exit 0
    fi
}

if [ "$ONCE" -eq 1 ]; then
    check_once
    exit 0
fi

echo "charge_hold: starting (high=${HIGH_UV}uV low=${LOW_UV}uV shutdown=${SHUTDOWN_UV}uV max_chg=${MAX_CHG_TEMP_MC}mC interval=${INTERVAL}s log=$LOG)"
while true; do
    check_once
    sleep "$INTERVAL"
done
