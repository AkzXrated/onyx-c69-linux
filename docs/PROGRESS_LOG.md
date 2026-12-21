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
  - **Brute-force swizzle-agnostic test (`0x00FFFFFF`/`0x00000000` checkerboard, direct DRM `ABGR8888`, `V3P3_EN` + HV ON, `msync` + `DIRTYFB`, `err_count=2`):** screen stayed **100% motionless**, proving `MXO4300` is not yet decoding/outputting our `DSI0` stream (top remaining suspects: `DSI0_FIFO_STATUS=0x11551010`, `byte0_intf_clk` = `32.12 MHz` vs `/2`, `EOT_PACKET_CTRL` / `hdisplay=301`).
- Full technical handoff updated in [docs/DISPLAY_STATUS.md](DISPLAY_STATUS.md).

## Next Session Resume Checklist
1. **E-Ink display — live TWRP register diff (decisive next step):** Boot working **TWRP 11** in RAM once and dump live working `DSI0_CTRL @ 0x5e94000`, `DSI0_PHY @ 0x5e94400`, `DPU INTF1 @ 0x5e6b800`, `SSPP0 @ 0x5e05000`, `TPS6518x 0x00..0x10`, and `MXO4300` GPIO levels; diff side-by-side against mainline `v10` (paying special attention to `DSI0_FIFO_STATUS = 0x11551011`). Also add `bias-pull-up` on `gpio47` (`pwrgood`) in [dts/qcs2290-onyx-c69.dts](../dts/qcs2290-onyx-c69.dts).
2. **Hardware Recovery & Fastboot key shortcuts:** Re-verify `abl_a` `GetBootIntoModeRecovery` timing (Power hold + 5× tap) alongside the already-verified Fastboot combo (Center hold ≥ 10 s after power-on) so both recovery paths are reliably documented.
3. **Wi-Fi association (Issue #1):** Bake static `rmtfs`, `tqftpserv`, `qrtr-lookup`, `regulatory.db*`, and Alpine `iw` + `wpa_supplicant` + `dropbear` into the bring-up `initramfs` (RAM-only `fastboot boot`) and verify `wlan0` association + DHCP + runtime MAC from `onyxconfig/mac_address`.
4. **Power & charging safety (Issue #4):** Investigate `pm2250` SPMI charger/VADC monitoring & charge-disable control for safe continuous wall-power use.
5. **Internal eMMC rootfs:** Only after items 1–4 pass in RAM, plan the **internal eMMC (`mmcblk0`)** **Alpine `aarch64` / Nura (formerly postmarketOS)** rootfs layout (keeping `modem_a`, `onyxconfig`, `persist`, `dtbo_a/b`, and all `xbl_*`/`abl_*`/`tz_*`/`rpm_*` partitions untouched).
