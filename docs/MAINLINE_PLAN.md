# Mainline Linux (`qcs2290` / `agatti`) Porting Plan

## Why Mainline on `C69_M_STAR`

The Onyx Boox `C69_M_STAR` runs on Qualcomm `QCS2290` / Scuba IoT (`qcm2290` / `agatti` in mainline Linux since 6.4+). Running mainline **`v7.3.11` LTS** (upgraded from `v6.19.14`, tagged `v28-6.19.14`) on this hardware provides:

- Modern **64-bit `aarch64`** userspace with ARMv8 hardware crypto (`aes`, `pmull`, `sha1`, `sha2`, `crc32`; 64 MB `sha256sum` measured at **0.64 s real / 0.12 s user**).
- Current kernel features (full cgroups v2, modern `systemd` / OpenRC support, up-to-date networking and security fixes).
- Upstream **`ath10k_snoc`** Wi-Fi (`qcom,wcn3990-wifi`) using `wlanmdsp.mbn` + `bdwlan.*` from `modem_a` via `remoteproc_mpss` + `rmtfs` + `tqftpserv`.
- Active upstream `agatti.dtsi` / `pm4125.dtsi` platform support (with `pm2250` power/input/RTC/watchdog, `qcom,spmi-adc5`, and our `SMBLite` charge-hold bypass driver).
- A realistic open-source E-Ink path via `msm` DSI (`301×769 @ 86 Hz`, `v=20/2/20`) + `mxo4300` FPGA + our crash-safe kernel `tps6518x` guard (`/dev/tps6518x`; upstream `drivers/regulator/tps65185.c` in `7.3.11` still lacks `revId 0x66` check, `V3P3`-first `UPSEQ`/`DWNSEQ` sequencing, `5 s` timeout, and crash/`SIGKILL`/shutdown shutoff).

## Two-Track Roadmap

### Track 1 — Mainline Kernel Bring-Up (Primary)
1. **Toolchain & kernel source — Done**
   - Installed `gcc-aarch64-linux-gnu` / `binutils-aarch64-linux-gnu` / `clang` / `lld` / `llvm` + `zig` (for static `aarch64-linux-musl` bring-up tools).
   - Cloned mainline Linux **`v6.19.14`**, using `arch/arm64/boot/dts/qcom/agatti.dtsi`, `pm4125.dtsi`, and `qrb2210-rb1.dts` as references.
2. **Device tree (`dts/qcs2290-onyx-c69.dts`) & ABL shim — Done**
   - Memory map & reserved regions (`cont_splash_region@5c000000`, `ramoops@5d000000`).
   - Built position-independent ARM64 **`scripts/dtb_shim.S`** to pass the stock DTB check (`ufdt_apply_overlay(dtbo_a)`) in `abl_a`, then swap `x0` to `qcs2290-onyx-c69.dtb`.
   - Disabled `&uart4` and removed `earlycon=msm_geni_serial,0x4a90000` (no bound driver even in TWRP).
   - Forced `ssusb@4e00000` (`dwc3`) to high-speed peripheral mode (`CONFIG_PHY_QCOM_QUSB2=y`, `&usb_qmpphy` disabled, **`qcom,select-utmi-as-pipe-clk;`** on `&usb` — patch `0009`, required so `QSCRATCH GENERAL_CFG` selects UTMI as PIPE clock instead of hanging `ep0out` at `DEPCMD(0)=0x401`) for USB-C `g_ether` networking (`172.16.42.1/24`).
   - Enabled `pm2250` regulators (`pm4125_l20` clamped to `2856–2960 mV`, `pm4125_l18` at `1800 mV`), `pwrkey`, `resin`, `gpio-keys`, `sdhc_1` (eMMC), `sdhc_2` (MicroSD), `i2c1`, and `i2c2`.
3. **First RAM-only boot (`fastboot boot`) — Verified live**
   - Originally booted into embedded `initramfs` with `g_ether` (`0525:a4a2`) in ~5 s and a temporary USB-only debug shell (now retired and removed in favor of key-only `dropbear` SSH).
   - Verified live on `v6.19.14`: eMMC `mmcblk0` at **`HS400 Enhanced strobe`**, `cpufreq_hw` (`0.3–2.016 GHz` via `CONFIG_QCOM_LMH=y`), MicroSD controller probe (`mmc1`, empty slot), `rtc0`, `watchdog0`, 10 thermal zones, and low-voltage I2C probes (`TPS6518x@68` `0x66`, `MXO4300@40` `0x43402b41`, `focaltech@08`).
4. **Wi-Fi (`ath10k_snoc`) & SSH hardening — Verified live (`v22`)**
   - Verified live on `v22` (`usb_shd.c` removed, **port 23 closed**): key-only `dropbear` SSH (`root`, ED25519 key, `/etc/shadow` locked `*`, `cpio -R 0:0`), `regulatory.db*` signed X.509 cert loaded, read-only `rmtfs -r -P` + `tqftpserv` (with `/vendor/firmware/qcom/qcm2290/` + RW dir symlinks baked into `scripts/initramfs_init.sh`), factory MAC applied from RO `onyxconfig/mac_address` before `up` (**match verified without logging**), `iw dev wlan0 set power_save on`, `wpa_supplicant v2.12.2` + `udhcpc`, **5 GHz 80 MHz VHT-MCS 9 (`390 Mbit/s`)** association (`0%` loss, `0.817 ms` min RTT), and **live key-only SSH directly over `wlan0`**!
5. **Power & charging safety — Charge-hold verified live (`v20`)**
   - `pm4125_adc` (`adc@3100`, `qcom,spmi-adc5`, `v19`) works out-of-the-box with zero C patches (`vref_1p25 = 1.2500 V`, `vbat_sns`, `vph_pwr`, `usb_in_v_div_16`, `chg_temp`, `die_temp`).
   - Added minimal standalone [patches/onyx-c69-smblite-chg.c](../patches/onyx-c69-smblite-chg.c) (`v20`) exposing `/sys/class/power_supply/onyx-c69-charger/charging_enabled` backed by `SMBLite` `CHGR_CHARGING_ENABLE_CMD` (`0x1046` bit 0, verified from stock `smblite_lib_chg_disable_vote_callback()`). Clearing bit 0 stops battery charging cleanly (`0x1006: 0x83 → 0x87`, `0x1007: 0x19 → 0x00`) while keeping `USBIN_CMD_IL` (`0x1340`) at `0x00` so wall power feeds `VPH_PWR` directly without cycling the cell.
   - Added [scripts/charge_hold.sh](../scripts/charge_hold.sh) (`3.95 V` disable / `3.75 V` re-enable, `65 °C` `chg_temp` cutoff, `3.50 V` clean `poweroff`, `377.5 °C` offline sentinel fix, `EXIT/TERM/INT` trap, RAM log). `IIO_VAL_INT` `temp` fix verified live and 11.7 h soak passed on `v25`.
6. **Display (Track 2 integration) — Verified live (`v28` & `7.3.11`, 3/3 fresh boots!)**
   - **Done:** `CONFIG_DRM_MSM=y` (`v=20/2/20 @ 21413 kHz`, `STATUS0=0x11001010`, `0` ongoing errors), `qcom,dsi-rgb-swap-grb`, `qcom,dsi-stock-vid-timing-regs`, `qcom,dsi-t-clk-post/pre` (`0x0e`/`0x36`), kernel post-enable `LP-11 → DSI_SOFT_RESET → HS` resync (**3/3 fresh boots** on both `v18` and `7.3.11`), tearing-free double-buffered `ABGR8888` vblank page flips ([scripts/eink_verify.c](../scripts/eink_verify.c), `4 px/word` in `byte[0]`, shift `6,4,2,0`), 1-bit DU partial updates, `MXO4300`/`l18`/`l5` idle sleep (`v23`), and crash-safe kernel `/dev/tps6518x` HV guard (`v28` / `7.3.11`).
   - **Remaining:** test removing `t_clk_post/pre`, stock video timing writes, and delayed DSI0 resync one at a time on `7.3.11`; userspace E-Ink service with local factory WBF (`/lib/firmware`, never committed) and `758×1024` compositor bridge.
7. **Target userspace: Internal eMMC (`PARTLABEL=userdata`, keeping slot A active!) — Completed**
   - **Never switch active slot to `boot_b`:** on Qualcomm A/B devices, switching the active slot switches **all** `_b` firmware partitions (`xbl_b`, `abl_b`, `tz_b`, `rpm_b`, `dtbo_b`, `modem_b`), which is untested on this unit.
   - **Done:** **Alpine `3.25.1` `aarch64`** installed on **`PARTLABEL=userdata`** (`noatime,commit=60`, `tmpfs` `/tmp` + `/var/log`), `7.3.11` LTS flashed to **`boot_a`**, cold-boot verified, and slot A marked successful via **`qbootctl -m a`** (`SLOT _a: Active=1, Successful=1, Bootable=1`). Keep **`super`**, **`modem_a`**, **`onyxconfig`**, **`persist`**, **`dtbo_a/b`**, and all **`xbl_*` / `abl_*` / `tz_*` / `rpm_*`** untouched — rollback to stock Android is `fastboot flash boot_a backup/boot_a.img`.
   - External MicroSD (`sdhci@4784000` / `mmc1`) remains optional secondary storage only.

### Track 2 — E-Ink Display Reverse Engineering (Parallel, Offline)
- `ebc_set_timing_buf_16bits_v1` / `v2` (`D[15:0]` + control bits `17..22`), `onyx_get_waveform_one_frame_segment_16bit` (`0x557c80..0x557e88` byte packing), `tps6518x` `V3P3_EN` sequence, `rgb_swap_grb`, and `mxo_power_ctrl` (`0x55e6d8`) are recovered in [docs/EINK_RE.md](EINK_RE.md) and [docs/DISPLAY_STATUS.md](DISPLAY_STATUS.md).
- **Verified:** clean solid fills, untouched zeros, geometry, and partial updates; `dsi_err_worker: status=6` isolated to the ~`240 ms` window between `DCS [3a 07]` and post-enable DSI0 resync (0 ongoing errors). Remaining: compare `/onyxconfig/waveform/waveform.wbf` vs. the built-in `ES133TT3` fallback string across other `C69` batches.

## Safety Rules
- Always verify every image in RAM with `fastboot boot` before writing to `boot_a`.
- **Never** switch the active A/B slot to `boot_b` (untested `_b` firmware partitions).
- **Never** modify `super` (until permanently retiring Android), `xbl_*`, `abl_*`, `tz_*`, `rpm_*`, `persist`, `onyxconfig`, `modem_a`, or `dtbo_a/b`.
- **High-voltage panel warning:** Never energize `TPS6518x` HV rails without a verified power-down sequence — stuck HV rails or DC bias can permanently damage the `ED060XH7` panel.
- Keep stock backups and checksums safe off-device (never commit them to git).
- Keep the battery adequately charged (wall charger recommended for long fastboot/debug sessions).
