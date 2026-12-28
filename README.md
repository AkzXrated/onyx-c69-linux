# Onyx Boox C69HD (`C69_M_STAR`) — Mainline Linux & E-Ink

Standalone **mainline Linux `v6.19.14`** + **Alpine Linux `3.25.1` `aarch64`** running on internal `HS400` eMMC (`boot_a` + `PARTLABEL=userdata`) for the **Onyx Boox C69HD / Star Education** (`C69_M_STAR`, Qualcomm QCS2290 / `agatti` + `pm2250`).

> **Safety Notice:**
> - No proprietary firmware blobs, partition dumps, serial numbers, MAC addresses, or Wi-Fi credentials are stored in this repository.
> - **Never switch the active A/B slot to `boot_b`:** on this device `slot-retry-count:b:0` and `slot-successful:b:no` (untested `_b` firmware). Always keep slot A active.
> - **Preserve critical partitions:** never modify `xbl_*`, `abl_*`, `tz_*`, `rpm_*`, `persist`, `onyxconfig`, `modem_a`, or `dtbo_a/b`. Keep `super` intact if you ever want to restore stock Android (`fastboot flash boot_a backup/boot_a.img`).
> - **E-Ink high-voltage safety:** HV sequencing is enforced by the kernel **`TPS6518x` HV guard driver** ([patches/onyx-c69-tps6518x.c](patches/onyx-c69-tps6518x.c), `/dev/tps6518x`): forced off at probe, exclusive single-opener, unconditional shutoff on `release()`/`SIGKILL`, `5 s` `delayed_work` max-on limit, suspend, and reboot/poweroff.

## Current Status — Standalone Mainline Linux (`v28`)

| Subsystem | Status | Notes |
| --- | --- | --- |
| **Standalone Boot (`boot_a` + `PARTLABEL=userdata`)** | **Verified live** | Cold-boots straight into **Alpine `3.25.1` `aarch64`** (`38.4 MiB` used / `8.0 GiB` free, `noatime,commit=60`, `tmpfs` `/tmp` + `/var/log`) in **~10 s** |
| **A/B Slot Safety (`qbootctl -m a`)** | **Verified live** | `current-slot:a`, **`slot-successful:a:yes`**, `slot-retry-count:a:6`; slot B untouched (`0 / no / no`) |
| **Kernel `TPS6518x` HV Shutoff Guard (`v28`)** | **Verified live** | [patches/onyx-c69-tps6518x.c](patches/onyx-c69-tps6518x.c) (`/dev/tps6518x`) owns `I2C0 0x68` + GPIOs `46/47/48/99` + `vdd1v8` refcount; verified `kill -9`, `5 s` timeout, `EBUSY`, and `blank=4` reads with **zero `-110` errors** |
| **Live-Stats E-Ink Dashboard (`v28`)** | **Verified live** | [scripts/eink_dashboard.c](scripts/eink_dashboard.c) uses `/dev/tps6518x` exclusively; auto-renders live Alpine/Wi-Fi/IP/slot/battery/temps on boot + every 5 min via `crond`, then sleeps back to `0 mW` (`l18`/`l5` disabled) |
| **E-Ink Display (`DRM`/`DSI0` + `MXO4300` + `ED060XH7`)** | **Verified live** | `758×1024` vblank double-buffered `ABGR8888`, `v=20/2/20 @ 21413 kHz`, `CLKOUT=0x0e36`, post-enable `DSI0` resync, crisp 1-bit DU UI card, checkerboards & zero-flash partial updates ([scripts/eink_ui_demo.c](scripts/eink_ui_demo.c)) |
| **Display & FPGA Idle Sleep (`v23`)** | **Verified live** | `unprepare()` powers down `MXO4300` (`GPIO 82/39/37/98=0`) + disables `pm4125_l18`, `pm4125_l5`, and `dsi0vco_clk`; cold wake → render → re-sleep verified |
| **Wi-Fi (`ath10k_snoc` / `WCN3990`)** | **Verified live** | Auto-connect on 5 GHz (`5745 MHz`, `80 MHz`, `433.3 Mbit/s` PHY, **`239.8 Mbit/s` RX / `318.6 Mbit/s` TX** TCP, `1.07 ms` ping `PS off`), signed `regulatory.db`, RO factory MAC, `power_save on`, `rmtfs -r -P` + `tqftpserv` |
| **SSH & Time** | **Verified live** | Key-only **`dropbear` SSH** (persistent ED25519 host key; legacy unauthenticated `usb_shd.c` removed), `chronyd` NTP synced to `rtc0` |
| **Power & Charge-Hold (`pm2250`)** | **Verified live** | `pm4125_adc` (`qcom,spmi-adc5` @ `0x3100`) + [patches/onyx-c69-smblite-chg.c](patches/onyx-c69-smblite-chg.c) (`0x1046` bit 0 keeping `USBIN` active) + hardened [scripts/charge_hold.sh](scripts/charge_hold.sh) (`3.95 V` / `3.75 V`, `377.5 °C` offline sentinel fix, `3.50 V` clean `poweroff`, exit trap) |
| **SoC Idle, Bus Scaling & Watchdog (`v24`/`v25`)** | **Verified live** | Unused `gpu`/`gpucc`/`adreno_smmu`/`camss`/`venus` disabled → **all 8 `state_synced=1`**, **no `INT_MAX` ICC pins**, `clk_ignore_unused`/`pd_ignore_unused` dropped, **`99.5%` `cpu-sleep-0` residency**, `/dev/watchdog0` fed (`-t 5 -T 30`), `panic=10` |
| **Direct `mainline → fastboot`** | **Verified live** | `pon@800` (`qcom,pm8998-pon`, `mode-bootloader=<0x2>`) + [scripts/rb_bl.c](scripts/rb_bl.c) drops straight into `fastboot` in ~12 s |
| **11.7 h Overnight Soak (`v25`)** | **Verified live** | `42,096 s` uptime, 0 errors, `68 MiB` used; wall-power idle **`chg_temp=49.4 °C`**, **`die_temp=34.3 °C`** (`32.9–35.1 °C` SoC); unplugged **`-19 mV` over 3.5 h** (`die_temp=33.2–33.8 °C`) |

## The Real E-Ink Signal Chain

Unlike older Qualcomm E-readers with a built-in EPDC block, the `C69_M_STAR` uses a **Lattice MachXO3-4300 FPGA** as a DSI-to-parallel E-Ink transceiver:

```text
QCS2290 DPU/DSI0 (video-mode 301x769, v=20/2/20 @ 21.4 MHz, ABGR8888 + SWAP_GRB)
   └──► Lattice MachXO3-4300 FPGA (mxo4300 @ I2C0 0x40, chipid 0x43402b41)
           └──► ED060XH7 6.0" E-Ink Carta (758x1024, byte[0] 4 px/word, MSB->LSB 6,4,2,0)
                   ▲
        TI TPS6518x PMIC (revId=0x66 @ I2C0 0x68, VCOM=-1.64 V)
```

## Recovery & Rollback

- **Software fastboot:** run `/usr/local/bin/rb_bl` (calls `SYS_reboot(RESTART2, "bootloader")`).
- **Hardware fastboot combo (verified live):** from powered off, hold **Center (`resin`)**, press **Power** until it wakes (~3 s), release **Power**, and **keep holding Center for ≥ 12 s** (avoiding the 5–9.9 s EDL `05c6:9008` window; screen stays on splash).
- **Restore stock Android:** `fastboot flash boot_a backup/boot_a.img` (Android will prompt to wipe `userdata` because it holds Alpine `ext4`).

## Still Open / Next Up

- **Optional features:** 16-level WBF greyscale, `focaltech@08` touch DT, `onyx_hall` (`GPIO 34`), `CONFIG_ZRAM`, `qpnp-qg-lite` SoC coulomb counter, and copying `backup/` to a second drive.
- **Hardware revision reports ([Issue #5](https://github.com/AkzXrated/onyx-c69-linux/issues/5)):** testing on other `C69` batches (eMMC vendor/capacity, `VCOM`, touch/FPGA IDs, `dtbo` differences).

## Documentation

| Document | Contents |
| --- | --- |
| [docs/HARDWARE.md](docs/HARDWARE.md) | Live-verified SoC, memory, eMMC, Wi-Fi, battery/PMIC, I2C, GPIO & partition layout |
| [docs/EINK_RE.md](docs/EINK_RE.md) | Complete E-Ink reverse-engineering notes (`mxo4300`, `TPS6518x`, `ED060XH7`, WBF header) |
| [docs/DISPLAY_STATUS.md](docs/DISPLAY_STATUS.md) | Historical `v6`–`v18` E-Ink bring-up journal, timing sweep & geometry verification |
| [docs/MAINLINE_PLAN.md](docs/MAINLINE_PLAN.md) | Porting roadmap, `boot_a` + `PARTLABEL=userdata` safety rules |
| [docs/PROGRESS_LOG.md](docs/PROGRESS_LOG.md) | Chronological lab journal (`2026-12-19` → standalone Alpine `v26`) |

## Credits & References

- [Zeusx212/android_device_onyx_c69](https://github.com/Zeusx212/android_device_onyx_c69) — working TWRP 11 with atomic DRM EPDC fix
- [7sarus/android_device_onyx_c69](https://github.com/7sarus/android_device_onyx_c69) — original C69 TWRP tree & partition map
- [spavikevik/palma2pro-eos](https://github.com/spavikevik/palma2pro-eos) — Qualcomm SDE EPDC DRM reverse-engineering notes
