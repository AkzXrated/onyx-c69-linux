# Hardware Reference — Onyx Boox `C69_M_STAR`

All details below were verified directly on live hardware (Android 11 ADB + RAM-booted TWRP 11 root shell + decompiled `/sys/firmware/fdt` + `dtbo`). Identifying values (serial number, MAC address) are intentionally omitted.

## Identity & Bootloader

| Field | Value |
| --- | --- |
| Model / Device | `C69_M_STAR` (`ONYX`) |
| Board / DT Compatible | `qcom,scuba-idp`, `qcom,scuba-iot`, `qcom,idp` (`msm-id = <0x1d9 0x10000 0x1da 0x10000>`, `board-id = <0x22 0x00>`) |
| Fastboot Product / Variant | `bengal` / `QCS EMMC` (`hw-revision: 10000`, `kernel: uefi`) |
| Stock Firmware | `2023-07-20_17-44_3.2.2-bridge_1d80e860a` (Android 11, API 30, patch `2021-08-05`) |
| Stock Kernel | `4.19.157-perf-g2cab36474b66-dirty` (`aarch64`, gzip-compressed ARM64 `Image` 33 MB) |
| Bootloader State | `unlocked:yes`, `secure:no`, `flash.locked=0`, `verifiedbootstate=orange` |
| Slot Layout | A/B (`slot-count: 2`), active `a`, dynamic `super` (4 GiB) |
| Boot Image Header | v2, pagesize `4096`, kernel load `0x00008000`, ramdisk `0x01000000`, tags `0x00000100`, dtb `0x01f00000` |
| Reserved Splash RAM | `cont_splash_region@5c000000` (`reg = <0x0 0x5c000000 0x0 0xf00000>`, 15 MiB) |

## SoC, CPU, RAM & Storage

| Subsystem | Live Value |
| --- | --- |
| SoC Family | Qualcomm Scuba IoT / QCS2290 (`bengal` / mainline `qcm2290` / `agatti`) |
| CPU | 4× `aarch64` (`implementer 0x51`, `part 0x801`, `variant 0xa`, `rev 4`) |
| CPU Frequencies | `300000 614400 864000 1017600 1305600 1420800 1612800 1804800 2016000` kHz |
| CPU Features (HW Crypto) | `fp asimd evtstrm aes pmull sha1 sha2 crc32 cpuid` |
| RAM | `MemTotal: 1,817,196 kB` (~1.73 GiB usable of 2 GB LPDDR4X) |
| Internal eMMC | `sdhci@4744000`, `MMC16G` (`manfid 0x32`, `oemid 0x0101`, date `06/2023`), `30,670,848` sectors (~14.62 GiB) |
| eMMC Health | `life_time = 0x01 0x01` (0–10% wear), `pre_eol_info = 0x01` (Normal) |
| MicroSD Slot | `sdhci@4784000` (`mmcblk1`) |
| Live Crypto Check | 64 MB `dd | sha256sum`: **0.64 s real** (`0.12 s` user / `0.50 s` sys) |

## Connectivity, USB & Power

| Subsystem | Live Value |
| --- | --- |
| Wi-Fi | DT compatible `qca,wcn3990`; Android module `qca_cld3_wlan.ko` (8.2 MB); Wi-Fi 5 (802.11ac, 5 GHz, 433 Mbps link) |
| WLAN Firmware | Stored on `modem_a` (`/image/wlanmdsp.mbn`, `bdwlan.*`); symlinked in `/vendor/firmware/wlan/qca_cld/` |
| Bluetooth | Paired with WCN39xx (`qcom,wcn-btfm = <0x01>`) |
| USB Controller | `ssusb@4e00000` (`snps,dwc3`, `maximum_speed: super-speed`) |
| Main PMIC | `qcom,pm2250-spmi` (`qpnp-smblite` charger, `qpnp,qg` fuel gauge) |
| Battery | `5767524_ONYX_C69_Ganfeng_3000mAH_PM4125`, `charge_full = 3,012 mAh`, `charge_full_design = 2,983 mAh` (~100% health) |
| Charge Control Sysfs | Stock: `/sys/class/power_supply/battery/input_suspend` (0/1), `charge_control_limit`, `constant_charge_current_max` (2.1 A), `recharge_soc`, `set_ship_mode`. Mainline (`v20`): `/sys/class/power_supply/onyx-c69-charger/charging_enabled` toggles `SMBLite` `0x1046` bit 0 while keeping `USBIN_CMD_IL` (`0x1340`) = `0x00` so wall power feeds `VPH_PWR` directly; `pm4125_adc` (`adc@3100`, `qcom,spmi-adc5`) provides `vbat_sns`, `vph_pwr`, `usb_in_v_div_16`, `chg_temp`, and `die_temp`. |
| Frontlight | **Not populated** (`lm3630a @ 0x38` on I2C1 fails probe with `-107`) |
| Early UART | `ttyMSM0,115200n8`, `earlycon=msm_geni_serial,0x4a90000` |

## Key Buses & Peripherals (from `live_fdt.dts` & `dtbo`)

| Bus / Controller | Address / Node | Connected Devices |
| --- | --- | --- |
| `qupv3_se0_i2c` | `i2c@4a80000` | (platform default) |
| `qupv3_se1_i2c` (`i2c-0`) | `i2c@4a84000` | **`mxo4300@40`** (Lattice MachXO3-4300 FPGA), **`tps6518x@68`** (TI E-Ink PMIC, `revId=0x66`) |
| `qupv3_se2_i2c` (`i2c-1`) | `i2c@4a88000` | **`focaltech@08`** (`fts_ts` touch, chip `0x54360402`, coords `1072×1448`), `lm3630a@38` (absent) |
| `tlmm` | `pinctrl` (`qcom,scuba-pinctrl`) | See GPIO table below |
| `sdhc_1` / `sdhc_2` | `4744000` / `4784000` | Internal eMMC / external MicroSD |
| `usb0` | `ssusb@4e00000` | USB-C (`dwc3`) |
| `dispcc` / `gcc` / `gpucc` | `qcom,scuba-{dispcc,gcc,gpucc}` | Clock controllers |

### Verified GPIOs (TLMM offsets from DTBO)

| Peripheral | Signal | TLMM GPIO |
| --- | --- | --- |
| `tps6518x@68` | `pwrgood` | `0x2f` (47) |
| `tps6518x@68` | `vcom_ctrl` | `0x30` (48) |
| `tps6518x@68` | `wakeup` | `0x2e` (46) |
| `tps6518x@68` | `v3p3` (powerup) | `0x63` (99) |
| `mxo4300@40` | `fpga_12v_core_en` | `0x62` (98) |
| `mxo4300@40` | `reset` | `0x27` (39) |
| `mxo4300@40` | `program_enable` | `0x1c` (28) |
| `mxo4300@40` | `standby` | `0x25` (37) |
| `dsi_epdc_cmd` | `te` | `0x51` (81) |
| `dsi_epdc_cmd` | `reset` / `sec-reset` | `0x52` (82) |
| `focaltech@08` | `irq` | `0x50` (80) |
| `focaltech@08` | `rst` | `0x47` (71) |
| `focaltech@08` | `vcc-ctrl` | `0x29` (41) |
| `onyx_hall` | `irq` | `0x22` (34) |
| `onyx_vsys` | `enable` | `0x36` (54) |

## Input Devices

| Node | Driver | Keycodes / Notes |
| --- | --- | --- |
| `/dev/input/event0` | `qpnp_pon` | `0x74` (`KEY_POWER`) |
| `/dev/input/event1` | `onyx-misc` | `0x8f` (Home/Back) |
| `/dev/input/event2` | `onyx-hall` | Magnetic lid sensor |
| `/dev/input/event3` | `gpio-keys` | `0x68` (`KEY_PAGEUP`), `0x6d` (`KEY_PAGEDOWN`) |
| `/dev/input/event4` | `fts_ts` | Multi-touch digitizer (`1072×1448` over `758×1024`) |

### Hardware Button & Recovery Logic (verified by disassembling `abl_a.img`!)
- `vol_up` (TLMM GPIO `0x60`) is marked `status = "disabled"` in `live_fdt.dts`.
- `pm2250` `qpnp-power-on`:
  - `kpdpwr` = `KEY_POWER` (`0x74`), `s1-timer = 6.72 s` + `s2-timer = 2.0 s` (`s2-type = 4` → **~8.7 s hold triggers hardware reset**).
  - `resin` = `KEY_BACK` (`0x9e`, center key under the screen).
- **Hardware Fastboot combo — VERIFIED LIVE on 2026-12-19!**
  1. From powered off, **hold Center (`resin`)**, press **Power** just until it turns on (~3 s), **release Power**, and **keep holding Center for ≥ 10 s** (`100` ticks × `100 ms` inside `abl_a`'s `BootIntoMode`).
  2. **Important:** the E-Ink panel stays frozen on the **Star Education splash screen** (fastboot does not refresh E-Ink!). Check `fastboot devices` on the PC — it enumerates as **`18d1:d00d`** (`unlocked: yes`).
  - *(Note: `abl_a` also has a `5.0–9.9 s` branch for `BootIntoDload` / EDL 9008 when the warm/reset flag `[0x5a284]` is non-zero; holding ≥ 10 s ensures `Fastboot` / `Recovery`.)*
- **Exact `abl_a` (`LinuxLoader` PE/ARM64) boot-mode state machine:**
  - `Power + Page Up` and `Power + Page Down` boot normally (verified live 2026-12-19).
  - **Fastboot / EDL (`BootIntoMode`, keys `0x02` / `0x08` — Center button `resin`!):** `≥ 10.0 s` → `BootIntoFastboot` (verified live!); `5.0–9.9 s` with `[0x5a284] != 0` → `BootIntoDload` (EDL 9008).
  - **Recovery (`GetBootIntoModeRecovery`, key `0x102` = Power button):** Hold `3.0–9.9 s` inside `abl` (sweet spot ~6–7 s total, before ~8.7 s PMIC reset), release, then `5×` press/release (`≤ 2.0 s` per edge). *(Did not trigger in live test; hardware Fastboot via Center button is the reliable entry point — from Fastboot you can `fastboot boot recovery.img` anytime!)*
  - **Auto-fallback:** `abl` also enters Fastboot automatically if no bootable slot is found (`No bootable slots found enter fastboot mode`).
  - **Last-resort unbrick:** Qualcomm **EDL 9008** mode (`Qcm2290_ddr_fhprg.elf` reported working on MobileRead).

## Key Partition Sizes (`fastboot getvar all`)

> **Partition preservation rule:** Even when replacing stock Android OS partitions (`super` / `userdata`) with Linux on internal eMMC (`mmcblk0`), keep **`modem_a`**, **`onyxconfig`**, **`persist`**, **`dtbo_a/b`**, and all **`xbl_*` / `abl_*` / `tz_*` / `rpm_*`** bootloader partitions completely intact. They are required for booting, Wi-Fi/modem firmware, and factory VCOM calibration.

| Partition | Size | Notes |
| --- | --- | --- |
| `boot_a` / `boot_b` | 96 MiB (`0x6000000`) | Identical on stock. **`boot_a` now runs mainline Linux `v7.3.11` LTS (`slot-successful:a:yes`; prior `v28` `v6.19.14` tagged at `v28-6.19.14`). Never switch active slot to `boot_b`** (`slot-retry-count:b:0`, untested `_b` firmware). |
| `recovery_a` / `recovery_b` | 96 MiB (`0x6000000`) | Use `fastboot boot` in RAM during dev |
| `dtbo_a` / `dtbo_b` | 24 MiB (`0x1800000`) | **Keep intact** — Onyx panel/FPGA/PMIC overlay checked by `abl` |
| `vbmeta_a` / `vbmeta_b` | 64 KiB (`0x10000`) | AVB 1.0 |
| `super` | 4 GiB (`0x100000000`) | Dynamic: `system_a`, `system_ext_a`, `vendor_a`, `product_a` |
| `userdata` | ~8.35 GiB (`0x2167DBE00`) | `ext4` (`onyx-root`, `PARTLABEL=userdata`) — hosts **Alpine Linux `3.25.1` `aarch64`** |
| `persist` | 32 MiB (`0x2000000`) | **Keep intact / never write** — calibration data |
| `onyxconfig` | 24 MiB (`0x1800000`) | **Keep intact** — ext4 holding `com.android.vcom` (`164`), `mac_address`, `eac_config` |
| `modem_a` / `modem_b` | 180 MiB (`0xB400000`) | **Keep intact** — FAT containing `adsp.*`, `modem.*`, `venus.*`, `wlanmdsp.mbn`, `bdwlan.*` |
| `xbl_*`, `abl_*`, `tz_*`, `rpm_*` | — | **Never modify** — PBL/QFPROM signature checked |
