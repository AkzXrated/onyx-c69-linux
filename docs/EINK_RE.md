# E-Ink Display Reverse Engineering (`C69_M_STAR`)

Findings recovered from live TWRP 11 `dmesg`, `/sys/class/ebc`, `/proc/kallsyms`, `live_fdt.dts`, `dtbo` (`entry_0.dts`), and `Zeusx212/android_device_onyx_c69`.

## 1. Real Hardware Signal Chain

The `QCS2290` SoC has **no dedicated EPDC peripheral**. Instead, Onyx uses a software-driven EPDC pipeline feeding a **Lattice MachXO3-4300 FPGA** over MIPI DSI video mode:

```text
Userspace framebuffer (1024x758 ABGR8888)
   │  (vendor kernel: onyx_epdc_fb + sepdc_mfd + WBF waveform LUT)
   ▼
Timing Buffer (301 x 769 x 4 = 925,876 bytes, 16-bit packed EPD signals)
   │  (Qualcomm SDE / DSI-1 video mode, 301x769 @ 90 Hz)
   ▼
Lattice MachXO3-4300 FPGA (mxo4300 @ I2C0 0x40)
   │  (DSI-to-parallel E-Ink transceiver, NVCM firmware mxo4300_nvcm_81.ied)
   ▼
ED060XH7 6.0" E-Ink Carta Panel (1024x758 physical, 758x1024 portrait, 212 PPI)
   ▲
TI TPS6518x PMIC (revId=0x66 @ I2C0 0x68, +15V / -15V / +22V / -20V / VCOM)
```

> **Note:** On stock Android 11 there is **no `/dev/fb0` or `/dev/graphics/fb0`** — only `/dev/ebc` (root-only char device) and `/dev/dri/card0` + `renderD128`.

## 2. Lattice MachXO3-4300 FPGA (`mxo4300`)

Observed from `dmesg` & `/sys/class/ebc`:
- I2C bus/addr: `qupv3_se1_i2c` (`i2c-0` @ `0x4a84000`), address **`0x40`**
- Chip ID: **`0x43402b41`** (`chip mxo4300 detected!`)
- Firmware version: **`mxo4300-0x1681988`** (`usercode=0x16`, `product_id=0x81`, `vendor_id=0x98`, `reserved=0x8`)
- Built-in firmware file name: `mxo/mxo4300_nvcm_81.ied` (total `103,617` B: config `24,776` B, tag `78,840` B, `1,378` pages)
- Supplies: `vddi2c = L16A (1.8 V)`, `vdd1v8 = L18A (1.8 V)`, `vdd3v = L17A (3.0 V)`
- GPIOs: `fpga_12v_core_en = 0x62 (98)`, `reset = 0x27 (39)`, `program_enable = 0x1c (28)`, `standby = 0x25 (37)`
- Registers itself via `register_ebc_transiver_ops(): OK!`
- Sysfs nodes under `/sys/class/ebc/`: `chipid`, `dump_reg`, `erase`, `force_update_fw`, `power`, `sleep`, `verity`, `verity_fw`, `verity_repeat`, `version`
- **Important for mainline:** Because the bitstream is stored inside the FPGA's **NVCM**, mainline Linux should **not** need to reflash it — only power/enable the rails & GPIOs and send the `mxo` wake/sleep commands over I2C!

> **High-voltage safety warning:** Do **not** energize the `TPS6518x` high-voltage rails (`ENABLE`, `vcom_ctrl`, `v3p3`) without a verified power-down sequence (including unconditional shutoff on exit / `SIGINT` / `SIGTERM`). Stuck HV rails or sustained DC bias can permanently damage the `ED060XH7` E-Ink panel.

## 3. TI TPS6518x E-Ink PMIC

- I2C bus/addr: `qupv3_se1_i2c` (`i2c-0` @ `0x4a84000`), address **`0x68`**
- Detected **`revId = 0x66`** (TPS65185/6 family — **not** supported in-tree in mainline Linux `v6.19.14`; `drivers/regulator/tps65185.c` does not exist upstream, only `sy7636a` is present. A minimal custom regulator driver or userspace `/dev/i2c-0` + `/dev/gpiochip1` controller is required.)
- Supplies: `vddi2c = L16A (1.8 V)`, `vddio = L17A (3.0 V)`
- Sequence config from DTBO:
  - `pwr_seq0 = 0xe1`, `pwr_seq1 = 0x30`, `pwr_seq2 = 0x33`
  - `upseq0 = 0xe1`, `upseq1 = 0x00`
  - `dwnseq0 = 0x1e`, `dwnseq1 = 0x00`
  - `max_wait = 0x18` (24), `delay_3v3_highv = 0x03`
- GPIOs: `pwrgood = 0x2f (47)`, `vcom_ctrl = 0x30 (48)`, `wakeup = 0x2e (46)`, `v3p3 = 0x63 (99)`
- Factory VCOM calibration on this unit: `/onyxconfig/com.android.vcom` = **`164`** (`-1.64 V`)
- Power-up time measured in `dmesg`: `40–42 ms`; power-down time: `~76 ms`.

## 4. Panel & DSI Timing (`ED060XH7`)

From DTBO `fragment@0` (`dsi_epdc_cmd`) and `fragment@1` (`eink_timings`):

| Parameter | Value |
| --- | --- |
| `panel_name` | `ED060XH7` |
| Native pixel geometry | `1024 × 758` (`0x400 × 0x2f6`), `212` dpi (`0xd4`), `sdclk = 40 MHz` (`0x2625a00`) |
| `eink_timings` margins | `L=11, R=21, U=5, D=4, hsync=17, vsync=2` |
| DSI video-mode geometry | **`301 × 769 @ 90 Hz`** (`0x12d × 0x301 @ 0x5a`), 2 lanes (`lane-0`, `lane-1`), 24 bpp (`rgb_swap_grb`) |
| DSI porches | `hfp=2, hbp=2, hpw=2, vbp=2, vfp=2, vpw=2` |
| DSI init DCS command | `[15 01 00 00 09 00 02 3a 07]` (LP mode) |
| Timing buffer line geometry | `301 × 769 × 4 = 925,876 B`, `LINE_TIME=301`, `GDCLK_LOW=37`, `GDCLK_HIGH=264`, `GDCLK_LOW_REST=0` |
| `ebc_check_timing_buf_16bits` | `[0] pos = 602, num = 229663` |

*(Notice `301 × 2 = 602` bytes per line, and `301 × 763 = 229,663` — this matches the `16-bit` source/gate pixel stream pushed through the DSI link!)*

## 5. Embedded WBF Waveform

The driver tries `/onyxconfig/waveform/waveform.wbf` → `/waveform/eink_waveform.wbf` → built-in fallback inside the ARM64 kernel `Image`:

- File offset in decompressed stock `Image`: **`0x16c5580`**
- Size: **`225,533` bytes** (`0x000370fd`)
- Header CRC/prefix: `79dde5f2`
- WBF Header Serial: `6048` (`0x17a0`) *(waveform file field, not a device serial number)*
- `mode_version[0x10]` = `0x19`, `waveform_version` = `0xe0`, `WFM_REV[0x16]` = `0x00`
- `frame_rate` = **`75 Hz`** (`0x4b`), `mode_table_addr` = `0x5f`, `lookup_table_fmt` = `4`
- `mode_num = 8`, `temp_num = 14`, `gray_num = 32`
- Temperature table (`°C`): `0, 3, 6, 9, 12, 15, 18, 21, 24, 27, 30, 33, 38, 43, 48, 71`
- Name string: **`320_R118_AFE001_ES133TT3P1_TC`** *(note: `ES133TT3` references a 13.3" panel string, not `ED060XH7` — verify whether any retail/unit-specific `/onyxconfig/waveform/waveform.wbf` exists vs. using this built-in fallback!)*

*(Note: The waveform binary itself is excluded from git via `.gitignore`.)*

## 6. Vendor Kernel DRM Pipeline (for stock `4.19` userspace)

From `Zeusx212/android_device_onyx_c69` (`patches/graphics_drm.cpp`) + live `dmesg`:
- **Connector 29 / CRTC 75:** Virtual primary command-mode surface (`1024×758 @ 40 Hz`). Bind **Plane 68 (`SSPP ViG0`)**, pixel format **`DRM_FORMAT_ABGR8888`**.
- **Connector 46 / CRTC 112 / Plane 65:** Hardware DSI-2 video-mode TCON link (`301×769 @ 90 Hz`) + bootloader continuous splash (`0x5c000000`). **Do not disable or modeset** — doing so unmaps `0x5c000000` and triggers infinite SMMU faults or kernel panic into 900E.
- **Plane 49:** Internal kernel plane used by `onyx_epdc_fb` for waveform LUT buffers (5 × `933,888 B` + 1 × `925,876 B`).
- **Atomic commit:** Attach vendor properties `EPDC_UPDATE_PARMS_ADDR` (pointer to `struct epdc_update_params[8]`, 40 B each) and `EPDC_UPDATE_CNT` (`1`), commit with **`DRM_MODE_ATOMIC_NONBLOCK` (`0x400`)**, **never** `DRM_MODE_ATOMIC_ALLOW_MODESET` (`0x100`).

```c
struct epdc_update_params {
    int32_t rect[4];       // +0x00: { x, y, width, height }
    int32_t waveform_mode; // +0x10: 2 = GC16, 1 = DU, 12 = A2
    int32_t update_mode;   // +0x14: 0 = normal
    int32_t update_marker; // +0x18: incrementing counter
    int32_t temp;          // +0x1c: ambient temp index (0 = auto)
    int32_t flag;          // +0x20: 0x21000
    int32_t reserved;      // +0x24: 0
};
```

## 7. Recovered 16-bit Timing Buffer Bitmask (`ebc_set_timing_buf_16bits_v1`)

Disassembled directly from the decompressed stock ARM64 `Image` (`0x550ea0`–`0x551660`, using `aarch64-linux-gnu-objdump`). Every pixel in the **`301 × 769`** 32-bit timing buffer (`925,876 B`, streamed over DSI video mode as 24-bit RGB) is a direct **bitmask of parallel E-Ink panel signals**:

| Bit Mask | Bit # | Signal | Verified XREF in `Image` |
| --- | --- | --- | --- |
| `0x0000FFFF` | `0..15` | **16-bit Source Data (`D[15:0]`)** | 8× 2-bit source driver transitions per pixel clock |
| `0x00020000` | `17` | **`GDCLK`** (Gate Driver Clock) | `0x551024` / `0x551070` → `GDCLK:` (`0x551128`) |
| `0x00040000` | `18` | **`GDSP`** (Gate Driver Start Pulse) | `0x551180` / `0x5511b8` / `0x551240` → `GDSP:` (`0x55125c`) |
| `0x00080000` | `19` | **`SDSP`** (Source Driver Start Pulse / `SPH`) | `0x5514fc`–`0x551640` → `SDSP:` (`0x55165c`) |
| `0x00100000` | `20` | **`SDOE`** (Source Driver Output Enable) | `0x551348` / `0x551380` → `SDOE:` (`0x55139c`) |
| `0x00200000` | `21` | **`GDOE`** (Gate Driver Output Enable) | `0x5512bc` → `GDOE:` (`0x5512d8`) |
| `0x00400000` | `22` | **`SDLE`** (Source Driver Latch Enable) | `0x551430` → `SDLE:` (`0x5514bc`) |

Notice bits `17..22` sit cleanly in **byte 2** of each 24-bit pixel, while the 16-bit source data occupies **bytes 0..1**.

### Recovered `TPS6518x` & `mxo4300` Details
- `tps6518x_detect` (`0x763f88`): reads I2C register **`0x10`** (`REG_REVID`), returning **`0x66`** (standard TPS65185/6 family).
- `mxo_power_ctrl` (`0x55cff0`–`0x55d0d0`): sequences `mxo4300` supply regulators and toggles `reset_gpio` (`TLMM 39`) with a **`~12.9 ms`** (`0x00c49c08` ns) delay — standard Lattice MachXO3 NVCM wake sequence! `mxo_write_reg` / `mxo_read_reg` / `mxo_write_cmd_erase` are only standard MachXO3 I2C configuration helpers.
- Fallback timing struct in kernel `.data` (`0x1f499a0`): `1024×758`, `L=6, R=6, U=2, D=5, fps=85` (overridden by DTBO `ED060XH7` `L=11, R=21, U=5, D=4, hsync=17, vsync=2`).

## 8. Live Mainline `v6.19.14` Hardware Verification (2026-12-20)

Confirmed via [scripts/eink_probe.c](../scripts/eink_probe.c) (`/dev/gpiochip1` + `/dev/i2c-0`, strictly low-voltage — `vcom_ctrl` GPIO 48 and `v3p3` GPIO 99 kept LOW):

- **`TPS6518x @ 0x68` (I2C-0, `wakeup` GPIO 46 = HIGH):**
  - `reg 0x10` (`REVID`) = **`0x66`** (exact match)
  - `reg 0x03` (`VCOM1`) = **`0xa4`** (`164` → `-1.64 V`, matching `/onyxconfig/com.android.vcom`!)
  - `reg 0x01` (`ENABLE`) = `0x00` (all HV rails off)
  - `reg 0x09` = `0xe4`, `0x0a` = `0x55`, `0x0b` = `0x1e`, `0x0c` = `0xe0`, `0x0d` = `0x20`
  - **Mainline note:** `drivers/regulator/tps65185.c` is **not** present in Linux `v6.19.14` (only `sy7636a`). A clean minimal `tps65185` regulator driver or userspace `i2c-dev` controller is needed.
- **`mxo4300 @ 0x40` (I2C-0, `L18A`=1.8 V, `core_en`=98 HIGH, `prog_en`=28 HIGH, `standby`=37 HIGH, `reset`=39 0→1):**
  - Lattice `READ_DEVICE_ID` (`0xE0 0x00 0x00 0x00`) returned `41 2b 40 43` → **`0x43402b41`** (exact little-endian match to stock `dmesg`!)
- **`focaltech @ 0x08` (I2C-1):** responds natively out of the box.

## 9. Offline Verification Results (`TPS6518x` Power Sequence & `rgb_swap_grb`)

### Recovered `TPS6518x` Power-Up / Power-Down Sequence (from `0x5e98c0`–`0x5ea318`)
Register `0x01` (`ENABLE`) bit definitions confirmed directly from ARM64 disassembly:
- `0x0f` (bits `3..0`): `VNEG_EN | VEE_EN | VPOS_EN | VDDH_EN`
- `0x10` (bit `4`): `VCOM_EN`
- `0x20` (bit `5`): `V3P3_EN`
- `0x40` (bit `6`): `STANDBY`
- `0x80` (bit `7`): `ACTIVE`

1. **`tps6518x_display_enable` (`0x5e99f0`):**
   - Programs `VCOM` (`0x5e9d38`, factory value `164` / `0xa4` = `-1.64 V`).
   - Checks/writes timing registers `0x09..0x0c` (`UPSEQ0=0xe1`, `UPSEQ1=0x00`, `DWNSEQ0=0x1e`, `DWNSEQ1=0x00`).
   - On `C69_M_STAR` (where `gpio_pmic_powerup` = TLMM **99** is wired): drives **GPIO 99 = `1`** *(I2C-only fallback writes `reg 0x01 = (val & 0x30) | 0x0f`, then `(val & 0x3f) | 0x80`)*.
   - Polls **`pwrgood` (GPIO 47)** in `1 ms` steps up to `max_wait × 3` (`72 ms`). *(I2C fallback checks `reg 0x0f == 0xfa`.)*
2. **`tps6518x_vcom_enable` / `disable` (`0x5ea224` / `0x5ea2a0`):**
   - Drives **`vcom_ctrl` (GPIO 48)** = `1` / `0` *(I2C fallback sets `0x10` / clears with `& 0x2f`)*.
3. **`tps6518x_display_disable` (`0x5e9c48`):**
   - Drives **`gpio_pmic_powerup` (GPIO 99) = `0`** *(I2C fallback writes `reg 0x01 = (val & 0x2f) | 0x40` → `STANDBY`)* and waits `max_wait + delay_3v3_highv` ms.
   - Userspace prototypes must install `SIGINT` / `SIGTERM` / `atexit` handlers to unconditionally pull **GPIO 48 = `0`**, **GPIO 99 = `0`**, and write `reg 0x01 = 0x40` (or `0x00`) before exiting.

### CRITICAL Mainline Finding: `rgb_swap_grb` vs. `dsi_host.c`
- DTBO `fragment@0` specifies `qcom,mdss-dsi-color-order = "rgb_swap_grb"`.
- Mainline `drivers/gpu/drm/msm/registers/display/dsi.xml` defines **`SWAP_GRB = 4`** (alongside `SWAP_RGB = 0`).
- **However, mainline `drivers/gpu/drm/msm/dsi/dsi_host.c:824-825` hardcodes:**
  ```c
  data = DSI_VID_CFG1_RGB_SWAP(SWAP_RGB);
  dsi_write(msm_host, REG_DSI_VID_CFG1, 0);
  ```
- Mainline `msm` has **no** DT/panel property to enable `SWAP_GRB`. Before energizing HV rails, we must either patch `REG_DSI_VID_CFG1` to `DSI_VID_CFG1_RGB_SWAP(SWAP_GRB)` (preferred 1-line hardware match) **or** swap the R and G bytes in our timing-buffer packer so `D[15:0]` and control bits `17..22` land on the exact right `MXO4300` pins.

## 10. Remaining RE Targets
1. `ebc_set_timing_buf_16bits_v2` (`0x551750`) — **checked:** identical 6 control bits (`17..22`); bits `16` and `23` unused.
2. Verify `/onyxconfig/waveform/waveform.wbf` vs. the built-in kernel fallback (`320_R118_AFE001_ES133TT3P1_TC`, which names a 13.3" `ES133TT3` panel string) across other `C69` revisions. (On this unit, `onyxconfig` has **no** separate `waveform.wbf`.)
3. Bring up mainline `CONFIG_DRM_MSM` stub `301×769 @ 90 Hz` DSI video-mode panel with HV rails OFF (`ENABLE=0x00`, GPIO 99/48 LOW), configuring `SWAP_GRB` (`4`) — **Verified live (`v6`, `DPU 0x60050000`, `/dev/dri/card0`, `/dev/fb0` `301×769` 32bpp stride `1280`, zero SMMU faults/underruns, `msm` 7 IRQs / `dsi_isr` 1 IRQ)!**
4. Prototype a minimal standalone C/Rust DRM dumb-buffer + `/dev/i2c-0` + `/dev/gpiochip1` test (with **unconditional `TPS6518x` HV shutoff** on exit / `SIGINT` / `SIGTERM`) to drive `ED060XH7` via mainline `msm` DSI — **First live test passed (`scripts/eink_test.c`, `v6b`, 2026-12-21)!**
   - Required `regulator-always-on;` on `pm4125_l16`, `l17`, `l18`, and `onyx-vsys` (without a kernel consumer, Linux's regulator core disabled them after init, causing I2C timeouts on `0x68`).
   - Verified HV power-up: `GPIO 99 = 1` + `reg 0x01: 0x0f → 0x8f` → **`pwrgood OK at 13–17 ms` (`reg 0x0f = 0xfa`, `pg_gpio = 1`)**, clean shutoff (`RC=0`).
   - Verified vertical timing math from stock `dmesg`: `pos = 602 = 2 × 301` (`V_SYNC = 2`), `num = 229,663 = 301 × 763` (`V_UP(5) + V_ACTIVE(758)`), remaining `4 × 301` (`V_DOWN = 4`), total `769` lines.
   - **First live panel response:** raw `v` + `qcom,dsi-rgb-swap-grb` visibly changed the panel (vertical lines across splash screen; photo confirmed row-wise streaks cutting across the Star logo). All 4 byte-lane swizzles (`0=raw`, `1=R↔B`, `2=BGR→GRB`, `3=R↔G`) tested cleanly with `pwrgood = 0xfa` (`10–13 ms`) and clean shutoff (`RC=0`). Reboot to stock Android 11 restored the screen 100% cleanly (zero panel harm).
   - **Verified live DSI/DPU clocks (`v6b`/`v7`/`v8`):** `dsi0pll = 21,413,000 Hz`, `dsi0pllbyte = 32,119,500 Hz`, `disp_cc_mdss_mdp_clk = 192,000,000 Hz`, `crtc-0 active=1`, `plane-0 XR24 301×769` (`pitch=1280`).
   - **Verified horizontal formula from `ebc_set_timing_buf_16bits_v1` (`0x550ed8`–`0x550ee0`):** `GDCLK_LOW = left(11) - (hsync(17) >> 1) + (hsync(17) << 1) = 37`, `GDCLK_HIGH = 301 - 37 = 264` (exact match to stock `dmesg`).
   - **Traffic mode & DCS findings (`v7`/`v8`):**
     - `v7` (`NON_BURST_SYNCH_EVENT` + `GPIO 82` reset) triggered **`dsi_err_worker: status=5` (`DSI_ERR_STATE_TIMEOUT | DSI_ERR_STATE_FIFO`) every `11.11 ms` (`89.97 Hz`)**.
     - `v8` (`SYNC_PULSE` + `GPIO 82` reset) dropped `dsi_err_count` back to **`1`** (one-time boot handoff).
     - `DCS [3a 07]` returned **`-22` (`-EINVAL`)** inside `prepare()` in both `v7` and `v8`.
   - **Next:** fix `DCS [3a 07]` delivery (check why `dsi_host` returns `-EINVAL` in `prepare()`, e.g. `enable()` / `MIPI_DSI_MSG_USE_LPM`), double-check `mxo4300` `prog_en` (GPIO 28) & `standby` (GPIO 37) run-mode polarities, and verify solid white/black fills.
