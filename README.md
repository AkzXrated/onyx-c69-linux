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
| **Mainline Wi-Fi (`ath10k_snoc` + `qcom_q6v5_pas` + `rmtfs -r` + `tqftpserv` → `wlan0` UP)** | **Verified live** |
| Internal-eMMC Alpine / Nura (formerly postmarketOS) `aarch64` rootfs | Planned (after Wi-Fi, power safety & display) |
| Mainline `pm2250` charger / battery monitor (`qpnp-smblite` / `qpnp-qg-lite` not in-tree) | Needs driver/SPMI |
| **Mainline DRM/DSI (`CONFIG_DRM_MSM=y`, `v17diag` `v=20/2/20 @ 21413 kHz`, `FIFO=0x11001010`, `0` errors)** | **Verified live** |
| **🎉 E-Ink solid black-then-white fill + clean `--zero 250` (`v17diag` Boot #1)** | **Verified live** |
| **🎉 Full-screen `758×1024` crisp geometry (`F`, `64×64` square, `4 px` border, diagonal)** | **Verified live** |
| Isolate `CLKOUT=0x0e36` vs `DSI_SOFT_RESET`, vblank page flips & waveform engine ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)) | Next |

## What Is Tested vs. Still Open

**Tested live (RAM-only via `fastboot boot` on `v6.19.14`):**
- Bootloader fastboot combo (`Center` hold ≥ 10 s), TWRP 11 RAM boot, and full local stock backup.
- `dtb_shim.S` + `qcs2290-onyx-c69.dtb` boot to USB-C `g_ether` (`0525:a4a2`, `172.16.42.1`).
- `cpufreq_hw` (`0.3–2.016 GHz` with `CONFIG_QCOM_LMH=y`), eMMC `HS400` (`mmcblk0`), MicroSD controller probe (`mmc1`), buttons, `rtc0`, `watchdog0`, and thermal zones.
- Low-voltage I2C probes: `focaltech@08`, `TPS6518x@68` (`revId=0x66`, `VCOM1=0xa4`), `MXO4300@40` (`0x43402b41`).
- `ath10k_snoc` Wi-Fi bring-up (`remoteproc0` + `rmtfs -r` + `tqftpserv` → `wlan0` UP).
- Mainline DRM/DSI (`CONFIG_DRM_MSM=y`, `DPU rev 0x60050000`, `panel-onyx-c69-stub` `301×769`, `vfp=20, vbp=20, vpw=2`, `21413 kHz` ≈ `86.0 Hz`, `qcom,dsi-rgb-swap-grb`, `qcom,dsi-stock-vid-timing-regs`, `FIFO=0x11001010`, `95.6%` HS TX, `0` `dsi_err_worker`/`c69diag` errors for 60+ s, `DCS [3a 07] OK`, `TPS6518x V3P3_EN`).
- **First solid black-then-white E-Ink fill (`v17diag`, `--live 15 1`)**, clean **`--zero 15 1` & `--zero 250 1` ×2**, and **razor-sharp full-screen `758×1024` portrait geometry (`F`, `64×64` square, inset `4 px` border, diagonal)** using `mode 1`, `x = 37 + sy/4`, `y = 7 + (757 - sx)`, `byte[0]` (`v & 0xFF`) only (`byte[1]` ignored!), `01`=black, `10`=white!

**Still open (how to help):**
- **Wi-Fi completion:** `regulatory.db`, staging factory MAC from `onyxconfig/mac_address` at runtime, `wpa_supplicant`/DHCP association tests.
- **E-Ink driver completion ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)):** isolate `CLKOUT_TIMING = 0x0e36` vs `DSI_SOFT_RESET` (which woke non-responsive Boot #2), bake into clean non-diag `v17` (also fix `eink_test.c:214` `pg_pin == 1 && pg_reg == 0xfa`), replace `usleep` / in-place `fb0` writes with **DRM double-buffered vblank page flips** (to kill moving tear/ghost echo), then build 1-bit partial updates and a WBF greyscale engine + video pause mode.
- **Power management:** Mainline `pm2250` / `pm4125` battery monitoring and charging control (for safe continuous wall-power use).
- **Internal eMMC rootfs:** Designing a clean Alpine `aarch64` / Nura (formerly postmarketOS) layout on `mmcblk0` while preserving bootloader, radio, and calibration partitions.
- **Hardware revision reports:** Testing on other `C69` batches (eMMC vendor/capacity, `VCOM`, touch/FPGA IDs, `dtbo` differences).

PRs, disassembly notes, and hardware-revision reports are welcome — please never attach firmware blobs, partition dumps, serial numbers, or MAC addresses.

## Credits & References

- [Zeusx212/android_device_onyx_c69](https://github.com/Zeusx212/android_device_onyx_c69) — working TWRP 11 with atomic DRM EPDC fix
- [7sarus/android_device_onyx_c69](https://github.com/7sarus/android_device_onyx_c69) — original C69 TWRP tree & partition map
- [spavikevik/palma2pro-eos](https://github.com/spavikevik/palma2pro-eos) — Qualcomm SDE EPDC DRM reverse-engineering notes
