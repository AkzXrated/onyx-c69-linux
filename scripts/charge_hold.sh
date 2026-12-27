#!/bin/sh
# Minimal 24x7 battery charge-hold daemon for Onyx Boox C69HD (PM2250 SMBLite).
#
# Keeps USBIN active (0x1340 untouched) so wall power feeds VPH_PWR directly,
# while toggling CHGR_CHARGING_ENABLE_CMD (0x1046 bit 0) via charging_enabled:
#   - disables charging when VBAT >= HIGH_UV (default 3.95 V)
#     or chg_temp >= MAX_CHG_TEMP_MC (default 65 C)
#   - re-enables charging when VBAT <= LOW_UV (default 3.75 V)
#     and chg_temp < MAX_CHG_TEMP_MC - 5000
#
# Logs to RAM (/tmp/charge_hold.log) to avoid eMMC wear.
# Usage: charge_hold.sh [--once]

PSY=/sys/class/power_supply/onyx-c69-charger
IIO=/sys/bus/iio/devices/iio:device0

HIGH_UV="${HIGH_UV:-3950000}"
LOW_UV="${LOW_UV:-3750000}"
MAX_CHG_TEMP_MC="${MAX_CHG_TEMP_MC:-65000}"
MAX_DIE_TEMP_MC="${MAX_DIE_TEMP_MC:-75000}"
INTERVAL="${INTERVAL:-60}"
LOG="${LOG:-/tmp/charge_hold.log}"
ONCE=0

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

check_once() {
    vbat="$(read_file "$PSY/voltage_now")"
    en="$(read_file "$PSY/charging_enabled")"
    st="$(read_file "$PSY/status")"
    raw="$(read_file "$PSY/charge_status_raw")"
    vbus="$(read_file "$IIO/in_voltage_usb_in_v_div_16_input")"
    vph="$(read_file "$IIO/in_voltage_vph_pwr_input")"
    chg_t="$(read_file "$IIO/in_temp_chg_temp_input")"
    die_t="$(read_file "$IIO/in_temp_die_temp_input")"
    ts="$(date -u +%Y-%m-%dT%H:%M:%SZ 2>/dev/null || cat /proc/uptime | cut -d' ' -f1)"

    action="keep"
    if [ -n "$chg_t" ] && [ "$chg_t" -ge "$MAX_CHG_TEMP_MC" ] 2>/dev/null; then
        if [ "$en" != "0" ]; then
            echo 0 > "$PSY/charging_enabled"
            en=0
            action="disable(chg_temp)"
        fi
    elif [ -n "$die_t" ] && [ "$die_t" -ge "$MAX_DIE_TEMP_MC" ] 2>/dev/null; then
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
        if [ -n "$chg_t" ] && [ "$chg_t" -ge $((MAX_CHG_TEMP_MC - 5000)) ] 2>/dev/null; then
            cool_ok=0
        fi
        if [ "$cool_ok" -eq 1 ] && [ "$en" != "1" ]; then
            echo 1 > "$PSY/charging_enabled"
            en=1
            action="enable(vbat_low)"
        fi
    fi

    line="$ts vbat=${vbat:-?}uV vbus=${vbus:-?}uV vph=${vph:-?}uV chg_t=${chg_t:-?}mC die_t=${die_t:-?}mC en=${en:-?} st=${st:-?} action=$action [$raw]"
    echo "$line"
    if [ "$ONCE" -eq 0 ]; then
        echo "$line" >> "$LOG"
        # Keep log bounded (~200 lines) in RAM
        if [ "$(wc -l < "$LOG" 2>/dev/null || echo 0)" -gt 240 ]; then
            tail -n 180 "$LOG" > "$LOG.tmp" && mv "$LOG.tmp" "$LOG"
        fi
    fi
}

if [ "$ONCE" -eq 1 ]; then
    check_once
    exit 0
fi

echo "charge_hold: starting (high=${HIGH_UV}uV low=${LOW_UV}uV max_chg=${MAX_CHG_TEMP_MC}mC interval=${INTERVAL}s log=$LOG)"
while true; do
    check_once
    sleep "$INTERVAL"
done
