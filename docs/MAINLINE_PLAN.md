# Mainline Linux (`qcs2290` / `agatti`) Porting Plan

## Why Mainline on `C69_M_STAR`

The Onyx Boox `C69_M_STAR` runs on Qualcomm `QCS2290` / Scuba IoT (`qcm2290` / `agatti` in mainline Linux since 6.4+). Running mainline **`v6.19.14`** on this hardware provides:

- Modern **64-bit `aarch64`** userspace with ARMv8 hardware crypto (`aes`, `pmull`, `sha1`, `sha2`, `crc32`; 64 MB `sha256sum` measured at **0.64 s real / 0.12 s user**).
- Current kernel features (full cgroups v2, modern `systemd` / OpenRC support, up-to-date networking and security fixes).
- Upstream **`ath10k_snoc`** Wi-Fi (`qcom,wcn3990-wifi`) using `wlanmdsp.mbn` + `bdwlan.*` from `modem_a` via `remoteproc_mpss` + `rmtfs` + `tqftpserv`.
- Active upstream `agatti.dtsi` / `pm4125.dtsi` platform support (with `pm2250` power/input/RTC/watchdog; charging control still needs investigation).
- A realistic open-source E-Ink path via `msm` DSI (`301×769 @ 90 Hz`) + `mxo4300` FPGA + a minimal custom `tps65185` regulator driver or userspace `/dev/i2c-0` controller (since `drivers/regulator/tps65185.c` is **not** in mainline `v6.19.14`).

## Two-Track Roadmap

### Track 1 — Mainline Kernel Bring-Up (Primary)
1. **Toolchain & kernel source — Done**
   - Installed `gcc-aarch64-linux-gnu` / `binutils-aarch64-linux-gnu` / `clang` / `lld` / `llvm` + `zig` (for static `aarch64-linux-musl` bring-up tools).
   - Cloned mainline Linux **`v6.19.14`**, using `arch/arm64/boot/dts/qcom/agatti.dtsi`, `pm4125.dtsi`, and `qrb2210-rb1.dts` as references.
2. **Device tree (`dts/qcs2290-onyx-c69.dts`) & ABL shim — Done**
   - Memory map & reserved regions (`cont_splash_region@5c000000`, `ramoops@5d000000`).
   - Built position-independent ARM64 **`scripts/dtb_shim.S`** to pass the stock DTB check (`ufdt_apply_overlay(dtbo_a)`) in `abl_a`, then swap `x0` to `qcs2290-onyx-c69.dtb`.
   - Disabled `&uart4` and removed `earlycon=msm_geni_serial,0x4a90000` (no bound driver even in TWRP).
   - Forced `ssusb@4e00000` (`dwc3`) to high-speed peripheral mode (`CONFIG_PHY_QCOM_QUSB2=y`, `&usb_qmpphy` disabled) for USB-C `g_ether` networking (`172.16.42.1/24`).
   - Enabled `pm2250` regulators (`pm4125_l20` clamped to `2856–2960 mV`, `pm4125_l18` at `1800 mV`), `pwrkey`, `resin`, `gpio-keys`, `sdhc_1` (eMMC), `sdhc_2` (MicroSD), `i2c1`, and `i2c2`.
3. **First RAM-only boot (`fastboot boot`) — Verified live**
   - Boots straight into embedded `initramfs` with `g_ether` (`0525:a4a2`) in ~5 s and debug shell `scripts/usb_shd.c` (unauthenticated USB-only bring-up tool — **never** use on networked builds).
   - Verified live on `v6.19.14`: eMMC `mmcblk0` at **`HS400 Enhanced strobe`**, `cpufreq_hw` (`0.3–2.016 GHz` via `CONFIG_QCOM_LMH=y`), MicroSD controller probe (`mmc1`, empty slot), `rtc0`, `watchdog0`, 10 thermal zones, and low-voltage I2C probes (`TPS6518x@68` `0x66`, `MXO4300@40` `0x43402b41`, `focaltech@08`).
4. **Wi-Fi (`ath10k_snoc`) — Bring-up verified, association next**
   - Verified live: `remoteproc_mpss` (`qcom/qcm2290/modem.mdt`) + read-only `rmtfs -r` + `tqftpserv` + `ath10k_snoc` loads `wlanmdsp.mbn` + `bdwlan.bin` from `modem_a` and registers `wlan0` (`UP_RC=0`).
   - Next: stage `regulatory.db`, set factory MAC from `onyxconfig/mac_address` at runtime (never commit to git), and test `wpa_supplicant` + DHCP association.
5. **Power & charging safety — Open**
   - `qpnp-smblite` and `qpnp-qg-lite` are **not** in-tree in mainline `v6.19.14` (`/sys/class/power_supply` is empty).
   - Investigate `pm2250` SPMI charger/VADC monitoring and charge-disable control before running unattended on continuous wall power.
6. **Display (Track 2 integration) — In progress (`v16`, `99.39%` HS TX working)**
   - **Done:** `CONFIG_DRM_MSM=y` (`301×769 @ 90 Hz`), `qcom,dsi-rgb-swap-grb`, `qcom,dsi-stock-vid-timing-regs` (`99.39%` HS TX on both lanes), `DCS [3a 07] OK`, and `TPS6518x V3P3_EN (0x20)` eliminating vertical-line HV artifacts.
   - **Open ([Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)):** `2026-12-25` tests disproved "`CTRL` byte alone" and exposed `v16` boot-to-boot/state sensitivity (Boot `20:26` darkened even at all-zero `fb0`, while Boots `20:07` and `20:36` stayed clean with `DSI0_CTRL=0x133`) — focus on resolving `status=6` (`DLN0_ERR_CONTENTION_LP0` + `FIFO` bits `18`/`22`) and stock `phy-timings`/video pause parity before more pattern tweaks, then wrap into a minimal `tps65185` driver + waveform engine.
7. **Target userspace: Internal eMMC (`mmcblk0`) — Planned (after Wi-Fi, power safety & display)**
   - Keep **RAM-only `fastboot boot` testing mandatory** until Wi-Fi, power safety, and display are verified.
   - Install **Alpine `aarch64`** / **Nura (formerly postmarketOS)** directly onto internal eMMC (`mmcblk0`, repurposing Android OS space such as `userdata` / `super` once validated) for fast `HS400` latency and clean single-OS operation.
   - **Mandatory preserve list:** keep **`modem_a`**, **`onyxconfig`**, **`persist`**, **`dtbo_a/b`**, and all **`xbl_*` / `abl_*` / `tz_*` / `rpm_*`** bootloader partitions untouched.
   - External MicroSD (`sdhci@4784000` / `mmc1`) remains available as optional secondary storage (e.g., backups/logs), not the primary rootfs target.

### Track 2 — E-Ink Display Reverse Engineering (Parallel, Offline)
- `ebc_set_timing_buf_16bits_v1` / `v2` (`D[15:0]` + control bits `17..22`), `onyx_get_waveform_one_frame_segment_16bit` (`0x557c80..0x557e88` byte packing), `tps6518x` `V3P3_EN` sequence, `rgb_swap_grb`, and `mxo_power_ctrl` (`0x55e6d8`) are recovered in [docs/EINK_RE.md](EINK_RE.md) and [docs/DISPLAY_STATUS.md](DISPLAY_STATUS.md).
- Remaining: verify clean solid fills on `v16` (`mode 1` vs `mode 4`), diagnose `status=6`, and check `/onyxconfig/waveform/waveform.wbf` vs. the built-in `ES133TT3` fallback string across other `C69` batches.

## Safety Rules
- Always verify every image in RAM with `fastboot boot` before ever writing to `boot_b` or internal eMMC.
- **Never** modify `xbl_*`, `abl_*`, `tz_*`, `rpm_*`, `persist`, `onyxconfig`, `modem_a`, or `dtbo_a/b`.
- **High-voltage panel warning:** Never energize `TPS6518x` HV rails without a verified power-down sequence — stuck HV rails or DC bias can permanently damage the `ED060XH7` panel.
- Keep stock backups and checksums safe off-device (never commit them to git).
- Keep the battery adequately charged (wall charger recommended for long fastboot/debug sessions).
