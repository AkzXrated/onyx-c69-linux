# Onyx Boox C69HD (`C69_M_STAR`) Linux & E-Ink Reverse Engineering

Mainline Linux (`qcs2290` / `agatti`) porting, **Nura (formerly postmarketOS)** / Alpine `aarch64` bring-up, and E-Ink display reverse-engineering notes for the **Onyx Boox C69HD / Star Education** (`C69_M_STAR`, Qualcomm QCS2290 / Scuba IoT).

> **Early WIP & Safety Notice:** This repository is an early work-in-progress. All mainline kernel experiments are currently tested strictly in RAM via `fastboot boot` — **do not flash untested images to eMMC**.
> - No proprietary firmware blobs, stock partition dumps, device serial numbers, or MAC addresses are stored in this repository.
> - **Bootloader safety:** Never modify `xbl_*`, `abl_*`, `tz_*`, `rpm_*`, or `persist`. Even when installing Linux onto internal eMMC later, keep `modem_a`, `onyxconfig`, `persist`, and `dtbo_a/b` intact.
> - **E-Ink high-voltage safety:** Do **not** energize the `TPS6518x` high-voltage rails (`ENABLE`, `vcom_ctrl`, `v3p3`) without a verified power-down sequence. Stuck HV rails or sustained DC bias can permanently damage the `ED060XH7` panel.
> - **Debug shell warning:** `scripts/usb_shd.c` is an **unauthenticated USB-only bring-up debug shell** (`172.16.42.1:23`) and must **not** be used on networked or daily-driver builds.

## Key Finding: The Real E-Ink Signal Chain

Unlike older Qualcomm E-readers with a built-in EPDC block, the `C69_M_STAR` uses a **Lattice MachXO3-4300 FPGA** as a DSI-to-parallel E-Ink transceiver:

```text
QCS2290 SDE/DSI (video-mode 301x769 @ 90 Hz, 16-bit packed timing buffer)
   └──► Lattice MachXO3-4300 FPGA (mxo4300 @ I2C0 0x40, chipid 0x43402b41)
           └──► ED060XH7 6.0" E-Ink Carta (1024x758, 212 PPI)
                   ▲
        TI TPS6518x PMIC (revId=0x66 @ I2C0 0x68)
```

Because mainline Linux already has:
- `qcm2290` / `agatti` SoC support (clocks, pinctrl, SPMI, USB, SDHCI, `pm2250`)
- `drivers/gpu/drm/msm` DRM / DSI output (and standard `/dev/i2c-0` + `/dev/gpiochip1` control for `TPS6518x` while no in-tree `tps65185` regulator driver exists in `v6.19.14`)

…driving the E-Ink screen on **mainline Linux** is theoretically feasible once we recover the `mxo4300` wake/power sequence, the `301x769` 16-bit signal packing, and a userspace/kernel WBF waveform engine.

## Documentation

| Document | Contents |
| --- | --- |
| [docs/HARDWARE.md](docs/HARDWARE.md) | Live-verified SoC, memory, eMMC, Wi-Fi, battery/PMIC, I2C, GPIO & partition layout |
| [docs/EINK_RE.md](docs/EINK_RE.md) | Complete E-Ink reverse-engineering notes (`mxo4300`, `TPS6518x`, `ED060XH7`, DRM `Plane 68`, WBF header) |
| [docs/DISPLAY_STATUS.md](docs/DISPLAY_STATUS.md) | Detailed `v6`–`v17diag` E-Ink bring-up status, solid-fill milestone, test matrix, and next steps ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)) |
| [docs/MAINLINE_PLAN.md](docs/MAINLINE_PLAN.md) | Mainline `qcs2290` / `agatti` porting roadmap (RAM bring-up → internal eMMC Linux) & E-Ink RE track |
| [docs/PROGRESS_LOG.md](docs/PROGRESS_LOG.md) | Chronological lab journal and verified milestones |

## Status

| Milestone | Status |
| --- | --- |
| Bootloader unlocked (`unlocked:yes`, `secure:no`, A/B slots) | Verified |
| Hardware Fastboot combo (hold Center ≥ 10 s after power-on; screen stays on splash) | **Verified live** |
| TWRP 11 RAM-boot (`fastboot boot`, root ADB) | Verified |
| Full stock partition, DT, firmware & `kallsyms` backup (local only) | Complete |
| E-Ink hardware chain (`mxo4300` + `TPS6518x` + `ED060XH7`) mapped | Complete |
| Built-in WBF waveform (`320_R118_AFE001_ES133TT3P1_TC`) extracted locally | Complete |
| Mainline `qcs2290-onyx-c69.dts` draft & ARM64 DTB-override shim | **Complete** |
| **Mainline Linux `v6.19.14` live boot (`0525:a4a2`, root shell `usb_shd`)** | **Verified live** |
| **eMMC `HS400` (all 77 parts, `ext4`/`vfat`), `cpufreq_hw` (`0.3–2.016 GHz`), 4 buttons, `rtc0`, `watchdog0`** | **Verified live** |
| Mainline I2C probe: `focaltech@08`, `TPS6518x@68` (`0x66`), `MXO4300@40` (`0x43402b41`) | **Verified live** |
| **Mainline Wi-Fi (`ath10k_snoc`, 5 GHz `318.6/239.8 Mbit/s` TCP, factory MAC, `power_save`) & key-only `dropbear` SSH (`v23`)** | **Verified live (`port 23` closed)** |
| **Persistent Alpine Linux `3.25.1` `aarch64` on `PARTLABEL=userdata` (`v26`, RAM-booted `boot_a` untouched)** | **Verified live (OpenRC, Wi-Fi, SSH, NTP, `watchdog0`, `charge_hold`)** |
| **Mainline `pm2250` ADC5 telemetry & `SMBLite` charge-hold (`v20`, `0x1046` bit 0)** | **Verified live** |
| **Mainline SoC cleanup (`v25`: `sync_state=1`, no `INT_MAX` ICC, `pon` `reboot bootloader`, no `clk/pd_ignore_unused`)** | **Verified live** |
| **🎉 E-Ink `758×1024` vblank DRM UI card, crisp text, checkerboards & 1-bit partial updates (`v18`)** | **Verified live** |
| WBF greyscale engine, idle video pause & crash-safe HV daemon/driver ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)) | Next |

## What Is Tested vs. Still Open

**Tested live (RAM-only via `fastboot boot` on `v6.19.14`):**
- Bootloader fastboot combo (`Center` hold ≥ 10 s), TWRP 11 RAM boot, and full local stock backup.
- `dtb_shim.S` + `qcs2290-onyx-c69.dtb` boot to USB-C `g_ether` (`0525:a4a2`, `172.16.42.1`).
- `cpufreq_hw` (`0.3–2.016 GHz` with `CONFIG_QCOM_LMH=y`), eMMC `HS400` (`mmcblk0`), MicroSD controller probe (`mmc1`), buttons, `rtc0`, `watchdog0`, and thermal zones.
- Low-voltage I2C probes: `focaltech@08`, `TPS6518x@68` (`revId=0x66`, `VCOM1=0xa4`), `MXO4300@40` (`0x43402b41`).
- `ath10k_snoc` Wi-Fi bring-up (`remoteproc0` + `rmtfs -r` + `tqftpserv` → `wlan0` UP).
- Mainline DRM/DSI (`CONFIG_DRM_MSM=y`, `DPU rev 0x60050000`, `v18` `301×769`, `vfp=20, vbp=20, vpw=2 @ 21413 kHz`, `CLKOUT=0x0e36`, post-enable `LP-11 → DSI_SOFT_RESET → HS` resync in kernel, `FIFO=0x11001010`, `95.6–95.7%` HS TX, `0` ongoing errors, `DCS [3a 07] OK`, `TPS6518x V3P3_EN`).
- **3/3 fresh boots passed (`v18`)** with zero manual pokes: `--live 15` solid black→white + `--zero 15` untouched white!
- **Double-buffered DRM `ABGR8888` vblank page flips ([scripts/eink_drm_flip.c](scripts/eink_drm_flip.c)) & 1-bit DU UI/partial-update demo ([scripts/eink_ui_demo.c](scripts/eink_ui_demo.c))** — zero tearing, **sub-byte shift order `6, 4, 2, 0` proven**, **razor-sharp inverted header, crisp text, `1px/2px/4px/8px` checkerboards, and spotless zero-flash partial updates (`00/05 → 05/05`)**!

**Still open (how to help):**
- **Wi-Fi (verified live on `v22`):** `regulatory.db*`, runtime factory MAC from read-only `onyxconfig/mac_address`, `wpa_supplicant v2.12.2`, DHCP (`udhcpc`), `iw` (`power_save on`), 5 GHz **80 MHz VHT-MCS 9 (`390 Mbit/s`)**, and key-only `dropbear` SSH over Wi-Fi (`usb_shd.c` removed, port 23 closed). Auto-connect config packaging for persistent eMMC rootfs is next.
- **E-Ink polish ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)):** multi-frame WBF greyscale engine, idle video pause / safe HV power-down (`500 ms`), and wrapping `TPS6518x` safely into a minimal kernel driver or daemon.
- **Power & charging safety:** `pm4125_adc` (`qcom,spmi-adc5` @ `0x3100`) and minimal `onyx-c69-smblite-chg` (`0x1046` bit 0 charge-hold keeping `USBIN` active) are live on `v20`; [scripts/charge_hold.sh](scripts/charge_hold.sh) adds hysteresis (`3.95 V` / `3.75 V`) + thermal cutoff. Fuel-gauge SoC / long-term soak testing still open.
- **Internal eMMC rootfs:** Designing a clean Alpine `aarch64` / Nura (formerly postmarketOS) layout on `mmcblk0` while preserving bootloader, radio, and calibration partitions.
- **Hardware revision reports:** Testing on other `C69` batches (eMMC vendor/capacity, `VCOM`, touch/FPGA IDs, `dtbo` differences).

PRs, disassembly notes, and hardware-revision reports are welcome — please never attach firmware blobs, partition dumps, serial numbers, or MAC addresses.

## Credits & References

- [Zeusx212/android_device_onyx_c69](https://github.com/Zeusx212/android_device_onyx_c69) — working TWRP 11 with atomic DRM EPDC fix
- [7sarus/android_device_onyx_c69](https://github.com/7sarus/android_device_onyx_c69) — original C69 TWRP tree & partition map
- [spavikevik/palma2pro-eos](https://github.com/spavikevik/palma2pro-eos) — Qualcomm SDE EPDC DRM reverse-engineering notes
