# Progress Log — Onyx Boox `C69_M_STAR` Linux Port

## 2026-12-19 — Session 1: Hardware Audit, Fastboot, TWRP Backup & E-Ink Breakthrough

- Verified `C69_M_STAR` CPU/crypto on stock Android 11 (ADB):
  - Verified ARMv8 HW crypto (`aes pmull sha1 sha2 crc32`); 64 MB `sha256sum` ran in **0.64 s real / 0.12 s user**.
- Verified `C69_M_STAR` bootloader via `fastboot getvar all`:
  - `unlocked:yes`, `secure:no`, `variant:QCS EMMC`, `product:bengal`, `current-slot:a`, `96 MiB` boot/recovery slots, `24 MiB` dtbo slots.
- RAM-booted `Zeusx212`'s TWRP 11 (`fastboot boot recovery.img`) — root ADB up in 13 s, zero flash writes.
- Created verified local backups (`.gitignore`d):
  - `boot_a.img`, `boot_b.img` (identical SHA-256; kernel & DTB match `Zeusx212` prebuilts byte-for-byte)
  - `dtbo_a.img`, `dtbo_b.img`, `vbmeta_a/b.img`, `vbmeta_system_a/b.img`, `persist.img`, `onyxconfig.img`
  - `/sys/firmware/fdt` (decompiled to `live_fdt.dts`, 15,569 lines)
  - `/vendor/firmware`, `/vendor/lib/modules` (`qca_cld3_wlan.ko`), `modem_a` WLAN blobs (`wlanmdsp.mbn`, `bdwlan.*`)
  - `/proc/kallsyms` (229 `ebc_`/`mxo_`/`onyx_epdc`/`sepdc_`/`tps6518x` symbols)
  - Decompressed stock ARM64 `Image` (33 MB)
- **Major E-Ink RE breakthrough:**
  - Discovered **Lattice MachXO3-4300 FPGA** (`mxo4300` @ I2C0 `0x40`, chipid `0x43402b41`, NVCM fw `mxo4300-0x1681988`) acting as DSI→parallel E-Ink transceiver!
  - Confirmed `TPS6518x` `revId=0x66` @ I2C0 `0x68`, `ED060XH7` panel (`1024×758`, `301×769×4` 16-bit timing buffer, `LINE_TIME=301`, `GDCLK_LOW=37`, `GDCLK_HIGH=264`), factory `com.android.vcom = 164`.
  - Confirmed `lm3630a` frontlight is not populated; `pm2250` `qpnp-smblite` exposes `input_suspend` for 24×7 charging safety; battery health `3,012 / 2,983 mAh` (~100%).
  - Located & extracted embedded WBF waveform (`320_R118_AFE001_ES133TT3P1_TC`, 225,533 B) at offset `0x16c5580` in stock `Image` (kept local, `.gitignore`d).
- Verified TWRP 11 renders cleanly on the E-Ink panel and touch navigation works.
- Completed **full stock partition backup** (4.9 GiB, 65 files + SHA-256 + GPT primary/backup tables, excl. `userdata` — `super.img` exact `4,294,967,296` B, `recovery_a/b`, `modem_a/b`, `dsp_a/b`, `bluetooth_a/b`, `splash`, `metadata`, `misc`, and all bootloader/firmware partitions `xbl`, `abl`, `tz`, `rpm`, `hyp`, `keymaster`, `devcfg`, etc.).
- Initialized clean standalone git repository (`onyx-c69-linux`) with `.gitignore`, `README.md`, and docs.
- Tested hardware combos live (`Power + Center/Left/Right` all boot to Android) and **reverse-engineered `abl_a.img`** (`LinuxLoader` ARM64 PE at LZMA offset `0x3078`): recovered exact `GetBootIntoModeRecovery` timing and `BootIntoMode` scan-code `0x02`/`0x08` 10-second hold logic.
- **VERIFIED HARDWARE FASTBOOT COMBO LIVE!** From powered off: hold **Center (`resin`)**, hold **Power** until turn-on (~3 s), release **Power**, **keep holding Center ≥ 10 s** → E-Ink stays frozen on Star Education splash screen, USB enumerates as **`18d1:d00d` (`fastboot`, `unlocked: yes`)**! Full safety net confirmed before any custom kernel work.
- Installed `gcc-aarch64-linux-gnu` (16.2.1), `binutils-aarch64-linux-gnu`, `clang`/`lld`/`llvm` (23.1.6), `lz4`.
- **Cracked full E-Ink parallel bus bitmask** by disassembling `ebc_set_timing_buf_16bits_v1` (`0x550ea0`–`0x551660`):
  - `D[15:0]` = `0x0000FFFF`, `GDCLK` = `0x020000`, `GDSP` = `0x040000`, `SDSP` = `0x080000`, `SDOE` = `0x100000`, `GDOE` = `0x200000`, `SDLE` = `0x400000`.
  - Confirmed `tps6518x_detect` reads `REG_REVID` (`0x10`) = `0x66`; `mxo_power_ctrl` uses standard regulator/GPIO reset (`~12.9 ms` delay) for NVCM boot.
  - Updated [docs/EINK_RE.md](EINK_RE.md) and pushed to `AkzXrated/onyx-c69-linux`.
- **Cloned mainline Linux `v6.19.14`**, drafted [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts) (based on `agatti.dtsi` + `pm4125.dtsi` + `qrb2210-rb1.dts`, verified against `live_fdt.dts`), built `Image.gz` + `qcs2290-onyx-c69.dtb` (fixed `CONFIG_PHY_QCOM_QUSB2=y` instead of `FEMTO_V2`).
- **A/B boot debugging breakthrough:**
  - `mainline Image.gz + stock dtb` booted past `abl_a`, proving `abl_a`'s `ufdt_apply_overlay(dtbo_a)` check rejected our mainline DTB.
  - Built position-independent ARM64 **DTB-override shim** ([scripts/dtb_shim.S](../scripts/dtb_shim.S)) + embedded `initramfs` (`CONFIG_INITRAMFS_SOURCE`) so `abl_a` validates stock `dtb` while the shim swaps `x0` to our mainline `qcs2290-onyx-c69.dtb`.
  - Discovered in TWRP that `/dev/ttyMSM*` does not exist and `qup_uart@4a90000` has no bound driver — disabled `&uart4`, removed `earlycon`, disabled `&usb_qmpphy` for pure high-speed USB2 peripheral bring-up.
- **🎉 FIRST MAINLINE LINUX `v6.19.14` LIVE BOOT!**
  - `fastboot boot out/c69-mainline-shim-v2.img` (100% RAM-only, zero flash writes!) brought up `0525:a4a2` (`g_ether` / `enp40s0f3u1`) in **5 seconds**.
  - Host configured at `172.16.42.2/24` → **`PING 172.16.42.1: 0% packet loss, 0.254 ms min RTT`**!
- Prepared **`out/c69-mainline-shim-v3.img`** (15 MiB) adding static `aarch64-linux-musl` [scripts/usb_shd.c](../scripts/usb_shd.c) (root TCP shell on `172.16.42.1:23`) and [scripts/i2cscan.c](../scripts/i2cscan.c) (since Alpine's `busybox-static` omitted `telnetd` and `i2cdetect`).

## 2026-12-20 — Session 2: Full Mainline `v6.19.14` Root Shell, CPUFreq, Storage & E-Ink I2C Verified!

- Booted `out/c69-mainline-shim-v3.img` (RAM-only) → live root shell via `usb_shd` (`172.16.42.1:23`, `0.271 ms` ping):
  - **eMMC `mmcblk0` (`14.6 GiB`):** running at full **`HS400 Enhanced strobe`** (`192 MHz`, 8-bit, `CQHCI 5.10`, `ADMA 64-bit`), all 77 partitions visible, read-only `ext4` mount of `onyxconfig` (`vcom=164`) verified.
  - **Input / buttons:** `pm8941_pwrkey` (`event0`), `pm8941_resin` (`event1`), `gpio-keys` `page_up`/`page_down` (`event2`).
  - **Core peripherals:** `mmc1` (`4784000.mmc` MicroSD slot, CD GPIO OK), `rtc0`, `watchdog0`, `gpiochip0` (`pm2250`, 10 GPIOs), `gpiochip1` (`tlmm`, 127 GPIOs), 10 thermal zones (**`34.4–36.0 °C`** idle!).
  - **Mainline source corrections:**
    - `qcom,wcn3990-wifi` uses **`ath10k_snoc`** (`drivers/net/wireless/ath/ath10k/snoc.c`), **not** `ath11k`.
    - `drivers/regulator/tps65185.c` is **not** present in mainline `v6.19.14` (only `sy7636a`).
    - `cpufreq@f521000` (`cpufreq_hw`) was only waiting on `f550800.lmh` (`CONFIG_QCOM_LMH=y`).
  - Clamped `pm4125_l20` to `2856–2960 mV` (stock match) and enabled `pm4125_l18` (`1800 mV`).
- Tested hands-free `reboot -f` from mainline `v3` → booted cleanly back to Android in **20 seconds**.
- Built & RAM-booted **`out/c69-mainline-shim-v4.img`** (with `CONFIG_QCOM_LMH=y`, `f2fs`/`vfat`/`squashfs`, `busybox --install -s /bin`, and [scripts/eink_probe.c](../scripts/eink_probe.c)):
  - **`cpufreq_hw` LIVE:** `300, 614.4, 864, 1017.6, 1305.6, 1420.8, 1612.8, 1804.8, 2016 MHz` (`schedutil` governor!).
  - **`VFAT` read-only mount of `modem_a` (`mmcblk0p24`):** verified (`wlanmdsp.mbn`, `bdwlan.*`).
  - **`TPS6518x @ 0x68` verified live on mainline (low-voltage wake only):** `REG_REVID (0x10) = 0x66`, `VCOM1 (0x03) = 0xa4` (`164`), `ENABLE (0x01) = 0x00`.
  - **`MXO4300 FPGA @ 0x40` verified live on mainline (no flash writes):** `READ_DEVICE_ID` returned **`0x43402b41`** (exact match!).
  - **`focaltech @ 0x08`** responds natively on `/dev/i2c-1`.

- Built & RAM-booted **`out/c69-mainline-shim-v5.img`** (with `CONFIG_ATH10K_SNOC=y`, `CONFIG_QCOM_Q6V5_PAS=y`, `CONFIG_QRTR_SMD=y`, `remoteproc_mpss` + `wifi` enabled in DTS, and read-only `modem_a` firmware symlinking in `/init`):
  - **🎉 MAINLINE WI-FI `wlan0` LIVE (`phy1`, `rfkill0`, `hwcrypto 1`)!**
  - Verified in-kernel `qrtr_ns_init()` and `qcom_common.pd-mapper.0` (Service `64`); `mpss` initially registered `SSCTL` (`43`) & `SERVREG` (`66`) while waiting for `rmtfs` & `tqftpserv`.
  - Cross-compiled static `aarch64-linux-musl` `qrtr-lookup`, `tqftpserv`, and `rmtfs` (using `-DANDROID` + `endian.h` shim, strictly **read-only `-r`** on `modemst1`/`modemst2`/`fsg`/`fsc` = `mmcblk0p72..75`).
  - After starting `rmtfs -r` + `tqftpserv` and restarting `remoteproc0`:
    - `tqftpserv` served `wlanmdsp.mbn` (499 blocks) cleanly over QRTR; `qrtr-lookup` showed **14 live services** including **`69` (`ATH10k WLAN firmware service`)**, **`14` (`rmtfs`)**, and **`4096` (`tqftpserv`)**.
    - `ath10k_snoc` detected **`wcn3990 hw1.0`**, `fw_version 0x337a015c` (`WLAN.HL.3.3.7.c1-00348`), loaded stock `bdwlan.bin` calibration (`cal file`, `hwcrypto 1`), registered **`wlan0`**, and `ip link set wlan0 up` succeeded (`UP_RC=0`, `modem` stayed `running`).
  - Note: `ath10k_snoc` picked a random MAC because `/mnt/vendor/persist/wlan_mac.bin` wasn't staged (factory MAC lives in `onyxconfig/mac_address`). Also `regulatory.db` needs copying into `/lib/firmware/`.
- Checked remaining prerequisites:
  - **MicroSD slot:** `gpio88` (CD) reads `high` → no SD card inserted right now.
  - **`pm2250` charger / battery:** `qpnp-smblite` & `qpnp-qg-lite` are **not** in-tree in mainline `v6.19.14` (`/sys/class/power_supply` is empty — must be solved before unattended 24×7 charging).
  - **E-Ink offline check:** confirmed `ebc_set_timing_buf_16bits_v2` uses the exact same control bits `17..22` (bits `16`/`23` unused); confirmed `onyxconfig` has **no** separate `waveform.wbf`.
  - Updated stale doc references in [README.md](../README.md) and [MAINLINE_PLAN.md](MAINLINE_PLAN.md) (`ath10k_snoc`, no in-tree `tps65185` in `v6.19.14`).

## 2026-12-21 — Session 3: E-Ink Offline RE Complete & Mainline `CONFIG_DRM_MSM` Stub DSI Live (`v6`)

- **Completed Issue #2 (offline E-Ink RE):**
  - Disassembled `tps6518x_display_enable` (`0x5e99f0`), `tps6518x_display_disable` (`0x5e9c48`), and `tps6518x_vcom_enable`/`disable` (`0x5ea224`/`0x5ea2a0`) from local stock `Image`; confirmed `reg 0x01` bit meanings (`0x0f` HV rails, `0x10` `VCOM_EN`, `0x20` `V3P3_EN`, `0x40` `STANDBY`, `0x80` `ACTIVE`), `GPIO 99` powerup, `GPIO 47` `pwrgood` poll (`72 ms`), and `GPIO 48` `vcom_ctrl`.
  - **Caught critical mainline gap:** DTBO specifies `qcom,mdss-dsi-color-order = "rgb_swap_grb"` (`SWAP_GRB = 4` in `dsi.xml`), but mainline `dsi_host.c:824-825` hardcodes `REG_DSI_VID_CFG1 = 0` (`SWAP_RGB`). Added DT-gated `qcom,dsi-rgb-swap-grb` support locally in `dsi_host.c`.
- **Completed Issue #3 (`out/c69-mainline-shim-v6.img`, RAM-only, HV rails strictly OFF):**
  - Added [scripts/c69_drm.fragment](../scripts/c69_drm.fragment) (`CONFIG_DRM_MSM=y`, `DPU`, `DSI`, `14NM_PHY`, `DRM_KMS_HELPER=y`, `QCOM_OCMEM=n`, `QCOM_LLCC=n`), minimal `301×769 @ 90 Hz` 2-lane stub panel (`panel-onyx-c69-stub`), and wired `&mdss` / `&mdss_dsi0` (`vdda-supply = <&pm4125_l5>`, `qcom,dsi-rgb-swap-grb`) / `&mdss_dsi0_phy` in [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts).
  - Booted straight to `0525:a4a2` in **6 s** (`0.42 ms` ping):
    - `msm_dpu 5e01000.display-controller: bound 5e94000.dsi (ops dsi_ops)`
    - `dpu hardware revision:0x60050000`, `Initialized msm 1.13.0 on minor 0`
    - `/dev/dri/card0`, `/dev/dri/renderD128`, `/dev/fb0` (`msmdrmfb`, `301×769`, `32 bpp`, stride `1280`), `card0-DSI-1` `connected`/`enabled`/`301x769`.
    - **Zero SMMU faults, zero underruns, no IRQ storm** (`msm` 7 IRQs, `dsi_isr` 1 IRQ; single boot-time `dsi_err_worker: status=5` at `t=0.62s`).
- **First live mainline E-Ink HV + panel response (`out/c69-mainline-shim-v6b.img`, [scripts/eink_test.c](../scripts/eink_test.c)):**
  - Dry-run caught Linux disabling unused `pm4125_l16`, `l17`, `l18`, and `onyx-vsys` after init; added `regulator-always-on;` to those 4 rails in [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts) → DTB-only rebuild `v6b` passed dry-run (`RC=0`, `TPS6518x revId=0x66 vcom1=0xa4`, `MXO4300=0x43402b41`).
  - **Live HV power-up verified:** `GPIO 99 = 1` + `reg 0x01: 0x0f → 0x8f` hit **`pwrgood OK at 13–17 ms` (`reg 0x0f = 0xfa`, `pg_gpio = 1`)**, and shut down cleanly (`RC=0`).
  - **First visible mainline E-Ink panel response:** raw timing buffer `v` + `qcom,dsi-rgb-swap-grb` drove vertical lines across the splash screen (`R↔G` swizzled produced no change).
  - Verified vertical timing math from stock `dmesg`: `pos=602` (`V_SYNC=2`), `num=229663` (`V_UP(5)+V_ACTIVE(758)=763`), `V_DOWN=4` → `769` lines.
  - Rebooted cleanly back to stock Android 11 (`t=21s`) — screen cleared back to 100% normal (zero panel harm).

## 2026-12-21 — Session 4 (`eink-solid-fill` branch): Exact Timing Formula, Clocks & `v7`/`v8` DSI Tests

- **Recovered exact horizontal formula** from `ebc_set_timing_buf_16bits_v1` (`0x550ed8`–`0x550ee0`):
  - `GDCLK_LOW = left(11) - (hsync(17) >> 1) + (hsync(17) << 1) = 37`, `GDCLK_HIGH = 301 - 37 = 264` (exact match to stock `dmesg`).
- **Verified all mainline DSI/DPU/PLL clocks live (`clk_summary`):**
  - `dsi0pll = 21.413 MHz`, `dsi0pllbyte = 32.1195 MHz`, `disp_cc_mdss_mdp_clk = 192 MHz`, `crtc-0 enable=1 active=1`, `plane-0 XR24 301×769` (`pitch=1280`).
- **Tested all 4 byte-lane swizzle modes (`0, 1, 2, 3`)** in [scripts/eink_test.c](../scripts/eink_test.c) with `TPS6518x` `pwrgood = 0xfa` (`10–13 ms`) and clean shutoff (`RC=0`):
  - Visual inspection confirmed row-wise streaks cutting across the Star Education splash logo (panel rows genuinely responding, not yet clearing to solid fills).
- **Tested `v7` (`NON_BURST_SYNCH_EVENT` + `GPIO 82` reset) and `v8` (`SYNC_PULSE` + `GPIO 82` reset):**
  - `v7` caused `dsi_err_worker: status=5` (`TIMEOUT | FIFO`) every `11.11 ms` (`89.97 Hz`).
  - `v8` dropped `dsi_err_count` back to **`1`** (boot handoff only).
  - Both returned **`-22` (`-EINVAL`)** for `DCS [3a 07]` in `prepare()` — next step is fixing `DCS [3a 07]` delivery and verifying `mxo4300` `prog_en` (GPIO 28) / `standby` (GPIO 37) run-mode polarities.
- Rebooted cleanly back to stock Android 11 (screen clears back to normal).

## 2026-12-21 — Session 5 (`eink-solid-fill` branch): `--zero` Control, Live Register Audit, `v10`/`v11` & Direct DRM

- **Bit-exact `ebc_set_timing_buf_16bits_v1` waveform** updated in [scripts/eink_test.c](../scripts/eink_test.c) (`H_RIGHT=17`, `H_ACTIVE_PIX=256`, `GDCLK` LOW on `V_DOWN`, `GDSP` LOW `[771, 1372]`, `SDSP`+`DATA` `[37, 292]`, `mode 0..5`, `--zero` control test). Tested `mode 1, 0, 3` on `v9` (`DCS [3a 07] OK`, `dsi_err_count=1`) — still vertical lines.
- **Decisive `--zero` control test (`v9`, from clean stock splash):** even with `fb0` filled with **all zeros** (`GDOE=0, SDOE=0, GDCLK=0`), turning on `TPS6518x` HV produced the **exact same vertical lines** — proving `fb0` is not yet controlling the panel.
- **Live `/dev/mem` hardware register audit (`v9` / `v10`):**
  - `DPU INTF1 @ 0x5e6b800`: actively scanning at exactly **90.0 Hz** (`INTF_FRAME_COUNT +0x0ac` incremented 9 frames in 100 ms).
  - `DPU SSPP0 @ 0x5e05000`: `XR24` (`FMT=0x000236ff`, `UNPACK=0x03020001`); direct DRM `ABGR8888` (`0x34324241`) (`FMT=0x000237ff`, `UNPACK=0x03010002`).
  - `DSI0_CTRL @ 0x5e94000`: `VID_CFG0=0x9030`, `VID_CFG1=0x4000` (`SWAP_GRB`), **`FIFO_STATUS (+0x00c) = 0x11551011`** (`VIDEO_MDP_FIFO_OVERFLOW | DLN0_HS_FIFO_OVERFLOW | DLN1_HS_FIFO_OVERFLOW` — persists 100 ms after W1C).
  - `MXO4300 @ 0x40`: `DEVICE_ID = 41 2b 40 43`, `USERCODE = 16 81 98 08`, `STATUS = 00 08 01 00` (`DONE=1`), `FEABITS = ff ff`. Stock `mxo` driver string audit confirmed **no runtime I2C config/enable registers** exist (GPIOs `98, 28, 37, 39` only).
- **Tested `v10` (DT-gated stock `14nm` D-PHY timings + `t_clk_post=0x0e, t_clk_pre=0x36`):** verified exact register match in hardware (`CLKOUT_TIMING=0x0e36`, `LN0/1 = 26 20 09 0b 06 02 04 a0`, `CKLN = 26 1f 09 0b 06 02 04 a0`), `dsi_err_count=1`, `DCS [3a 07] OK`. Tested both `fb0` and direct `/dev/dri/card0` `ABGR8888` (`SETCRTC` + `DIRTYFB`) — still vertical lines.
- **Tested `v11` (`NON_BURST_SYNCH_EVENT` + stock PHY timings + `prepare_prev_first`):** still storms `dsi_err_worker: status=5` every `11.11 ms` (`440 callbacks suppressed`), still vertical lines. Reverted `panel-onyx-c69-stub.c` back to `SYNC_PULSE`.
- **Tested `TPS6518x reg 0x01 = 0x3f → 0xbf`** (`VCOM_EN` + `V3P3_EN` bits set, matching stock `0x5e9aa4`): confirmed `TPS after VCOM: 0x01=3f 0x03=a4 0x0f=fa` — still vertical lines.
- **Verified `mxo_power_ctrl` (`0x55d068..0x55d07c`) & `sleep_store` polarity offline:** `98=1, 28=1, 37=1, 39=1` (`0b1111`) is confirmed run mode. Confirmed stock TWRP 11 kernel has `# CONFIG_DEVMEM is not set` and `# CONFIG_DEBUG_FS is not set`.
- **Built & tested `v12` (kernel-owned `MXO4300` + `gpio47` pull-up):** moved `MXO4300` power-on/reset before `DCS [3a 07]` & HS video in `panel-onyx-c69-stub.c`; fixed `pwrgood` GPIO readback (`gpio=1, reg0x0f=0xfa` at `11–16 ms`).
- **🎉 BREAKTHROUGH — Check 4 (`v12`, Case B 100% proven):** starting from a clean Android splash, blanked `DSI0`/`DPU` completely (`echo 4 > /sys/class/graphics/fb0/blank`, verified `active=0`) and ran `--zero 15 1` with HV ON → **exact same vertical lines**! Proves the lines are simply `TPS6518x` HV energizing an **un-driven / unlocked `ED060XH7` panel**, not our swizzle/fb0/timing-buffer layout.
- **`v13` (HV OFF gate):** `NON_BURST_SYNCH_EVENT` + spec `257 Mbps` `14nm` timings (`CLKOUT=0x0918`) still stormed `dsi_err_worker: status=7` at 90 Hz (`439 suppressed`), `FIFO_STATUS=0x11441010`. Verified `disp_cc_mdss_byte0_intf_clk = 32,119,500 Hz`, `DLN0_PHY_ERR = 0x00088888`.
- **`v14` (`qcom,dsi-no-bllp-power-stop`, `VID_CFG0=0x0130`):** **killed the 90 Hz `status=7` storm completely** (`err_count=2`, `TIMEOUT_STATUS=0x0`).
- **🎉 BREAKTHROUGH — `V3P3_EN (0x20)` eliminates ALL vertical lines on `v14`!**
  - Enabling `V3P3_EN` (`reg 0x01 = 0x20`, 3.3 V glass logic supply) 5 ms before HV (`GPIO 99=1 → 0x3f → 0xbf`) completely eliminated the vertical-line HV artifacts!
  - Full `TPS6518x` readback after `GPIO 48=1`: `00=00 01=3f 02=03 03=a4 04=00 05=7f 06=fe 07=00 08=00 09=e1 0a=00 0b=1e 0c=00 0d=20 0e=78 0f=fa 10=66` (zero faults!).
  - Verified ALL physical GPIOs on `v14`: `28, 37, 39, 54, 82, 98` = `out high`, `47` = `in high pull up`, `81` (`TE`) = `in high` (0 edges in 50 ms). Verified `pm4125_l11` unused in `live_fdt.dts`, `l5/l15/l16/l17/l18/onyx-vsys` all `use=1` while unblanked.
  - Verified `0-ms` W1C on `DSI0_FIFO_STATUS`: `0x11551011 → 0x11551010` (`bit 0` clears immediately; bits `18, 22` remain set).
  - Verified `SDSP (0x080000)` offline simulation from `ebc_set_timing_buf_16bits_v1` disassembly: `LOW` on rows `7..764`, `x ∈ [37, 292]` (count `256`).
  - Tested `--zero 15 1`, `fb0` modes `0..5` (with `FBIOPAN_DISPLAY`), and direct `/dev/dri/card0` `ABGR8888` (`SETCRTC` + `DIRTYFB`) — all kept the screen 100% clean with no flash/pixel motion yet.
  - **Brute-force `0x00FFFFFF`/`0x00000000` checkerboard (`v14`, direct DRM `ABGR8888`):** screen stayed 100% motionless *(note: `00` and `11` on `D[15:0]` are both no-drive codes on `ED060XH7`, so that test was invalid for proving pixel motion)*.
- **Session wrap-up (`v12` + `V3P3_EN` sweep & stock `Image` disassembly correction):**
  - Cleaned up [scripts/eink_test.c](../scripts/eink_test.c): removed all userspace `MXO4300` GPIO writes/resets (`g_mxo_fd`, read-only I2C only), baked in `V3P3_EN` (`0x20 → 5 ms → GPIO 99=1 → 0x3f → 0xbf`), added `FBIOPAN_DISPLAY`, raised neutral pause between Phase A/B to `3000 ms`.
  - Tested `v12` (`VID_CFG0=0x9030`, `SYNC_PULSE` + `BLLP_POWER_STOP | EOF_BLLP_POWER_STOP`, `td4330` PHY timing override, kernel-owned `MXO4300`, `err_count=1` boot-only): `pwrgood OK` (`11–17 ms`, `TPS 01=3f 07/08=00 0f=fa`), **`--zero 15 1` clean, modes `0, 1, 2, 3, 4, 5` all showed NO change** on the clean Star Education splash.
  - **Correction:** the `v10`/`v12` PHY timing override (`26 20 09 0b...`, `t_clk_pre=0x36`, `t_clk_post=0x0e`) came from the **`td4330`** panel array (not `ED060XH7`/`MXO4300`); at `32.12 MHz` byteclk, `hs_prep=0x09` is ~`280 ns` vs. ~`108 ns` D-PHY max.
  - **Corrected stock `Image` disassembly findings** (`kallsyms.txt` has zeroed addresses):
    - `mxo_power_ctrl` is at **`0x55e6d8`** (not `0x55cff0`), called by `0x55e3f0` (probe, waits **`50 ms`** before I2C probe), `0x561138` (`mxo_suspend`), and `0x5611f0` (`mxo_resume`).
    - `mxo_parse_dt` (`0x55de70..0x55e18c`): `gpio98` active-high (`0x00`), `gpio39`/`gpio37`/`gpio28` active-low (`0x01`); **`gpio28` (`program_enable`) is configured as input** (`0x51cc38`, `gpiod_direction_input`) and never driven by `mxo_power_ctrl(1)`.
    - `tps6518x_vcom_enable`/`disable` at `0x5ea284`/`0x5ea2a0` (`disable` masks `reg 0x01 &= 0x2f`); no `tps6518x_display_enable` string in `Image`.
- Full technical handoff updated in [docs/DISPLAY_STATUS.md](DISPLAY_STATUS.md).

## 2026-12-22 — Session 6 (`eink-solid-fill` branch): **BREAKTHROUGH — `DSI0` HS TX Unlocked (`99.39%`) & Full-Screen `ED060XH7` Motion (`v16`)!**

- **Confirmed offline checks before `v15`:**
  - `mxo_power_ctrl` (`0x55e6d8`) calls `gpiod_direction_output_raw` (`0x51ce88`) and `gpiod_set_raw_value` (`0x51e660`, via `0x51e728`) on raw `gpio_to_desc()` descriptors (`98=1, 37=1, 39=0→1`).
  - `qcom,mdss_dsi_epdc_cmd/timing@0` (`live_fdt.dts:13030`) **does** contain `qcom,mdss-dsi-panel-phy-timings = <0x2620090b 0x60204a0 ...>`, and stock `Image` (`0xd8ae94..0xd8af10`) parses it into `[x24 + 552]`.
  - Located `register_ebc_transiver_ops` (`0x55b580` → `g_ebc_transiver_ops @ 0x2147130`, `mxo_ops @ 0x1f4b8a8`).
- **`v15` (`VID_CFG0=0x9030`, spec `257 Mbps` timings, `50 ms` wait, `gpio28` input = `1`):**
  - Rapid `LANE_STATUS (+0x0a8)` poll: **`0x00001f0f` on 500,000 / 500,000 reads** (`d0_lo=0, d1_lo=0, ck_hi=0`). Same result on `v14` (`VID_CFG0=0x0130`)!
  - `v14` vs `v15` full `DSI0_PHY` dump (`0x5e94400..0x5e94984`) identical; `PLL_RESET_SM_READY_STATUS (+0x8cc) = 0x2f` (locked & ready).
  - *Historical correction:* **none** of `v6b`–`v15` ever actually transmitted HS pixel data on `W=301` (also `0x034 = 0` is `VSYNC_HPOS` and `0x038 = 0x20000` is `VSYNC_VPOS`, normal).
- **🎉 Decisive breakthrough on live `v14` (`DSI_SOFT_RESET` + `TPG` + stock 3 writes):**
  - `DSI_SOFT_RESET (0x118)` cleared `STAT0=0, FIFO=0x11111010, LANE=0x1f1f`; `TPG=0x15` transmitted `200,000/200,000` HS on both lanes (`FIFO=0x11001010`, `or=and=0x1f0c`).
  - Even widths (`W=300`, `W=302`) with `NON_BURST_SYNCH_EVENT` transmitted HS (`~71k/150k`), while `W=301` stayed `0/150k` until we added the **3 missing writes from stock `dsi_ctrl_hw_cmn_set_video_timing` (`0xd6d5d8..0xd6d608`)**:
    - `REG_DSI_HS_TIMER_CTRL (+0x0bc) = 0x0003fd08`
    - `+0x0a4 = 0x00010100` (MISR video ctrl)
    - `+0x1e4 = 0x00000001` (self-clearing timing flush)
  - Applying those 3 writes + `VID_CFG0=0x9130` immediately unlocked **`W=301` HS TX: `d0_lo=d1_lo=198,862/200,000` (99.43%), `TMO=0`!**
  - `--zero 15 1` stayed clean (`0` new errors); `--live 15 1` produced **sharp right-half horizontal dotted lines** (first real HS pixel motion on `ED060XH7`!); `mode 4` intensified; `mode 5` (accumulated) filled screen & striped `STAR`.
- **🎉 Known-good checkpoint `v16` (`out/c69-mainline-shim-v16.img`):**
  - Baked `qcom,dsi-stock-vid-timing-regs` into `dsi_host.c` (applied **after `dsi_sw_reset()`**) + `NON_BURST_SYNCH_EVENT | BLLP_POWER_STOP | EOF_BLLP_POWER_STOP` (`VID_CFG0=0x9130`) + spec `257 Mbps` PHY timings + `50 ms` FPGA reset wait + `gpio28` input.
  - Verified at boot: **`d0_lo=496,941 / d1_lo=496,929` of `500,000` (99.39% HS TX)**, `or=0x1f0f and=0x1f0c`, `FIFO=0x11441010`, `TMO=0`, `status=6` (`FIFO | DLN0_PHY`) firing at 90 Hz.
  - On clean Android-restored splash: `mode 5` alone showed no change; **`mode 4` (`G=b0, R=b1, B=b2`) Run 1 shaded the right `~1/3` grey + dotted lines; `mode 4` Run 2 grew uniformly across 100% of the screen (`STAR` stayed solid black); Run 3 (`--live 25 4`) got darker.**
  - **`--spatial 25 4` on fresh clean `v16` splash** (`y=[7..250]` `0x5555→0xAAAA`, `y=[251..500]` `0x0000 HOLD`, `y=[501..764]` `0xAAAA→0x5555`, `5000 ms` hold after Phase A, built with `zig cc -target aarch64-linux-musl` at `/tmp/eink_spatial`): produced the **exact same right `~1/3` grey gradient + horizontal dotted lines** as `mode 4` Run 1 (no 3 distinct bands; left `1/3` stayed clean white).
- **🎉 Decisive `--nop` + `status=6` sweep on `v16`:**
  - `DLN0_ERR (+0x0b4) = 0x00089888` → **`bit 12 (0x1000)` = `DLN0_ERR_CONTENTION_LP0`**!
  - `FIFO_STATUS = 0x11441010`: `MDP_OVERFLOW` (`bit 0`) is `0`, **but `DLN0/1_HS_FIFO_OVERFLOW` (`bits 18, 22`) are still set** alongside `EMPTY` (`bits 16, 20`).
  - `VID_CFG0` / `CLKOUT` sweep (HV OFF): **`BLLP_POWER_STOP` (`0x1000`: `0x9130` or `0x1130`) is strictly required for `W=301` HS TX** (`0x8130` and `0x0130` drop to `0/150k` dead); `CLKOUT=0x0e36` matched `0x0918`.
  - Confirmed `scripts/eink_test.c` has **no** stride bug (`stride_u32 = finfo.line_length / 4 = 320` for `1280`-byte lines).
  - **`--nop 15 4` (`CTRL` skeleton + `D[15:0]=0x0000`, `~166 ms`, no pause): 100% CLEAN!**
  - **`--nop 250 4` (`CTRL` skeleton + `D[15:0]=0x0000`, `~2.8 s`, no `0x5555`/`0xAAAA`): FULL-SCREEN grey mesh + horizontal white stripes cutting across `STAR`!** *(Nuance: 250 frames are still electrically active scans — proves `0x5555`/`0xAAAA` aren't needed for the grey mesh, not that `CTRL` alone caused it.)*

## 2026-12-25 — Session 7 (`eink-solid-fill` branch): Full Audit, Pixel-Packer Proof, Doc De-Bloat & `out/` Cleanup

- **Offline `unpacked/Image` & `twrp_dmesg_full.txt` audit:**
  - Verified `onyx_get_waveform_one_frame_segment_16bit` (`0x557c80..0x557e88`), `ebc_get_fdl_pos` (`0x550770` = `2116`), `ebc_get_ldl_pos` (`0x5507d0` = `28`): writes `y ∈ [7, 764], x ∈ [37, 292]`, stride `4` B/word (`bitspanel * 2 / 8`), `byte[0] = (wf[4]<<6)|(wf[5]<<4)|(wf[6]<<2)|wf[7]`, `byte[1] = (wf[0]<<6)|(wf[1]<<4)|(wf[2]<<2)|wf[3]`, leaving `byte[2]` (bits `17..22`) untouched — confirming `scripts/eink_test.c` matches `ebc_set_timing_buf_16bits_v1` bit-for-bit.
  - Confirmed `dts/live_fdt.dts:13030` `qcom,mdss-dsi-panel-phy-timings = <0x2620090b 0x60204a0 ...>` **is** inside `qcom,mdss_dsi_epdc_cmd/timing@0` (not only `td4330`).
  - Confirmed `backup/twrp_dmesg_full.txt`: `timing_version[0]` (`v1`), `301×769@AB24` (`stride=1204`), `sde_encoder_phys_vid_init: video pause mode`, `dsi_panel_post_enable` sends `DCS [3a 07]` before `onyx_epdc_powerup()` (`40 ms`) + `100 ms` null-frame wait (`pwrdown_delay=500 ms`).
  - **Byte-order catch:** stock `AB24 + SWAP_GRB` sends wire `(b1, b0, b2)` = **`mode 1`** on mainline `fb0` (`XR24`), **not** `mode 4` `(b0, b1, b2)`. Neither `mode 1` nor `mode 4` had been tested on `v16` without a multi-second active-HV `0x0000` scan pause.
  - Confirmed vendor `dsi_rgb_swap` string order matches mainline `dsi.xml` (`rgb_swap_grb` = `4`).
  - Verified `mxo_ops` (`0x1f4b8a8`) is populated with sysfs attrs at `0x55e588..0x55e648`; no `mxo_*` log lines occur during `onyx_epdc_powerup`/`powerdown` in `twrp_dmesg_full.txt`.
- **Workspace cleanup:** pruned obsolete `v0`–`v15` images and `dtb_shim_v6..v16.{o,elf,bin,bin.gz}` intermediates from `.gitignore`d `out/`: **`2.2 GB → 26 MB`** (preserving `out/c69-mainline-shim-v16.img`, `out/dtb_shim_v16.S`, `out/initramfs.cpio.gz`, and all helper tools).
- **Doc de-bloat & contradiction fixes:** reconciled [docs/DISPLAY_STATUS.md](DISPLAY_STATUS.md), [docs/EINK_RE.md](EINK_RE.md), [docs/MAINLINE_PLAN.md](MAINLINE_PLAN.md), and [README.md](../README.md) (`0x55e6d8` + raw GPIO semantics, `gpio28` `GPIOD_IN`, `V3P3_EN = 0x20`, `live_fdt.dts:13030`, `FIFO` bits `18`/`22`, `mode 1` vs `mode 4`, Issue #6).
- **Reconciled & hardened [scripts/eink_test.c](../scripts/eink_test.c) (`2026-12-25-v3`):** added `--nop`, `--short`, `--spatial`, `--rev`, `--ctl-mask`, build ID banner, `msync`, `volatile sig_atomic_t` signal handling, checked I2C/GPIO return codes, and **HV-OFF standby pause** between Phase A/B.
- **🎉 HUGE live isolation breakthrough on preserved `v16` (disproved "`CTRL` byte alone" hypothesis!):**
  - **Boot `20:07` (`d0_lo=198,530`, `FIFO=0x11441010`, `ERR=0x00088888`):** `--live 20 1/4`, `--zero 250 1`, `--nop 250 3/0/4` (even after `echo 0 > fb0/blank` with `0x36` verified in `fb0`, all 5 GPIOs high), `--spatial 60/250 1` **all stayed 100% clean** — boot-to-boot/sync sensitivity caught! (`MISR +0x140` was `0x902c11b4` at boot, reset to `0xffffffff` when `+0x0a4` cleared; `+0x1e4=1` didn't re-arm it.)
  - **Boot `20:26` (fresh Android reboot → `v16`, `d0_lo=198,823`, `FIFO=0x11441019`, `ERR=0x00089888`):**
    - `--nop 250 4` (`0x7e0000`, first command) → right `~20%` grey gradient + vertical weave + dotted lines.
    - `--spatial 250 1` (`0x7e0000`, `mode 1` stock `AB24 + SWAP_GRB`, `2.5 s` HV-OFF standby pause) → **no 3 bands; spread to 100% full screen at higher intensity** (`STAR` solid black).
    - `--nop 250 4 0x0e0000` (no `GDOE | SDOE | SDLE`) → **still darkened & added lines** (`~10%` clean right strip).
    - **`--nop 250 4 0x000000` (literal all-zero `fb0`: `D=0` and `CTRL=0`!) → still darkened!**
  - **Boot `20:36` (fresh Android reboot → `v16`):**
    - `--nop 250 4 0x000000` with `DSI0_CTRL = 0x132` (`ENABLE=0`, `d0_lo=d1_lo=200,000`, `FIFO=0x11551010`): **100% clean**.
    - Restored `0x133` (`d0_lo=198,717`, `FIFO=0x11441019`, `w1c_100ms=0x11551011`, `ERR=0x00089888`) and re-ran `--nop 250 4 0x000000`: **still 100% clean!**
  - **Takeaway:** Huge course correction — **both** the "`CTRL` byte alone" theory AND a simple "`0x132` vs `0x133`" conclusion are ruled out. `v16` exhibits **boot-to-boot / state sensitivity**: Boot `20:26` darkened on all 4 runs including all-zero `fb0`, while Boots `20:07` and `20:36` stayed clean with `DSI0_CTRL=0x133` (`20:26` ran `0x7e0000` first; `20:36` froze `0x132` first and hit `w1c_100ms=0x11551011`). Stop tweaking `eink_test.c` patterns until `DSI0`'s `status=6` / `LP0_CONTENTION` / `FIFO` errors are captured and fixed.

## 2026-12-27 — Session 8 (`eink-solid-fill` branch): Export Patches, Sanitized TWRP Log & `v16diag` 3-Boot Capture (HV OFF)

- **Exported & pushed (`6b8c957`) for external/Claude review:**
  - `patches/dsi-host-c69.patch`, `patches/dsi-phy-14nm-c69.patch`, `patches/panel-kconfig-makefile.patch`, `patches/panel-onyx-c69-stub.c`.
  - Sanitized display excerpt `docs/twrp_display_dmesg.txt` (363 lines, first `mxo`/`pll`/`tps`/`dsi` probe through `onyx_epdc_powerdown()`, zero secrets).
- **Adopted stricter safety & pass-gate rules:** no more repeated `2.8 s` (`250`-frame) HV runs while all-zero `fb0` can darken the panel; pass gate requires **both** on the same boot (`--live 15 1` visibly changes screen, then zeros leave it untouched).
- **Built `out/c69-mainline-shim-v16diag.img`** (`patches/dsi-host-c69-v16diag.patch`, keeping `out/c69-mainline-shim-v16.img` untouched) with read-only pre-W1C capture in `dsi_error()` and ran **3 fresh Android→fastboot boots (HV strictly OFF)** → [docs/v16diag_3boot_log.txt](v16diag_3boot_log.txt):
  - **All 3 boots 100% consistent at `90 Hz` (`~11.11 ms` period, `n=990`):**
    - Boot 1: `fifo_b0=978 fifo_b3=990 fifo_b18=990 fifo_b22=990 lp0=980 phy_oth=0 tmo=0 clk=0 ack=0`
    - Boot 2: `fifo_b0=982 fifo_b3=990 fifo_b18=990 fifo_b22=990 lp0=984 phy_oth=0 tmo=0 clk=0 ack=0`
    - Boot 3: `fifo_b0=979 fifo_b3=990 fifo_b18=990 fifo_b22=990 lp0=982 phy_oth=0 tmo=0 clk=0 ack=0`
  - **Major finding:** raw `FIFO_STATUS` is `11cc1019` (HS, `lane=00001f0c`), `11dd1018`/`11dd1019` (LP-11, `lane=00001f0f`), and occasional `11ee1019` (`FULL` bits `17`/`21`). **`VIDEO_MDP_FIFO_UNDERFLOW` (bit 3) AND `DLN0/1_HS_FIFO_OVERFLOW` (bits 18/22) AND `DLN0/1_HS_FIFO_UNDERFLOW` (bits 19/23) fire on 990/990 frames!**
- **3-phase `TPG=0x15` isolation test on `v16diag` (HV strictly OFF — [docs/v16diag_timing_sweep.txt](v16diag_timing_sweep.txt)):**
  - Phase 1 (normal DPU video, 10 s): `d0_lo=198,435→198,498`, `d1_lo=198,437→198,502` (`99.25%` HS), `FIFO=0x11441010`, `ERR=0x00088888`, `INTR=0xa920aa00`/`0xaa20aa00`, **`+90.0 / s`** (`n=22320→23220`: `b0=+897`, `b3=+900`, `b18=+900`, `b22=+900`, `lp0=+898`).
  - Phase 2 (soft reset + `TPG=0x15`, 10 s): `d0_lo=198,670→198,772`, `d1_lo=198,672→198,771` (`99.39%` HS), **`FIFO=0x11001010` (clean!)**, `ERR=0x00089888` (`LP0` bit 12 still reasserts without triggering `DSI_IRQ_ERROR`), `INTR=0xaa21aa00`, **`+0 / s`** (`n` stayed `23220`).
  - Phase 3a (TPG off, no soft reset, 10 s): `d0_lo=0, d1_lo=0` (`0x1f0f` LP-11 dead link), `FIFO=0x11551019`, 1 callback at `270.945 s`.
  - Phase 3b (soft reset + TPG off, 5 s): `d0_lo=198,917→198,947`, `d1_lo=198,919→198,945` (`99.47%` HS), `FIFO=0x11441019`, `ERR=0x00089888`, `INTF1_FC 0x6d5e→0x6d67` (`90 Hz`), **`+90.0 / s`** (`n=23220→23760`).
  - **Conclusion:** `DSI0` + `14nm PHY` + `PLL` + `301×769 @ 90 Hz` are clean on their own; the 90 Hz FIFO storm is strictly in the `DPU → DSI0` handoff.
- **DPU `INTF1` vs `DSI0` decode & 🎉 6-mode `SETCRTC` sweep breakthrough (HV strictly OFF — [docs/v16diag_timing_sweep.txt](v16diag_timing_sweep.txt)):**
  - `INTF1 (0x5e6b800)` matches `DSI0_CTRL (0x5e94000)` on active H/V, totals, sync pulses, and `DISPLAY_DATA_HCTL`. Notable values: `INTF_PANEL_FORMAT (+0x090) = 0x00002100` (`BPC8=3` in `mdp_common.xml.h`, yet bits `5..0` read `0`); `INTF_PROG_FETCH_START (+0x170) = 0x00039f00` (`307*773 + 1`, vs QCM2290 `prog_fetch_lines_worst_case = 24` lines!).
  - 6-mode direct DRM `SETCRTC` sweep (10 s each, `200k` polls):
    - `ctrl_301x769_p2` (`ht=307, vt=775, clk=21413 kHz`): `d0/d1=198,514/198,517`, `FIFO=0x11441010`, `DELTA=990`.
    - `w300_769_p2` (`ht=306, vt=775, clk=21343 kHz`): `d0/d1=198,506/198,498`, `FIFO=0x11441010`, `DELTA=900`.
    - `w302_769_p2` (`ht=308, vt=775, clk=21483 kHz`): `d0/d1=198,495/198,497`, `FIFO=0x11441010`, `DELTA=900`.
    - `w304_769_p2` (`ht=310, vt=775, clk=21622 kHz`): `d0/d1=0/0` (LP-11 dead link), `FIFO=0x11551019`, `DELTA=0`.
    - `hporch_20` (`h=20/2/20, ht=343, vt=775, clk=23924 kHz`): `d0/d1=0/0` (LP-11 dead link), `FIFO=0x11dd1011`, `DELTA=255,060` (`~25.5k/s` storm).
    - **`vporch_20` (`301×769, h=2/2/2, v=20/2/20, ht=307, vt=811, clk=22407 kHz`): `d0/d1=191,379/191,383` (`95.7%` HS, `4.3%` LP-11 matching `42/811` V-blank!), `FIFO=0x11001010` (CLEAN!), `ERR=0x00089888`, `TMO=0`, `DELTA_c69diag_n=0`!**
  - Step 3 (start-order test: stop `INTF1` → DSI soft-reset → start `INTF1`) skipped because `vporch_20` passed.
- **🎉🎉 LANDMARK MILESTONE — FIRST SOLID BLACK-THEN-WHITE E-INK FILL ON MAINLINE LINUX `v6.19.14` (`v17diag`)!**
  - Updated [patches/panel-onyx-c69-stub.c](../patches/panel-onyx-c69-stub.c) to **`vfp=20, vbp=20, vpw=2` (`vtotal=811`)** keeping stock `h=301+2+2+2=307` and stock **`21,413 kHz` (~86.0 Hz)** link/line rate. Built `out/c69-mainline-shim-v17diag.img` (kept `out/c69-mainline-shim-v16.img` untouched, `c69diag` pre-W1C logging active).
  - Rebooted cleanly through stock Android → fastboot → RAM-booted `v17diag` (50 s, `0.395 ms` ping).
  - **HV-off 60 s check:** zero `low vbp+vfp` warning, `Sent LP DCS [3a 07] OK`, `dsi0pll = 21,413,000 Hz`, `dsi0pllbyte = 32,119,500 Hz`, `ACT_H=0x01310004`, `ACT_V=0x03170016`, `TOT=0x032a0132`, `INTF1 VPER=0x0003cc91`, `PFETCH=0x0003ca2c`, `FMT=0x00002100`, **`FIFO=0x11001010`**, `ERR=0x00089888` (benign `LP0`), `TMO=0`, `INTR=0xaa21aa00`, `MASK=0x13ff3be0`, **`95.4–95.6%` HS** (`T0: 190,803/190,791`, `T30: 191,266/191,250`, `T60: 191,240/191,249`), `INTF1_FC 0x0738 → 0x078d (1 s) → 0x1156 (30 s) → 0x1b75 (60 s)` (`~86.3 Hz`), **ZERO `dsi_err_worker` / ZERO `c69diag` errors!**
  - **Strict two-part HV pass gate (same boot, `rc=0` on both):**
    1. **`eink_test --live 15 1`** (`rev=2026-12-25-v3`, `mode 1` stock `AB24 + SWAP_GRB`, `pwrgood OK at 18 ms`, `01=3f 07/08=00 0f=fa`): **100% solid BLACK screen, then 100% solid WHITE screen!** (Post-run: `d0_lo=191,032 d1_lo=191,034`, `FIFO=0x11001010`, `FC=0x2563`, **`0` errors**.)
    2. **`eink_test --zero 15 1`** (`pwrgood OK at 13 ms`, all-zero `fb0`): **100% untouched solid WHITE!** (Post-run: `d0_lo=191,269 d1_lo=191,270`, `FIFO=0x11001010`, `FC=0x35e0`, **`0` errors**.)
    3. **`eink_test --zero 250 1` ×2** (`~2.80 s`, `pwrgood OK at 11 ms`): **100% untouched solid WHITE!** (`0` errors.)
- **🎉 Boot #2 wake breakthrough & full-screen `758×1024` geometry solved (`v17diag`):**
  - Boot #2 initially stayed stuck on the Star splash despite identical `FIFO=0x11001010`, `95.6%` HS, `TMO=0`, `0` errors, live `MISR_VAL` (`fb0=0 → 0xbd7adc77`, `fb0=0xFF → 0xb1dd7406`), `blank 4→0`, cold `MXO4300` power-cycle (`98/37/39`), and all 6 swizzles (`0..5`). (`GPIO 81 TE` polled static `1`.)
  - **Step A1 woke Boot #2 immediately:** `LP-11 → DSI_SOFT_RESET (+0x118) → CLKOUT_TIMING (+0x0c4) = 0x0e36` (stock `t_clk_post=0x0e, t_clk_pre=0x36`) + 3 stock timing regs → HS (`FIFO=0x11001010`, 1 transient `c69diag[0]` on reset) → **`--live 15 1` flashed solid BLACK → clean WHITE!**
  - **Full `ED060XH7` pixel format & orientation photo-verified (`eink_geom` → `eink_packtest` → `eink_geom2`):**
    - `eink_geom` (`8 px/word`, `x=37..164`): crisp `F`/border/rect/diagonal stopped at **exact 50% height (`2:1` squished)**!
    - `eink_packtest` (`x=37..292`): **`0x0055` (`byte[0]` only)** drove `0%..25%` & `50%..75%` solid black; **`0x5500` (`byte[1]` only)** stayed **100% empty white!**
    - **`eink_geom2` (`4 px/word` in `byte[0]`, `x=37..292`, `y=7+(757-sx)`, `shift=6-2*(sy%4)`):** **full-screen, razor-sharp upright portrait `F`, perfect `64×64` square, inset `4 px` border, and corner-to-corner diagonal!** (`INTF_PANEL_FORMAT=0x2100` lost zero bits!)
    - Faint ghost square moved from `sx≈320` (Run 1) to `sx≈0` (Run 2 after clean flash) → **in-place `fb0` / `usleep` tearing** (or frame-boundary slip), not fixed hardware crosstalk!
    - Final `--live 15 1` cleared the screen cleanly back to solid white (`0` new errors).
- **🎉 `v17` isolation, `eink_drm_flip` vblank proof & `v18` 3/3 BOOTS PASSED (later same day):**
  - Enabled `qcom,dsi-t-clk-post = <0x0e>` / `qcom,dsi-t-clk-pre = <0x36>` in `dts/qcs2290-onyx-c69.dts`, fixed `scripts/eink_test.c:214` (`pg_pin == 1 && pg_reg == 0xfa`), built clean non-diag `out/c69-mainline-shim-v17.img`.
  - **`v17` Boot #1 proved `CLKOUT=0x0e36` alone is NOT the fix:** stuck on Star logo from boot (`FIFO=0x11001010`, `0` errors); running just post-boot `LP-11 → DSI_SOFT_RESET → HS` (with `0x0e36` unchanged) immediately flashed **solid BLACK → solid WHITE**!
  - **Double-buffered DRM `ABGR8888` vblank page flips ([scripts/eink_drm_flip.c](../scripts/eink_drm_flip.c)):**
    - `--geom 15`: **ghost square & tearing 100% gone** (razor-sharp `F`, `64×64` square, `4 px` border, diagonal; only a faint 1-px vertical coupling line beneath `F`'s stem).
    - `--comb 15` (`shift = 6 - 2*(sy%4)`) = **laser-straight diagonal** vs `--comb-rev 15` (`shift = 2*(sy%4)`) = **4-px dashed sawtooth** → **`MSB→LSB: 6, 4, 2, 0` 100% proven!**
  - **Built `out/c69-mainline-shim-v18.img`** adding `msm_dsi_host_c69_resync()` (`b = msm_host->ctrl_base - 4`, since `ctrl_base` is `0x5e94004` on 6G v2.4) triggered via `200 ms` delayed work in `onyx_c69_stub_enable()`. (Preserved `v16.img`, `v17diag.img`, `v17.img` untouched.)
  - **3/3 fresh Android→fastboot→RAM boots PASSED** with zero manual pokes (`FIFO=0x11001010`, `95.6–95.7%` HS, `TMO=0`, `CLKOUT=0x0e36`, 1–3 transient `status=6` on reset only, **`0` ongoing errors**): every boot flashed **solid BLACK → solid WHITE** on `--live 15` and stayed **100% untouched WHITE** on `--zero 15`!
  - **🎉 First full mainline Linux UI dashboard card & partial updates ([scripts/eink_ui_demo.c](../scripts/eink_ui_demo.c)):** `--demo 12` rendered crisp inverted `ONYX C69HD / MAINLINE LINUX 6.19.14` header, 5 status rows, progress bar, `1px/2px/4px/8px` checkerboards, and **5 spotless zero-flash 1-bit DU partial updates (`00/05 → 05/05`)** with zero ghosting, zero tearing, `0` new DSI errors, and HV safely OFF between ticks!

## 2026-12-27 — Session 8: Mainline `PM2250` ADC5 (`v19`) & `SMBLite` Charge-Hold Driver (`v20`) Verified Live

- **SoC idle & interconnect audit (on `v18`):**
  - Confirmed `ARM_PSCI_CPUIDLE`, `QCOM_RPMPD`, `INTERCONNECT_QCOM_QCM2290`, `QCOM_SPMI_ADC5`, `QCOM_SPMI_TEMP_ALARM`, `IIO`, `POWER_SUPPLY`, and `QCOM_WDT` are already `=y`.
  - `cpuidle`: `state0` (`ARM WFI`) `2.07 s` vs `state1` (`power-collapse`) `8,434 s` (**99.97% deep sleep**). All 10 thermal zones read `37.9–39.5 °C`.
  - Open power leak noted for later: `interconnect_summary` shows `mas_anoc_snoc` and `mas_bimc_snoc` pinned at `INT_MAX` (`2,147,723,647`).
- **`v19` — `pm4125_adc` (`qcom,spmi-adc5` @ `0x3100`) live first try (DT-only, zero kernel C edits):**
  - Added `pm4125_adc: adc@3100` to [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts) with `ref_gnd` (`0x00`), `vref_1p25` (`0x01`), `die_temp` (`0x06`), `usb_in_v_div_16` (`0x08`), `chg_temp` (`0x09`), `vph_pwr` (`0x83`), `vbat_sns` (`0x84`).
  - Verified live: `vref_1p25 = 1,250,021 µV`, `ref_gnd = 129 µV`, `vbus = 4.81 V`, `vbat = 3.924 V`, `vph_pwr = 3.941 V`, `die_temp = 41.3 °C`, `chg_temp = 57.3 °C` (actively charging with `0x1046=0x01`).
  - Disassembled stock `smblite_lib_chg_disable_vote_callback()` (`0x98f158`) and `smblite_lib_get_prop_batt_status()` (`0x98a540`): confirmed **`0x1046` bit 0** = `CHGR_CHARGING_ENABLE_CMD` (`1`=enable, `0`=disable while leaving `0x1340` `USBIN_CMD_IL` active) and `0x1006 & 0x07` status map (`1..4` = Charging, `0`/`5` = Full).
- **`v20` — Minimal standalone [onyx-c69-smblite-chg.c](../patches/onyx-c69-smblite-chg.c) verified live (RAM-only):**
  - First-try probe: `PM2250 SMBLite ready (0x1046=0x01, charging=1)`; exposed `/sys/class/power_supply/onyx-c69-charger/{online,status,voltage_now,temp,charging_enabled,charge_status_raw}`.
  - **Live `0x1046` bit 0 toggle & 60 s hold test:**
    - Baseline (`en=1`): `Charging`, `1006=0x83 1007=0x19 1046=0x01 1306=0x01 1340=0x00`, `vbat=3.926 V`, `vph=3.953 V`, `vbus=4.805 V`, `chg_t=57.6 °C`, `die_t=41.6 °C`.
    - Disable (`en=0`, `T+1s → T+60s`): `Not charging`, **`1006=0x87 1007=0x00 1046=0x00 1306=0x01 1340=0x00`**, `vbat` relaxed & flattened (`3.871 → 3.860 V`), **`vph=3.965 V` (+105 mV above `vbat` — wall power feeding system directly!)**, `vbus` rose to `4.985 V`, `chg_t` dropped **`57.6 → 54.9 °C` (-2.7 °C)**, `die_t` dropped **`41.6 → 40.0 °C` (-1.6 °C)**.
    - Resume (`en=1`, `+3s`): cleanly returned to `Charging`, `1006=0x83 1007=0x19 1046=0x01`, `vbat=3.926 V`, `vbus=4.806 V`, `chg_t=56.4 °C`.
    - Left tablet in safe hold (`en=0`).
  - Caught & fixed `IIO_VAL_INT` (`1`) return-value bug in `onyx_c69_chg_read_iio()` that made `power_supply/temp` read `0` (fixed in source & compile-verified; ready for next image build).
  - Added [scripts/charge_hold.sh](../scripts/charge_hold.sh) (`3.95 V` disable / `3.75 V` re-enable, `65 °C` `chg_temp` / `75 °C` `die_temp` cutoff, RAM-only log).
- **`v21` / `v22` — Key-only `dropbear` SSH, `usb_shd.c` removed, Wi-Fi tooling & `temp` fix verified live (RAM-only):**
  - Staged Alpine `aarch64` `dropbear` + `dropbearkey`, `wpa_supplicant v2.12.2`, `iw`, `musl` + `DT_NEEDED` closure, `regulatory.db*`, `rmtfs`, `tqftpserv`, `qrtr-lookup`, `charge_hold.sh`, and `udhcpc/default.script` into `.gitignore`d `initramfs` (`6.5M` gzipped); bumped [scripts/dtb_shim.S](../scripts/dtb_shim.S) `image_size` to **`56 MiB`** (`0x03800000`) and packed with empty `--ramdisk` so embedded `CONFIG_INITRAMFS_SOURCE` is the single source of truth.
  - `v21` closed port 23 and served `dropbear` on port 22, catching host UID `1000:1000` inside `cpio`. Fixed with `cpio -o -H newc -R 0:0` + `/etc/shadow` locked `*` → **`v22` verified live:**
    - **Port 23 closed** (`Connection refused`); **key-only `dropbear` SSH on port 22 OK**.
    - **`onyx-c69-charger/temp` = `579` (`57.9 °C`)** — `IIO_VAL_INT` fix verified live!
    - **`charge_hold.sh` auto-started** at boot (`vbat=3.918→3.941 V` logged in `/tmp/charge_hold.log`).
    - **`wlan0` UP (`wcn3990 hw1.0`, `hwcrypto 1`, signed `regulatory.db`)**, **`FACTORY_MAC_MATCH=YES`** (RO `onyxconfig/mac_address`, never logged), **`Power save: on`**, live dual-band scan (**`2.4GHz=5 5GHz=2`**), and `wpa_supplicant v2.12.2` verified runnable.
    - Root-caused `tqftpserv` `-DANDROID` paths: requires `/data/vendor/tmp/tqftpserv` RW dir + `/vendor/firmware/qcom/qcm2290/{wlanmdsp.mbn,bdwlan.bin}` symlinks (baked into [scripts/initramfs_init.sh](../scripts/initramfs_init.sh) for next build).
    - **Live WPA2 + DHCP + Wi-Fi SSH verified:** `wpa_supplicant v2.12.2` associated cleanly on **5 GHz (`5745 MHz`, `VHT-MCS 9`, `80 MHz`, `390.0 Mbit/s` RX, `-43` to `-55 dBm`, `Power save: on`)**, `udhcpc` obtained lease & default route (`0%` loss, `0.817 ms` min RTT), and **key-only `dropbear` SSH worked directly over `wlan0`**.

### 2026-12-27 (cont.) — `v23` `MXO4300` Idle Sleep, 5 GHz Wi-Fi Benchmarks & Pre-eMMC Audit
- **5 GHz Wi-Fi benchmarks (`v22`, `5745 MHz`, `-56 dBm`, `433.3 Mbit/s` PHY):**
  - Latency (`0%` loss): `power_save ON` = `1.06/64.0/116.9 ms`; `power_save OFF` = **`0.72/1.07/1.22 ms` (`0.097 ms` jitter)**; gateway `1.24 ms` avg; internet `1.1.1.1` `23.9 ms` avg.
  - Raw TCP (`128 MiB`): **RX `29.97 MiB/s` (`239.8 Mbit/s`)**, **TX `39.83 MiB/s` (`318.6 Mbit/s`)**.
- **`charge_hold.sh` auto-trip verified live:** hit `3.9509 V` → `disable(vbat_high)` → `vbat=3.878 V`, `vph_pwr=3.982 V`, `chg_temp=57.4→55.1 °C`, `die_temp=41.5→40.3 °C`.
- **`v23` (`out/c69-mainline-shim-v23.img`, `21M`, RAM-only):**
  - Wired `vdd1v8-supply = <&pm4125_l18>;` on `panel@0` (removed `regulator-always-on;` from `pm4125_l18`), implemented full `MXO4300` power-down in `onyx_c69_stub_unprepare()` (`GPIO 82/39/37/98=0` + `regulator_disable(vdd1v8)`), and added `blank 0 → 4` auto-sleep in [scripts/initramfs_init.sh](../scripts/initramfs_init.sh).
  - Booted 100% autonomously: `charge_hold.sh` cut charging at `0.74 s`, `MXO4300` + `l18` + `l5` + `dsi0vco_clk` slept at `0.80 s`, `wlan0` came up automatically with matching factory MAC and `power_save on`.
  - **Cold sleep → wake → `eink_test --live 15 1` → sleep:** `chip_id=0x43402b41 (DONE=1 FAIL=0)`, `DCS [3a 07] OK`, `CLKOUT=0x00000e36`, `pwrgood OK at 11 ms`, **user-confirmed solid BLACK → solid WHITE**, then re-slept cleanly (`l18=disabled`, `l5=disabled`).
  - Settled idle temps (at `uptime=197 s`, charging held OFF): **`chg_temp=53.1 °C`** (down `-4.5 °C` vs `57.6 °C` charging), **`die_temp=38.0 °C`** (down `-3.6 °C` vs `41.6 °C`), `vbat=3.876 V`, `vph_pwr=3.984 V`, `vbus=5.000 V`.
- **Full pre-eMMC SoC audit findings:**
  - `cpuidle`: `state1` (`cpu-sleep-0`) = **`99.5%` residency** (`194.9 s` vs `0.93 s` WFI).
  - **Major leak found:** unused `59a0000.iommu` (Adreno GPU SMMU) times out (`-110`), blocking `sync_state` on `1400000.clock-controller`, `1900000.interconnect`, `4480000.interconnect`, and `interconnect-mmnrt` — pinning `mas_anoc_snoc`/`mas_bimc_snoc`/`mas_qup_0`/`mas_sdcc_1/2`/`mas_usb3_0`/`mas_crypto_core0`/`slv_snoc_cnoc` at **`2,147,483,647` (`INT_MAX`)**!
  - `disp_cc_pll0` (`768 MHz`) & `disp_cc_mdss_mdp_clk` (`192 MHz`) still count `1` while `mdss_gdsc` is `off-0`; `clk_ignore_unused` / `pd_ignore_unused` still on `cmdline`.
  - Missing/unported optional items: `pon@800` `reboot-mode`, `CONFIG_ZRAM`, `focaltech@08` touch DT, `qpnp-qg-lite` fuel gauge, `onyx_hall` (`GPIO 34`), `TPS6518x` daemon/driver, WBF greyscale, persistent eMMC rootfs, `/dev/watchdog0` feeder.

- **`v24` / `v25` — `sync_state=1`, `INT_MAX` ICC pin fixed, `pon@800` `reboot-mode`, and `clk/pd_ignore_unused` removed (RAM-only):**
  - Disabled unused `&gpu`, `&gpucc`, `&adreno_smmu` (`59a0000.iommu`), `&camss`, and `&venus` in [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts) → **all 8 `state_synced` flipped to `1`**, `-110` timeout vanished, and **every `2,147,483,647` (`INT_MAX`) interconnect floor dropped to `0` (or active `usb`/`pmu` votes)**.
  - Added `compatible = "qcom,pm8998-pon"; mode-bootloader = <0x2>; mode-recovery = <0x1>;` under `pon@800` → **verified direct `mainline → fastboot` (`SYS_reboot` `RESTART2` `"bootloader"`) in 12 s without Android or buttons!**
  - Removed `clk_ignore_unused pd_ignore_unused` from `chosen.bootargs` (`v25`) → booted cleanly on try 1, powered off **`hlos1_vote_mm_snoc_mmu_tbu_nrt/rt`** and **`hlos1_vote_turing_mmu_tbu0`** (`gcc_usb30_prim` is the only non-CPU domain left `on`), `wlan0` auto-UP, `l18`/`l5` disabled, `chg_temp=52.5–52.6 °C` (down **`-5.1 °C`** vs `57.6 °C` charging), `die_temp=37.5–37.6 °C` (down **`-4.1 °C`** vs `41.6 °C`), SoC thermals **`36.0–37.9 °C`**.

- **2026-12-28 — Overnight `v25` soak test & persistent Alpine `3.25.1` `aarch64` on `PARTLABEL=userdata` (`v26`, `boot_a` untouched!):**
  - **11.7 h accidental overnight soak (`v25`):** `42,096 s` uptime, zero crashes/errors, `68 MiB` used / `1,599 MiB` avail, settled wall-power idle **`chg_temp=49.4 °C`**, **`die_temp=34.3 °C`**, SoC zones **`32.9–35.1 °C`**. Unplugged battery draw: `3.778 → 3.759 V` (**`-19 mV` over 3 h 28 m**, `die_temp=33.2–33.8 °C`).
  - **Overnight bug caught & fixed in [scripts/charge_hold.sh](../scripts/charge_hold.sh):** PM2250 `chg_temp` returns a **`377500 m°C` (`377.5 °C`)** sentinel when USB is offline! Fixed to only trust `chg_temp` when `online == 1` and `< 150 °C`; added **2-strike `<= 3.50 V` clean `poweroff`** while discharging and `EXIT/TERM/INT` `trap` re-enabling charging (unless over-temp latched).
  - **Slot status verified in `fastboot getvar all`:** **`current-slot:a`, `slot-retry-count:a:6`, `slot-successful:a:yes`**, **`slot-retry-count:b:0`, `slot-successful:b:no`** — confirming we must **never switch to `boot_b`** (untested `_b` firmware)! Updated [docs/MAINLINE_PLAN.md](MAINLINE_PLAN.md) accordingly.
  - **Installed Alpine Linux `3.25.1` `aarch64` (`49` packages, `38.4 MiB` used / `8.0 GiB` free)** onto `PARTLABEL=userdata` (`ext4`, label `onyx-root`, `noatime,commit=60`, `tmpfs` `/tmp` `128M` & `/var/log` `32M`), with persistent `dropbear` ED25519 host key, `wpa_supplicant` auto-connect, `chronyd` NTP (synced UTC & `hwclock -w`), `rmtfs -r -P` + `tqftpserv`, factory MAC, `power_save on`, hardened `charge_hold.sh`, `watchdog -t 5 -T 30 /dev/watchdog0`, and `MXO4300` + `l18`/`l5` idle sleep.
  - **Built & RAM-booted `v26` (`out/c69-mainline-shim-v26.img`, `21M`, `boot_a` untouched!):** added `root=PARTLABEL=userdata` `switch_root` (with safe fallback to RAM shell/SSH if missing) in [scripts/initramfs_init.sh](../scripts/initramfs_init.sh). Fixed OpenRC `need net` skipping `dropbear` and `chronyd` by launching both directly in `/etc/local.d/10-c69-hw.start`.
  - **Verified live on `v26`:** autonomous boot straight into Alpine `3.25.1`, persistent key-only SSH on both `usb0` and 5 GHz `wlan0` (`390 Mbit/s`, `power_save on`), NTP clock synced, `watchdog0` fed, `charge_hold.sh` active, `l18`/`l5` disabled!

  - **🎉 Standalone `boot_a` flash & cold boot verified live (`out/c69-mainline-shim-v26.img`, `0.701 s` flash):**
    - Pre-flash checks passed: `PARTLABEL=misc` (`/dev/mmcblk0p42`) first 2 KB = **`0` non-zero bytes** (no `boot-recovery`), `panic=10` live, `backup/boot_a.img` SHA-256 verified, fastboot button combo verified live.
    - Slot flags: BEFORE `current-slot:a, retry-count:a:6, successful:a:yes` → AFTER `fastboot flash boot_a`: **`retry-count:a:7, successful:a:no`** (`boot_b` untouched at `retry-count:b:0, successful:b:no`).
    - **`fastboot reboot` cold-booted straight into Alpine `3.25.1` on internal `HS400` eMMC in 14 seconds** (no `fastboot boot`, no manual steps!): `wlan0` 5 GHz (`390.0 Mbit/s`, `power_save on`), persistent `dropbear` SSH key, `rmtfs -r -P`, `tqftpserv`, `chronyd`, `charge_hold.sh`, `watchdog0`, and `l18`/`l5`/`MXO4300` asleep (`disabled`).
  - **Slot A marked successful (`qbootctl-0.2.2-r1`):**
    - Confirmed retry countdown was real (`7 → 6 → 5` across unmarked boots).
    - Backed up both primary & backup GPT headers (`32 KiB` each, `EFI PART` valid) locally to `backup/`.
    - Read-only `qbootctl` matched `fastboot getvar all` (`_a`: Active=1, Successful=0, Bootable=1; `_b`: Active=0, Successful=0, Bootable=1).
    - Ran **`qbootctl -m a`** (`RC=0`, no `-i` needed, never touched `-s`) → confirmed in `fastboot getvar all`: **`current-slot:a`, `slot-successful:a:yes`, `slot-retry-count:a:5`, `slot-unbootable:a:no`**, with slot B completely unchanged (`0 / no / no`).

  - **Kernel `TPS6518x` HV shutoff guard (`v27` → `v28`, flashed to `boot_a`) & live-stats dashboard:**
    - Added [patches/onyx-c69-tps6518x.c](../patches/onyx-c69-tps6518x.c) + [patches/misc-kconfig-makefile.patch](../patches/misc-kconfig-makefile.patch) + `tps6518x: e-ink-pmic@68` under `&i2c1` (`wakeup=46`, `pwrgood=47`, `vcom-ctrl=48`, `v3p3=99`, `vdd1v8-supply = <&pm4125_l18>;`).
    - Caught on `v27` that reading/writing `I2C0 0x68` while `fb0/blank=4` (`l18=disabled`) returned `-110`; added refcounted `tps_bus_hold()`/`tps_bus_release()` in `v28` so `l18` still sleeps (`disabled`, `users=0`) when idle while every `/dev/tps6518x` op succeeds with **zero `-110` errors**.
    - Verified live on `v28`: `blank=4` read (`rev=0x66 vcom=0xa4 reg01=0x00 pg=0`), `kill -9` mid-HV-ON → `active=0 reg01=0x00 pg=0`, `5 s` hard max-on timeout → `HV max-on timeout (5000 ms) — forcing shutoff` (`timeouts=1`), and exclusive single-opener `-EBUSY`.
    - Built [scripts/eink_dashboard.c](../scripts/eink_dashboard.c) using `/dev/tps6518x` exclusively (zero direct `I2C`/`GPIO` HV access): live Alpine version, kernel, uptime, RAM, eMMC root, slot-A status, 5 GHz IP/bitrate/dBm/PS, battery bar (`3.50–4.20 V`, `3.95 V` hold tick), PMIC mode, `chg_temp`/`die_temp`, and UTC timestamp.
    - Installed to `/usr/local/bin/eink_dashboard`, enabled auto-run on boot after NTP sync + `crond` every 5 minutes, flashed `out/c69-mainline-shim-v28.img` to **`boot_a`** (`0.706 s`), ran `qbootctl -m a`, and confirmed in `fastboot getvar all`: **`current-slot:a, slot-successful:a:yes, slot-retry-count:a:6`**, slot B untouched (`0 / no / no`).

- **2026-12-28 — `v28` idle baseline, reproducible builder & upgrade to standalone Linux `7.3.11` LTS (`c69-7.3`):**
  - **`v28` (`6.19.14`) 6-hour unplugged idle:** `5 h 55 m` uptime, load `0.00`, `70 MiB` used, no deferred devices, **`99.94%` `cpu-sleep-0`** (`21,272.4 s` vs `12.0 s` `WFI`), `l18=disabled (0)`, `l5=disabled (0)`, battery dropped **`~24 mV` over `3 h 50 m` (`~6.3 mV/hr`)** with ~46 cron dashboard refreshes (`die_temp=36.2 °C`, SoC `34.4–36.3 °C`). Caught that `dsi_err_worker: status=6` (`DLN0_PHY | FIFO`) fires **only** in the ~`240 ms` window between `DCS [3a 07]` and post-enable DSI0 resync.
  - **Step 0 baseline (`main` @ `ea37eee`, tag `v28-6.19.14`):** saved `backup/v28_baseline/` locally (`.gitignore`d). Added [scripts/build_kernel.sh](../scripts/build_kernel.sh) (single command: patches, `olddefconfig`, `Image` + DTB, shim, RAM-test boot image — never flashes). Clean rebuild from fresh `v6.19.14` archive produced a **byte-identical DTB** (`49,481` bytes), identical `Image` length (`46,320,128` bytes), and RAM-booted cleanly matching `v28`.
  - **Step 1 audit on `v7.3.11` LTS (`c69-7.3` worktree, 7 atomic commits exported to `patches/7.3/`):**
    - Verified `7.3.11` is officially **Longterm (LTS)** on `kernel.org/releases.html` (promoted 2026-12-22, projected EOL Oct 2028; homepage banner still showed `stable`).
    - **Kept (needed):** `SWAP_GRB` (`dsi_host.c:850-851` still hardcodes `SWAP_RGB` / `0`), `pm4125` `adc@3100` & `pon@800` reboot-mode (absent in `7.3.11`'s `pm4125.dtsi`), `SMBLite` charger (`qcom_smbx.c` only matches `pmi8998`/`pm660`), stub panel (`v=20/2/20`), and `/dev/tps6518x` guard (updated deprecated `system_wq` → `system_percpu_wq`).
    - **Upstream `drivers/regulator/tps65185.c` rejected:** never reads `REVID` (`0x10`), no `V3P3`-first / `UPSEQ` / `DWNSEQ` sequencing, holds `wakeup_gpio` HIGH & `vin` enabled permanently, and has no crash/`SIGKILL`/`5 s` timeout/shutdown/suspend shutoff.
    - **Kept (workarounds to test removing later):** `t_clk_post`/`t_clk_pre` override (`0x0e`/`0x36`), stock video timing writes, and post-enable DSI0 resync.
    - **Dropped (obsolete):** `dsi-host-c69-v16diag.patch`, `dsi-phy-14nm-c69.patch` (`qcom,dsi-stock-phy-timings`), and unused `qcom,dsi-no-bllp-power-stop` hunk.
    - Enabled **`CONFIG_QCOM_STATS=y`** (`configs/c69-7.3.config`, sanitized); `olddefconfig` confirmed `CPU_IDLE`, `ARM_PSCI_CPUIDLE_DOMAIN`, `QCOM_RPMPD`, `INTERCONNECT_QCOM_QCM2290`, `QCOM_SPMI_ADC5`, `ATH10K_SNOC`, `DRM_MSM_DSI_14NM_PHY`, `QCOM_WDT`, `QCOM_RPM_MASTER_STATS` all `=y`. Audited `rpm_master_stats` as safe read-only (`0x45f0150` stride `0x1000`, no overlap with `apss_mpm@1b8`) — DT node deferred for later.
  - **Step 2 RAM-boot verification (`7.3.11` `out/c69-mainline-shim-7.3.11-test.img`, `Image: 47.27 MiB`):**
    - Ported double-buffered DRM `ABGR8888` test tool to `/dev/tps6518x` exclusively as [scripts/eink_verify.c](../scripts/eink_verify.c) (fixed white clear + `600 ms` wake wait).
    - **3/3 fresh boots** passed `--live 15` (solid BLACK → WHITE) + `--zero 15` (untouched WHITE), exact HV-off DSI0 registers (`DSI_CTRL=0x133`, `STATUS0=0x11001010`, `VID_CFG0=0x9130`, `VID_CFG1=0x4000`, `LANE_STATUS=0x1f0c`, `HS_TIMER=0x3fd08`, `CLKOUT=0x0e36`), **0 ongoing DSI errors**. `--geom 15` visually crisp (4 px border, upright **F**, 64×64 square, 2 px diagonal); `--partial 15` ran cleanly (`rc=0`, HV OFF).
    - `/dev/tps6518x` guard passed `-EBUSY`, `kill -9` (`active=0 reg01=0x00 pg=0`), and `5 s` timeout (`timeouts=1`).
    - Wi-Fi (`5745 MHz`, `-46 dBm`, `390.0 Mbit/s`, `power_save: on`, factory `MAC: MATCH`), NTP (`0.000004 s`), `watchdog0`, `SMBLite` bypass (`charging_enabled=0` → `1046=0x00`, `1340=0x00`, `vph=3.892 V`), `charge_hold.sh` (`3.75–3.95 V` / `3.50 V` shutdown), and `rb_bl` (~16 s) all verified live.
    - **`pm_genpd_summary` & `qcom_stats` (unplugged):** all display, media, MMU, LPI, `mx`, and `mdss_gdsc` domains **`off-0` / `suspended`**; **`gcc_usb30_prim` stays `on`** (`4ef8800.usb` active from built-in `g_ether`) and `qcom_stats/{vlow,vmin}` = `Count: 0` (`Client Votes: 0x81838183`, expected while `g_ether` stays active and `cluster_pd` is deleted in DTS).
  - **Step 3 `boot_a` flash, cold boot & repeatable updater (`f4ea60d`, pushed to `origin/c69-7.3`):**
    - Flashed `out/c69-mainline-shim-7.3.11-test.img` to **`boot_a` only** (`0.733 s`; slot B untouched `0/no/no`), cold-booted straight into `7.3.11-00007-g9056b544a250` in `28 s`, refreshed `eink_dashboard` (`l18`/`l5` returned `disabled`), marked **`qbootctl -m a`** (`SLOT _a: Active=1, Successful=1, Bootable=1`).
    - Added [scripts/update_kernel_73.sh](../scripts/update_kernel_73.sh) (queries `kernel.org/releases.json`, rebases `c69-7.3`, builds RAM-test image, never flashes; `--check` verified live).
    - **Pending tag:** tag **`v7.3.11-base`** after the overnight unplugged `7.3.11` battery soak passes.

- **2026-12-29 — `cluster_pd` + `rpm_master_stats` + Wi-Fi-first USB sleep (`0008`, `11 h 33 m` overnight soak passed!):**
  - **Live USB finding:** unbinding `4e00000.usb` (`g_ether`) **and** setting `4ef8800.usb/power/control=auto` immediately collapses `gcc_usb30_prim` to `off-0` and gates `gcc_usb30_prim_master_clk` (`133.3 MHz`) and `mock_utmi_clk` (`19.2 MHz`) to `0`.
  - **Patch `0008` (`a0cdcfb16`):** restored `cluster_pd` + `cpu_pd0..3` `power-domains` from `agatti.dtsi` and added read-only `rpm_master_stats` slices (`0x45f0150`, stride `0x1000` inside `&rpm_msg_ram`).
  - **11 h 33 m unplugged overnight RAM soak (`41,580 s`, `7.3.11-idle-test`):**
    - Zero crashes, zero timeouts, load `0.00`, `79 MiB` used / `1,586 MiB` avail, **`142`** clean E-Ink dashboard refreshes (`l18`/`l5` `disabled`, `active=0 pg=0 timeouts=0`, `337` transient `status=6` lines ≈ `2.4`/wake, 0 ongoing).
    - **`cpu0` `cpu-sleep-0`:** `41,531.4 s` (**`99.88%`**).
    - **`cluster_pd` `S0`:** **`41,005.5 s` (`98.62%`, `192,412` entries)**.
    - **`APSS` XO shutdown:** **`40,349.6 s` (`97.04%`, `167,304` entries)**.
    - **`MPSS` XO shutdown:** **`41,223.7 s` (`99.14%`, `13,003` entries)**.
    - **`4ef8800.usb` / `gcc_usb30_prim`:** **`suspended` / `off-0`**.
    - **Temperatures:** `die_temp=34.1 °C` (**`-2.1 °C`** vs `v28`'s `36.2 °C`), SoC zones **`33.2–34.1 °C`** (**`-2.2 °C`**).
    - **Battery:** `3.689 V` in morning (`vbat_sns=3.684 V`, `vph=3.679 V`; note exact unplugged `T=0` wasn't captured, `3.765 V` was ~25 min before unplugging, rough estimate ~`6.6 mV/hr` near the steeper Li-Po knee).
    - **`qcom_stats/{vlow,vmin}`:** still `Count: 0` (`Client Votes: 0x82838283` active; `APSS` & `MPSS` already achieve `97–99%` XO shutdown).
  - **Safe Wi-Fi-first USB sleep:** installed `/usr/local/bin/usb_sleep` and `/usr/local/bin/usb_on` on persistent rootfs; updated `/etc/local.d/10-c69-hw.start` to run `usb_sleep` **only after `wlan0` gets an IPv4 lease** (keeping `g_ether` as fallback if Wi-Fi fails).
  - **Flashed to `boot_a` & tagged `v7.3.11-base`:** flashed `out/c69-mainline-shim-7.3.11-idle-test.img` to **`boot_a` only**, cold-boot verified, marked `qbootctl -m a`.

- **2026-12-30 — Fix HS-only `dwc3` USB gadget bug (`0009`: `qcom,select-utmi-as-pipe-clk;`) for 24×7 USB-tether mode:**
  - **Root cause:** disabling `&usb_qmpphy` without `qcom,select-utmi-as-pipe-clk;` on `&usb` left `QSCRATCH GENERAL_CFG` (`0x04ef8808`) at `0x00000004` (`PIPE_UTMI_CLK_SEL=0`, `PIPE3_PHYSTATUS_SW=0`). As a result, `DEPCMD(0)` hung at `0x00000401` (`CMDACT=1 | SETEPCONFIG`), `dwc3` logged `failed to enable ep0out`, and `dwc3_gadget_enable_irq()` was never reached — preventing enumeration on cold boot or hotplug whenever ABL didn't leave those bits set.
  - **Fix (`patches/7.3/0009-arm64-dts-qcom-onyx-c69-select-UTMI-as-PIPE-clock-fo.patch`):** added `qcom,select-utmi-as-pipe-clk;` under `&usb` (`GENERAL_CFG` → `0x0000000d`). Verified live with OpenWrt `cdc_ether` (`172.16.42.2` ↔ `172.16.42.1`, **`1.055 ms`** LAN ping, **`21.0 ms`** internet, `remoteproc0=offline`, Wi-Fi RF rails `l7`/`l10`/`l22` all `disabled`).
  - **Flashed to `boot_a` & cold-boot verified:** flashed `out/c69-mainline-shim-7.3.11-usb-fix.img` to **`boot_a` only**, confirmed `0525:a4a2` enumerates on cold boot with zero `ep0out` errors, and marked `qbootctl -m a`.

## Next Session Resume Checklist
1. **Optional display cleanup (RAM tests):** test removing `0002` (`t_clk_post/pre`) and `0003` (stock vid timing writes + DSI0 resync) one at a time on `7.3.11`.
2. **Interactive E-Ink features:** `focaltech@08` touch DT (`GPIO 80/71/41` w/ idle power-gating), `onyx_hall` (`GPIO 34`), `758×1024` display bridge (local factory WBF `/lib/firmware`, never committed) for KOReader, terminal, and app drawer.
3. **Optional tweaks & personal split:** `CONFIG_ZRAM`, `qpnp-qg-lite` SoC coulomb counter, trim unused defconfig drivers (`Image` shrink), and keep personal dashboard tweaks in a separate repo/branch.
