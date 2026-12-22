# E-Ink Display Bring-Up Status (`C69_M_STAR`, Mainline Linux `v6.19.14`)

> **Purpose:** Self-contained technical handoff summarizing everything verified live, every fix attempted, every reference consulted, and the exact open questions blocking clean solid fills on the **Onyx Boox C69HD / Star Education (`C69_M_STAR`)** E-Ink panel under mainline Linux `v6.19.14`.
>
> **Safety notice:** No serial numbers, MAC addresses, local paths, or proprietary firmware blobs are included. All mainline tests run strictly in RAM via `fastboot boot` (stock Android 11 on Slot A untouched).

---

## 1. Current Status & Exact Symptom

- **What works (MAJOR BREAKTHROUGH — `v16`):**
  - Mainline Linux `v6.19.14` boots via `scripts/dtb_shim.S` with `CONFIG_DRM_MSM=y`, `DPU rev 0x60050000`, `/dev/dri/card0`, `/dev/fb0` (`msmdrmfb`, `301×769`, `32 bpp`, `stride 1280`), zero SMMU faults, zero MDP underruns.
  - All DSI/DPU/PLL clocks lock at exact stock frequencies (`21.413 MHz` pixel clock, `32.1195 MHz` byte clock, `192 MHz` MDP clock); `PLL_RESET_SM_READY_STATUS (+0x8cc) = 0x2f` (locked & ready).
  - **`DSI0` HS transmission WORKS (`99.39%` active on BOTH data lanes!)** after adding the 3 missing stock writes from `dsi_ctrl_hw_cmn_set_video_timing` (`0xd6d5d8..0xd6d608`) **after `dsi_sw_reset()`** in `dsi_host.c`:
    - `REG_DSI_HS_TIMER_CTRL (+0x0bc) = 0x0003fd08` (mainline wrote `0x0000ffff`)
    - `+0x0a4 = 0x00010100` (MISR video ctrl, 1 frame)
    - `+0x1e4 = 0x00000001` (self-clearing timing flush)
    - Plus `VID_CFG0 = 0x00009130` (`NON_BURST_SYNCH_EVENT | BLLP_POWER_STOP | EOF_BLLP_POWER_STOP`) and `VID_CFG1 = 0x00004000` (`SWAP_GRB = 4`).
    - Verified at boot on `v16`: `POLL 500000: d0_lo=496941 d1_lo=496929 d0_hi=3059 d1_hi=3071 ck_hi=0`, `or=0x1f0f and=0x1f0c`, `FIFO=0x11441010` (`MDP_OVERFLOW=0`, `HS_FIFO_EMPTY=0`), `TIMEOUT=0x00000000`.
  - **`TPS6518x @ 0x68` with `V3P3_EN (0x20)`** powers up cleanly to `pwrgood = 0xfa` (`pg_gpio = 1`) in `11–17 ms` (`01=3f 07/08=00 0f=fa`), eliminating all HV-on-unpowered-logic vertical lines.
  - `MXO4300 @ 0x40` responds to Lattice `READ_DEVICE_ID` (`0xE0 0 0 0`) with `0x43402b41` (`STATUS=00 08 01 00`, `DONE=1 FAIL=0`).
  - **CRITICAL `--nop` breakthrough on `v16` (`CTRL` skeleton + `D[15:0]=0x0000` everywhere, NO `0x5555`/`0xAAAA`, NO `3000 ms` pause):**
    - **`--nop 15 4`** (`~166 ms`): **100% CLEAN** Star Education splash!
    - **`--nop 250 4`** (`~2.8 s`, matching our `3000 ms` neutral pause): **full-screen grey mesh + horizontal dotted line** (`STAR` stayed solid black)!
    - **What this proves:**
      1. The grey mesh + horizontal dotted lines seen across `mode 4` Runs 1–3 and `--spatial 25 4` came from **holding `CTRL` (`mode 4`) + HV active for `2.8–5.0 s`** (during the "neutral pause"!), **NOT** from `D[15:0] = 0x5555 / 0xAAAA`!
      2. Either `D[15:0]` data is **not** latching onto `ED060XH7` yet (so `mode 4` only activates `CTRL` while `0x0000` drifts under HV/VCOM), **OR** `mode 4` (`b0, b1, b2`) is NOT the final wire byte order (we haven't tested the other `b2` positions *without* the `3–5 s` HV-on-`CTRL` pause!).
  - **`DSI0` `status=6` / `VID_CFG0` / `CLKOUT` sweep (HV OFF on `v16`):**
    - `DLN0_ERR (+0x0b4) = 0x00089888` → **`bit 12 (0x1000)` = `DLN0_ERR_CONTENTION_LP0`** (electrical LP0 contention on Lane 0 with `MXO4300`).
    - `dsi_fifo_status()` sets `DSI_ERR_STATE_FIFO` whenever `FIFO_STATUS != 0` (no soft reset unless `CMD_MDP_FIFO_UNDERFLOW`); note **`FIFO_STATUS = 0x11441010` still has bits `18` & `22` (`DLN0/1_HS_FIFO_OVERFLOW`) set** alongside bits `16` & `20` (`EMPTY`).
    - **`BLLP_POWER_STOP` (`0x1000`: `0x9130` or `0x1130`) is strictly required for `W=301` HS TX** (`0x8130` and `0x0130` both drop to `0/150k` dead).
    - `CLKOUT = 0x0e36` (`t_clk_pre=0x36, t_clk_post=0x0e`) matched `0x0918` (`148,907 / 150,000` HS TX, `FIFO=0x11441010`, `TMO=0`).
    - Confirmed `scripts/eink_test.c` has **no** stride bug (`stride_u32 = finfo.line_length / 4 = 320` for `1280`-byte lines).
- **Historical corrections:**
  - **None** of `v6b`–`v15` ever actually transmitted HS pixel data on `W=301` (`LANE_STATUS` stayed `0x1f0f` 500k/500k times on both `v14` and `v15` until the 3 stock writes were added).
  - Earlier `v16` description calling `FIFO_STATUS = 0x11441010` "clean" was incomplete: `MDP_OVERFLOW` (`bit 0`) is `0`, **but `DLN0/1_HS_FIFO_OVERFLOW` (`bits 18, 22`) are still set** (may be sticky or recurring).
  - `mode 5` alone on a fresh `v16` splash did **nothing** (earlier `v14` `mode 5` photo was cumulative).
  - `0x034 = 0` is `ACTIVE_VSYNC_HPOS` and `0x038 = 0x20000` is `ACTIVE_VSYNC_VPOS` (normal).
- **Next decisive steps (tomorrow):**
  1. **Remove the `3–5 s` HV-on-`CTRL` pause completely** — test short, pure `15`-frame `0x5555`/`0xAAAA` (or `--spatial`) bursts with `D[15:0]=0x0000` **strictly short** (no multi-second pause!), since `--nop 15 4` is 100% clean.
  2. **Instrument `dsi_err_worker()`** (or read `FIFO`/`DLN0_PHY_ERR` before W1C) on a diagnostic-only `v16` branch to see whether bits `18`/`22` reassert every frame and why `DLN0_ERR_CONTENTION_LP0` (`0x1000`) fires.
  3. **Disassemble the stock `Image` `D[15:0]` pixel/waveform packer** (called from `0x551db0` alongside `ebc_set_timing_buf_16bits_v1` `0x550e60`) and `g_ebc_transiver_ops` (`mxo_ops @ 0x1f4b8a8`) to verify exact column positions (`[37, 292]` vs `[28, 283]`), 16-bit data format, and per-refresh ops.
  4. Re-test `mode 1` (exact stock `ABGR8888 + SWAP_GRB`) and other modes once `status=6` / `CONTENTION_LP0` is understood, with NO multi-second HV-on-`CTRL` pause.

---

## 2. Verified Hardware Signal Chain

```text
QCS2290 DPU / DSI0 (video mode 301x769 @ 90 Hz, 2 lanes, RGB888, 24 bpp)
   │  (DTBO specifies color-order = "rgb_swap_grb")
   ▼
Lattice MachXO3-4300 FPGA (mxo4300 @ I2C-0 0x40, chip_id 0x43402b41)
   │  (DSI-to-parallel E-Ink transceiver; NVCM fw mxo4300_nvcm_81.ied / 0x1681988)
   ▼
ED060XH7 6.0" E-Ink Carta Panel (1024x758 physical, 758x1024 portrait, 212 PPI)
   ▲
TI TPS6518x PMIC (revId = 0x66 @ I2C-0 0x68, factory VCOM1 = 0xa4 = 164 = -1.64 V)
```

### Regulators (temporarily marked `regulator-always-on;` in `dts/qcs2290-onyx-c69.dts`)
Without `regulator-always-on;`, Linux's regulator core disabled `l16`/`l17`/`l18`/`onyx-vsys` after init (no kernel consumer yet), causing `I2C` read timeouts on `0x68`.
- `pm4125_l5` (`1.232 V`) → `mdss_dsi0` `vdda-supply`
- `pm4125_l16` (`1.8 V`) → `vddi2c` (`mxo4300`, `tps6518x`)
- `pm4125_l17` (`3.0 V`) → `vdd3v` (`mxo4300`), `vddio` (`tps6518x`)
- `pm4125_l18` (`1.8 V`) → `vdd1v8` (`mxo4300`)
- `onyx-vsys` (`1.8 V`, TLMM GPIO `54`)

### TLMM GPIOs
| Peripheral | Signal | TLMM GPIO |
| --- | --- | --- |
| `tps6518x@68` | `wakeup` | `46` (`0x2e`) |
| `tps6518x@68` | `pwrgood` | `47` (`0x2f`) |
| `tps6518x@68` | `vcom_ctrl` | `48` (`0x30`) |
| `tps6518x@68` | `v3p3` / `powerup` | `99` (`0x63`) |
| `mxo4300@40` | `fpga_12v_core_en` | `98` (`0x62`) |
| `mxo4300@40` | `reset` | `39` (`0x27`) |
| `mxo4300@40` | `program_enable` | `28` (`0x1c`) |
| `mxo4300@40` | `standby` | `37` (`0x25`) |
| `dsi_epdc_cmd` | `te` | `81` (`0x51`) |
| `dsi_epdc_cmd` | `reset` / `sec-reset` | `82` (`0x52`) |

---

## 3. Exact Stock DTBO (`dsi_epdc_cmd` & `eink_timings`)

From decompiled `dtbo` (`fragment@0` and `fragment@1`):

```dts
qcom,mdss-dsi-panel-type = "dsi_video_mode";
qcom,mdss-dsi-bpp = <0x18>;                         /* 24 bpp */
qcom,mdss-dsi-color-order = "rgb_swap_grb";         /* SWAP_GRB = 4 */
qcom,mdss-dsi-h-sync-pulse = <0x00>;
qcom,mdss-dsi-traffic-mode = "non_burst_sync_event";
qcom,mdss-dsi-lane-map = "lane_map_0123";
qcom,mdss-dsi-lane-0-state;
qcom,mdss-dsi-lane-1-state;
qcom,mdss-dsi-bllp-eof-power-mode;
qcom,mdss-dsi-bllp-power-mode;
qcom,mdss-dsi-tx-eot-append;
qcom,mdss-dsi-lp11-init;
qcom,mdss-dsi-reset-sequence = <0x01 0x0a 0x00 0x0a 0x01 0x0a>; /* 1->10ms, 0->10ms, 1->10ms */
qcom,mdss-dsi-panel-width = <0x12d>;                /* 301 */
qcom,mdss-dsi-panel-height = <0x301>;               /* 769 */
qcom,mdss-dsi-h-front-porch = <0x02>;
qcom,mdss-dsi-h-back-porch = <0x02>;
qcom,mdss-dsi-h-pulse-width = <0x02>;
qcom,mdss-dsi-v-back-porch = <0x02>;
qcom,mdss-dsi-v-front-porch = <0x02>;
qcom,mdss-dsi-v-pulse-width = <0x02>;
qcom,mdss-dsi-panel-framerate = <0x5a>;             /* 90 Hz */
qcom,mdss-dsi-on-command = [15 01 00 00 09 00 02 3a 07]; /* LP DCS write */
qcom,mdss-dsi-on-command-state = "dsi_lp_mode";
qcom,mdss-dsi-t-clk-post = <0x0e>;
qcom,mdss-dsi-t-clk-pre = <0x36>;
```

`eink_timings`:
- `panel_name = "ED060XH7"`, `frame_rate = 90`, `panel_width = 16`, `sdclk-frequency = 40 MHz`
- `xres = 1024`, `yres = 758`, `density = 212`
- `left_margin = 11`, `right_margin = 21`, `upper_margin = 5`, `lower_margin = 4`, `hsync_len = 17`, `vsync_len = 2`

Live stock TWRP `dmesg` confirmation:
```text
mxo_power_ctrl(): active 0 0 0 0 0!
mxo_probe(): chip mxo4300 detected! chip_id[0x43402b41]
ebc_set_timing_buf_16bits_v1(): 301 x 769 x 4 = 925876
ebc_set_timing_buf_16bits_v1(): LINE_TIME=301, GDCLK_LOW=37 GDCLK_HIGH=264 GDCLK_LOW_REST=0
ebc_check_timing_buf_16bits(): [0] pos = 602, num = 229663!
```
Vertical math verified exactly:
- `pos = 602 = 2 × 301` → `V_SYNC = 2` lines (`y = 0..1`)
- `num = 229,663 = 301 × 763` → `V_UP(5) + V_ACTIVE(758) = 763` lines (`y = 2..764`)
- Remaining `4 × 301` → `V_DOWN = 4` lines (`y = 765..768`)
- Total = `2 + 5 + 758 + 4 = 769` lines.

---

## 4. Recovered 16-bit Timing Buffer Bitmask & Formula

From `ebc_set_timing_buf_16bits_v1` (`0x550ea0`–`0x551660`) and `v2` (`0x551750`, identical 6 control bits; bits `16` and `23` unused):

| Bit Mask | Bit # | Signal | Role / Observed Behavior in Disassembly |
| --- | --- | --- | --- |
| `0x0000FFFF` | `0..15` | `D[15:0]` | 16-bit source data (standard ED060XH7 2-bit codes: `00`=VCOM/hold, `01`=-15V white, `10`=+15V black, `11`=Hi-Z) |
| `0x00020000` | `17` | `GDCLK` | LOW for `[0, 37)`, HIGH for `[37, 301)` |
| `0x00040000` | `18` | `GDSP` (`SPV`) | Active-LOW pulse (HIGH everywhere else; starts at `x = (GDCLK_HIGH >> 1) + GDCLK_LOW = 169` on line 0) |
| `0x00080000` | `19` | `SDSP` (`SPH`) | Active-LOW during active source shift; HIGH in blanking |
| `0x00100000` | `20` | `SDOE` (`OE`) | HIGH for `V_UP + V_ACTIVE` lines (`763` lines) |
| `0x00200000` | `21` | `GDOE` | HIGH for `V_UP + V_ACTIVE` lines (`763` lines) |
| `0x00400000` | `22` | `SDLE` (`LE`) | Latch pulse in horizontal blanking of active rows |

Horizontal formula verified directly at `0x550ed8`–`0x550ee0` and adjusted timings from live TWRP `dmesg` (`lsl=17, lbl=11, lel=17, ldl=256, fsl=2, fbl=5, fel=4`):
```text
GDCLK_LOW  = left(11) - (hsync(17) >> 1) + (hsync(17) << 1) = 11 - 8 + 34 = 37
GDCLK_HIGH = LINE_TIME(301) - GDCLK_LOW(37) = 264
```
Bit-exact simulation of `ebc_set_timing_buf_16bits_v1` (`0x550ea0`–`0x551660`):
- `GDCLK` (`0x020000`): HIGH for `y ∈ [0, 764], x ∈ [37, 300]`; LOW on `x ∈ [0, 36]` and `y ∈ [765, 768]` (`V_DOWN`).
- `GDSP` (`0x040000`): HIGH except LOW for linear `[771, 1372]` (`y=2, x=169` → `y=4, x=168`, `2` full lines = `fsl`).
- `GDOE` (`0x200000`) & `SDOE` (`0x100000`): HIGH for `y ∈ [2, 764], x ∈ [0, 300]` (`pos=602, num=229663`).
- `SDLE` (`0x400000`): HIGH for `y ∈ [7, 764], x ∈ [9, 19]` (width `11`).
- `SDSP` (`0x080000`) & `DATA` (`D[15:0]`): LOW/active for `y ∈ [7, 764], x ∈ [37, 292]` (width `256`, aligned to `GDCLK` rising edge `x=37`).

`scripts/eink_test.c` has been updated with these exact values (plus `mode 0..5` and `--zero` control mode).

---

## 5. Recovered `TPS6518x` Power Sequence (`0x5e98c0`–`0x5ea318`)

- `reg 0x01` (`ENABLE`) bits: `0x0f` HV rails, `0x10` `VCOM_EN`, `0x20` `V3P3_EN`, `0x40` `STANDBY`, `0x80` `ACTIVE`.
- Live tested sequence in `scripts/eink_test.c`:
  1. `wakeup` (GPIO 46) = `1`, `vcom_ctrl` (GPIO 48) = `0`, `v3p3` (GPIO 99) = `0` → read `0x10 == 0x66`, `0x03 == 0xa4`.
  2. Write `0x03 = 0xa4`, `0x09 = 0xe1` (`UPSEQ0`), `0x0a = 0x00` (`UPSEQ1`), `0x0b = 0x1e` (`DWNSEQ0`), `0x0c = 0x00` (`DWNSEQ1`).
  3. Drive `GPIO 99 = 1`, wait `5 ms`, write `0x01 = 0x0f`, wait `2 ms`, write `0x01 = 0x8f`.
  4. Poll `GPIO 47` / `reg 0x0f` → **`pwrgood OK at 10–17 ms` (`reg 0x0f = 0xfa`, `pg_gpio = 1`)**! *(Note: `GPIO 99 = 1` alone left `reg 0x01 = 0x00` and failed `pwrgood`.)*
  5. Drive `GPIO 48 = 1` (`vcom_ctrl`), send DC-balanced frames (`0x5555` then `0xAAAA`).
  6. Unconditional shutdown (`atexit` + `SIGINT` + `SIGTERM`): `GPIO 48 = 0`, `GPIO 99 = 0`, write `0x01 = 0x40`, wait `30 ms`, `GPIO 46 = 0`, power down `MXO4300` pins.

---

## 6. Mainline `v6.19.14` Display Configuration

- `scripts/c69_drm.fragment`: `CONFIG_DRM=y`, `CONFIG_DRM_KMS_HELPER=y`, `CONFIG_DRM_MSM=y`, `CONFIG_DRM_MSM_DPU=y`, `CONFIG_DRM_MSM_DSI=y`, `CONFIG_DRM_MSM_DSI_14NM_PHY=y`, `CONFIG_DRM_PANEL_ONYX_C69_STUB=y`, `CONFIG_QCOM_OCMEM=n`, `CONFIG_QCOM_LLCC=n`.
- Local kernel patch in `linux/drivers/gpu/drm/msm/dsi/dsi_host.c:823-829`:
  - Mainline `msm` **hardcodes `REG_DSI_VID_CFG1 = 0` (`SWAP_RGB`)** and exposes no DT property for `SWAP_GRB (4)` (defined in `dsi.xml:24`).
  - Added DT-gated `of_property_read_bool(..., "qcom,dsi-rgb-swap-grb")` → `DSI_VID_CFG1_RGB_SWAP(SWAP_GRB)`.
- Live `/sys/kernel/debug/dri/0/state`:
  - `plane[35]`: `format=XR24 little-endian (0x34325258)`, `301×769`, `pitch=1280`, `allocated by = [fbcon]`, bound to `crtc-0`.
  - `crtc[47]`: `enable=1`, `active=1`.
- Live `/sys/kernel/debug/clk/clk_summary`:
  - `dsi0vco_clk` = `1,541,736,000 Hz`
  - `dsi0pll` / `disp_cc_mdss_pclk0_clk` = `21,413,000 Hz`
  - `dsi0pllbyte` / `disp_cc_mdss_byte0_clk` = `32,119,500 Hz`
  - `disp_cc_mdss_esc0_clk` = `19,200,000 Hz`
  - `disp_cc_mdss_mdp_clk` = `192,000,000 Hz`

- Live `/dev/mem` hardware register verification (`v10` / `v11`):
  - `DPU INTF1 @ 0x5e6b800`: `TIMING_EN = 1`, `HCTL = 0x01330002`, `VPER = 0x0003a165` (`307×775`), `INTF_FRAME_COUNT` (`+0x0ac`) increments at exactly **90.0 Hz** (`0x756b - 0x7562 = 9` frames in `100 ms`).
  - `DPU SSPP0 @ 0x5e05000`:
    - Under `fb0` (`XR24`): `SIZE = 0x0301012d`, `STRIDE = 1280`, `FMT = 0x000236ff`, `UNPACK = 0x03020001`.
    - Under direct DRM `ABGR8888` (`0x34324241`): `SIZE = 0x0301012d`, `STRIDE = 1280`, `FMT = 0x000237ff`, `UNPACK = 0x03010002`.
  - `DSI0_CTRL @ 0x5e94000` (`6G_HW_VERSION = 0x20040001`): `CTRL = 0x00000133`, `STATUS0 = 0x00000008`, `VID_CFG0 = 0x00009030`, **`VID_CFG1 = 0x00004000` (`SWAP_GRB = 4`)**, **`FIFO_STATUS (+0x00c) = 0x11551011`** (`VIDEO_MDP_FIFO_OVERFLOW | DLN0_HS_FIFO_OVERFLOW | DLN1_HS_FIFO_OVERFLOW` — persists 100 ms after W1C clear!).
  - `DSI0_PHY` (after DT-gated **`td4330` panel** override in `v10`/`v12` — **NOTE:** NOT confirmed to belong to `ED060XH7`/`MXO4300`): `CLKOUT_TIMING (+0x0c4) = 0x00000e36` (`t_clk_post=0x0e, t_clk_pre=0x36`); `LN0/LN1 = 26 20 09 0b 06 02 04 a0`; `CKLN = 26 1f 09 0b 06 02 04 a0`. At `32.12 MHz` byteclk, `hs_prep=0x09` is ~`280 ns` vs. ~`108 ns` D-PHY max. Previously mainline calculated spec-compliant `257 Mbps` timings: `CLKOUT = 0x0918`, `LN0/LN1 = 1d 19 03 04 01 03 04 a0`, `CKLN = 1d 09 03 04 01 03 04 a0`.
  - `MXO4300 @ 0x40` readback: `DEVICE_ID = 41 2b 40 43` (`0x43402b41`), `USERCODE = 16 81 98 08`, `STATUS (0x3C) = 00 08 01 00` (`DONE=1 EN=0 BUSY=0 FAIL=0`), `FEABITS = ff ff`.
  - **Stock `mxo` driver string & disassembly audit (`unpacked/Image`; `kallsyms.txt` addresses are zeroed):**
    - No runtime I2C configuration/enable registers exist on `MXO4300`; all I2C commands are strictly for NVCM flashing/verification (`CMD_ISC_ENABLE`, `mxo_program_cfg`, `mxo_verity_*`).
    - **`mxo_power_ctrl` is at `0x55e6d8`** (corrected from earlier `0x55cff0`), with 3 callers: `0x55e3f0` (probe, which waits **`50 × 1 ms = 50 ms`** after `mxo_power_ctrl(1)` before probing I2C), `0x561138` (`mxo_suspend`), and `0x5611f0` (`mxo_resume`).
    - **`mxo_parse_dt` (`0x55de70..0x55e18c`) & `live_fdt.dts`:** `gpio98` (`fpga_12v_core_en_gpio`) has flag `0x00` (active-high), while `gpio39` (`reset_gpio`), `gpio37` (`standby_gpio`), and `gpio28` (`program_enable_gpio`) have flag `0x01` (active-low). **`gpio28` is configured as input** (`0x51cc38`, `gpiod_direction_input`) and never driven by `mxo_power_ctrl(1)` (whereas `v12` drove `gpio28 = out high`).
    - `mxo_power_ctrl` calls both `0x51ce88` (`gpiod_direction_output_raw`) and `0x51e660` (`gpiod_set_value`); confirm exact pin-level polarity of active-low `gpio37`/`gpio39` next session.
    - `tps6518x_vcom_enable` (`0x5ea284`) / `tps6518x_vcom_disable` (`0x5ea2a0`, masks `reg 0x01 &= 0x2f`) exist in `Image`; there is no `tps6518x_display_enable` string.

---

## 7. Complete Matrix of Fixes Attempted

| Build / Run | Change Tested | `dsi_err_worker` (`status=5` = `TIMEOUT\|FIFO`) | `DCS [3a 07]` | Result on Panel |
| --- | --- | --- | --- | --- |
| `v6` (`dry-run`) | First `CONFIG_DRM_MSM=y`, `SYNC_PULSE`, `SWAP_GRB` | 1 at boot (`t=0.62s`) | Not sent | `/dev/dri/card0` + `/dev/fb0` live, I2C timed out because `l16`/`l17`/`l18`/`onyx-vsys` disabled by regulator core |
| `v6b` (`live 6`, no `0x01` write) | Added `regulator-always-on;` on 4 rails | 1 at boot | Not sent | `pwrgood` failed safely (`reg0x01=0x00`), shut down cleanly |
| `v6b` (`live 6`, `0x01: 0x0f→0x8f`, stripes) | Initial guessed timing (`SDSP` active-HIGH!) | 1 at boot | Not sent | **`pwrgood=0xfa` at `16 ms`!** Screen changed from clean splash → vertical lines |
| `v6b` (`live 12`, solid, inverted `SDSP`) | Fixed `SDSP`/`GDSP` active-LOW polarity | 1 at boot | Not sent | Slightly greyer vertical lines |
| `v6b` (`live 15`, `R↔G` swizzled) | Swapped `R↔G` in userspace | 1 at boot | Not sent | No visible change |
| `v6b` (`live 15`, exact formula, `mode 0`) | `GDCLK_LOW=37`, `SDLE=[9,20)`, `SDSP LOW [28,280)`, `GDSP LOW` at `x=169`, raw `v` | 1 at boot | Not sent | Same vertical lines / row-wise streaks on Star logo |
| `v6b` (`live 15`, `mode 1` `R↔B`) | Swapped `R↔B` (`XRGB8888` ↔ `ABGR8888`) | 1 at boot | Not sent | No change |
| `v6b` (`live 15`, `mode 2` `BGR→GRB`) | Rotated channels | 1 at boot | Not sent | No change |
| `v6b` (`live 15`, `mode 3` `R↔G`) | Swapped `R↔G` with exact formula | 1 at boot | Not sent | No change |
| `v7` (`live 15`, `mode 0`) | `NON_BURST_SYNCH_EVENT` + `GPIO 82` reset `<1 10, 0 10, 1 10>` + `dcs_write_buffer({0x3a, 0x07})` | **Firing every `11.11 ms` (`89.97 Hz`)!** | Failed `-22` (`-EINVAL`) | Same vertical lines / no change |
| `v8` (`live 15`, `mode 0`) | `SYNC_PULSE` + `GPIO 82` reset + `mipi_dsi_dcs_set_pixel_format(0x07)` | **1 total** (boot only!) | Failed `-22` (`-EINVAL`) | Same vertical lines |
| `v9` (`live 15`, `mode 0/1/3`, old timing) | Added **`ctx->panel.prepare_prev_first = true;`** + read-only `MXO4300` status (`0x3C`) | **1 total** (boot only!) | **`Sent LP DCS [3a 07] OK`!** | `MXO4300 status(0x3C) = 0x00080100`. Still same vertical lines |
| `v9` (`live 15`, `mode 1/0/3`, **bit-exact timing**) | Fixed `H_RIGHT=17`, `H_ACTIVE_PIX=256`, `SDSP x=[37,292]`, `GDSP y=2 x=169` (`2` lines), `GDCLK` LOW on `V_DOWN` | **1 total** | **`OK`** | Still same vertical lines across all 3 `CTRL` byte positions |
| **`v9` (`--zero 15 1`, clean splash)** | All-zero `fb0` (`GDOE=0, SDOE=0, GDCLK=0`) + HV ON | **1 total** | **`OK`** | **Same vertical lines — proves `fb0` is not yet controlling the panel!** |
| **`v10` (`live 15 1`, `fb0` + direct DRM `ABGR8888`)** | DT-gated **stock `14nm` D-PHY timings** + `t_clk_post=0x0e, t_clk_pre=0x36` (verified in HW) | **1 total** | **`OK`** | Still same vertical lines (both `fb0` and `/dev/dri/card0` `ABGR8888` `SETCRTC` + `DIRTYFB`) |
| `v11` (`live 15`, direct DRM `ABGR8888`) | `NON_BURST_SYNCH_EVENT` + stock PHY timings + `prepare_prev_first` | **Still 90 Hz storm (`440 suppressed`)** | **`OK`** | Still same vertical lines (reverted `panel-onyx-c69-stub.c` back to `SYNC_PULSE`) |
| `v11` (`live 15`, `TPS 0x3f→0xbf`) | Added `VCOM_EN` (`0x10`) + `V3P3_EN` (`0x20`) in `TPS6518x reg 0x01` (matching stock `0x5e9aa4`) | 90 Hz storm | **`OK`** | `TPS after VCOM: 0x01=3f 0x03=a4 0x0f=fa`, still same vertical lines |
| `v12` (`--zero 15 1`, kernel MXO) | Moved `MXO4300` power-on/reset (`98,28,37,39`) into `panel-onyx-c69-stub.c` `prepare()` before `DCS [3a 07]`; added `bias-pull-up` on `gpio47` | 1 at boot (`status=7`) | **`OK`** | `pwrgood OK at 16 ms (gpio=1, reg0x0f=0xfa)`; `DSI0_FIFO_STATUS=0x11551011`; still vertical lines |
| **`v12` Check 4 (`fb0/blank=4` + `--zero 15 1`, clean splash)** | **`DSI0`/`DPU` completely OFF (`active=0`)** + HV ON | N/A (`DSI0` off) | N/A | **EXACT SAME vertical lines — Case B proven (HV on un-driven/unlocked panel)!** |
| `v13` (HV OFF gate) | `NON_BURST_SYNCH_EVENT` + mainline spec `257 Mbps` timings (`CLKOUT=0x0918`) + kernel MXO | **90 Hz `status=7` storm** (`439 suppressed`) | **`OK`** | `FIFO_STATUS=0x11441010`; `DLN0_PHY_ERR=0x00088888`; HV not run |
| **`v14` (`--zero 15 1` & `--live 15 1`, old `0x0f→0x8f`)** | DT-gated **`qcom,dsi-no-bllp-power-stop`** (`VID_CFG0=0x0130`) + `SYNC_EVENT` + spec `257 Mbps` timings | **`err_count=2`** (storm killed!) | **`OK`** | `TIMEOUT_STATUS=0x0`; `FIFO_STATUS=0x11551011`; still vertical lines (because `V3P3_EN` was `0`!) |
| **`v14` (`V3P3_EN: 0x20→0x3f→0xbf`, `--zero` & `--live 0..5` & direct DRM `ABGR8888`)** | Enabled **`V3P3_EN` (`0x20`, 3.3 V glass logic supply)** 5 ms before HV; verified `TPS6518x 0x00..0x10` (`INT1/2=0x00, PG=0xfa, 0x01=0x3f`); verified GPIOs `28,37,39,54,82,98` physically `out high` & `47` `in high` | **`err_count=2`** | **`OK`** | **Vertical lines completely GONE!** Screen stays 100% clean across `--zero`, `fb0` modes `0..5` (`FBIOPAN_DISPLAY`), and direct DRM `ABGR8888` (`SETCRTC` + `DIRTYFB`) — zero flash/pixel motion yet |
| **`v14` (brute-force `0x00FFFFFF`/`0x00000000` checkerboard, direct DRM `ABGR8888`)** | Swizzle-agnostic all-bits toggle (`15` frames, `V3P3_EN`+HV ON, `msync` + `DIRTYFB`, verified `fb` readback & `SSPP0`) | **`err_count=2`** | **`OK`** | **100% motionless** *(note: `00` and `11` on `D[15:0]` are both no-drive codes on `ED060XH7`, so this test was invalid for proving pixel motion)* |
| **`v12` + `V3P3_EN` (`--zero 15 1` & `--live 15 0..5`)** | `VID_CFG0=0x9030` (`SYNC_PULSE` + `BLLP_POWER_STOP \| EOF_BLLP_POWER_STOP`) + `td4330` PHY timing override + kernel-owned `MXO4300` + `V3P3_EN` (`0x20→5ms→99=1→0x3f→0xbf`) + `FBIOPAN_DISPLAY` + `3000 ms` neutral pause | **`err_count=1`** (boot `status=7` only) | **`OK`** | `pwrgood OK` (`11–17 ms`), `TPS 01=3f 07/08=00 0f=fa`; **`--zero` clean, modes `0, 1, 2, 3, 4, 5` all NO change** on clean Star splash |
| **`v15` (spec `257 Mbps` PHY, `50 ms` wait, `gpio28` input)** | `VID_CFG0=0x9030` + `SYNC_PULSE` + spec timings + `50 ms` FPGA reset wait + `gpio28` `GPIOD_IN` (reads `1`) | **`err_count=1`** (boot `status=7` only) | **`OK`** | **`LANE_STATUS (+0x0a8) = 0x1f0f` on 500k/500k reads!** Zero HS TX; `--zero` & `--live 15 1` no change |
| **`v14` diagnostic (`DSI_SOFT_RESET` + `TPG` + stock 3 regs)** | `SOFT_RESET (0x118)` cleared `STAT0=0, FIFO=0x11111010, LANE=0x1f1f`; `TPG=0x15` hit `d0_lo=d1_lo=200k/200k` (`FIFO=0x11001010`); **adding stock `+0x0bc=0x3fd08, +0x0a4=0x10100, +0x1e4=0x1` + `VID_CFG0=0x9130` unlocked `W=301` HS TX!** | `status=6` at 90 Hz (`TMO=0`) | **`OK`** | **`d0_lo=d1_lo=198,862/200,000` (99.43% HS TX)!** `--zero` clean; `mode 1` drew crisp right-side dotted lines; `mode 4` denser; `mode 5` (accumulated) filled screen + striped `STAR` |
| **`v16` (known-good HS-TX checkpoint!)** | Baked `qcom,dsi-stock-vid-timing-regs` (`+0x0bc=0x3fd08, +0x0a4=0x10100, +0x1e4=0x1`) after `dsi_sw_reset()` + `VID_CFG0=0x9130` + spec `257 Mbps` timings + `50 ms` wait + `gpio28` input | `status=6` at 90 Hz (`TMO=0`) | **`OK`** | **Verified at boot: `d0_lo=496,941 / d1_lo=496,929` of `500k` (99.39% HS TX), `FIFO=0x11441010`.** On clean splash: `mode 5` alone = no change; **`mode 4` Run 1 = right `~1/3` grey + dotted lines; `mode 4` Run 2 = FULL SCREEN (`100%`) grey + dotted lines (`STAR` stayed solid black); Run 3 (`25` fr) = darker.** |
| **`v16` (`--spatial 25 4` on fresh clean splash)** | 3-band DC-balanced test (`y=[7..250]` `0x5555→0xAAAA`, `[251..500]` `0x0000 HOLD`, `[501..764]` `0xAAAA→0x5555`, `5000 ms` hold after Phase A) | `status=6` at 90 Hz (`TMO=0`) | **`OK`** | **Same right `~1/3` grey gradient + horizontal dotted lines as `mode 4` Run 1** — no 3 distinct bands, left `1/3` stayed clean white. |
| **`v16` (`--nop 15 4` → `--nop 250 4` on fresh clean splash)** | `CTRL` timing skeleton + **`D[15:0]=0x0000` everywhere** (NO `0x5555`/`0xAAAA`, NO `3000 ms` pause) | `status=6` at 90 Hz (`TMO=0`) | **`OK`** | **`--nop 15 4` (`~166 ms`) = 100% CLEAN; `--nop 250 4` (`~2.8 s`) = FULL-SCREEN grey mesh + horizontal dotted lines!** Proves the grey drift came from holding `CTRL`+HV on for `2.8–5.0 s`, NOT from `D[15:0]`. |
| Reboot to Android | `reboot -f` | N/A | N/A | Screen cleared back to 100% normal in `~16 s` |

---

## 8. References Consulted

- Local stock dumps/disassembly: `live_fdt.dts`, `dtbo` (`entry_0.dts`), `twrp_dmesg_full.txt`, `kallsyms.txt`, decompressed stock `Image` (`ebc_set_timing_buf_16bits_v1/v2`, `tps6518x_*`, `mxo_power_ctrl`).
- Mainline Linux `v6.19.14`: `arch/arm64/boot/dts/qcom/{agatti.dtsi,pm4125.dtsi,qrb2210-rb1.dts}`, `drivers/gpu/drm/msm/dsi/dsi_host.c`, `drivers/gpu/drm/msm/registers/display/dsi.xml`, `drivers/gpu/drm/panel/panel-xinpeng-xpp055c272.c`.
- Community repos & docs:
  - `Zeusx212/android_device_onyx_c69` (working TWRP 11 atomic DRM `Plane 68` + `ABGR8888` fix)
  - `7sarus/android_device_onyx_c69` (original C69 TWRP tree)
  - `spavikevik/palma2pro-eos` (Qualcomm SDE/EBC DRM notes & HV safety warnings)
  - `modos-labs/glider` & `ED060XH7` parallel timing / 2-bit data encoding documentation (`SPH`, `SPV`, `LE`, `OE`, `CL`, `01`=-15V / `10`=+15V)
  - Reddit `r/OnyxBooxC69`, `r/Onyx_Boox`, `r/eink` (`PaperOS`, `MXO1300`/`MXO4300` discussions)

---

## 9. Top Open Questions & Decisive Next Step

1. **Why did `DCS [3a 07]` fail with `-EINVAL` (`-22`)? — SOLVED in `v9`!**
   - `dsi_host_transfer()` returns `-EINVAL` if `!msm_host->power_on`. Setting **`ctx->panel.prepare_prev_first = true;`** fixed it immediately (`Sent LP DCS [3a 07] OK`).
2. **Is `MXO4300` loaded & healthy? Are there I2C config registers? — VERIFIED in `v9`/`v10`!**
   - `DEVICE_ID = 41 2b 40 43`, `USERCODE = 16 81 98 08`, `STATUS (0x3C) = 00 08 01 00` (`DONE=1, EN=0, BUSY=0, FAIL=0`), `FEABITS = ff ff`.
   - Stock `mxo` driver has **no** runtime I2C config/enable registers; runtime control is strictly GPIOs `98`, `28`, `37`, `39`.
3. **Is `fb0` / `fbcon` / `XR24` swizzle or `TPS6518x` `0x30` bits the cause? — RULED OUT!**
   - Even `--zero` (all-zero `fb0`) from a clean splash produced the exact same vertical lines.
   - Direct `/dev/dri/card0` `ABGR8888` (`0x34324241`) `SETCRTC` + `DIRTYFB` confirmed `SSPP0 UNPACK = 0x03010002` — same vertical lines.
   - Stock `14nm` D-PHY timings + `t_clk_post=0x0e, t_clk_pre=0x36` (`v10`, verified in HW) — same vertical lines.
   - `NON_BURST_SYNCH_EVENT` (`v11`) still storms `dsi_err_worker: status=5` every `11.11 ms` even with stock PHY timings + `DCS [3a 07] OK` — reverted to `SYNC_PULSE`.
   - `TPS6518x reg 0x01 = 0x3f → 0xbf` (`VCOM_EN` + `V3P3_EN` set, matching stock `0x5e9aa4`) — same vertical lines.
4. **Decisive next step — `v15` (spec `257 Mbps` PHY timings + `VID_CFG0=0x9030` + stock probe delay & `gpio28` input):**
   - Drop the **`td4330`** PHY timing override (`hs_prep=0x09` ≈ `280 ns` vs. ~`108 ns` D-PHY max at `32.12 MHz` byteclk) so mainline uses its spec-compliant `257 Mbps` 14nm timings.
   - Wait **`50 ms`** after FPGA reset release before DCS and video (matching stock caller `0x55e3f0`).
   - Leave **`GPIO 28`** (`program_enable`) as input and log the level it reads.
   - Confirm whether `mxo_power_ctrl` calls `gpiod_set_raw_value` or `gpiod_set_value` (with active-low DT flags, "driven `1`" flips pin polarity between the two).
   - Check whether `dsi_epdc_cmd` has its own `qcom,mdss-dsi-panel-phy-timings` in `live_fdt.dts`.
   - With HV OFF and video running, rapidly poll `DSI0` `LANE_STATUS (+0x0a8)` and count how often `DLN0/1_STOPSTATE` (bits `0` and `1`) are set — verifying whether lanes actually return to LP-11 under `VID_CFG0=0x9030`.
   - If `VID_CFG0=0x9030` and no error storm, run `--zero`, then `--live 15 1`, then the remaining modes (`0, 2..5`).
   - **If `v15` also shows nothing:** stop tweaking DSI settings and trace the functions passed to `register_ebc_transiver_ops()` in stock `Image` to find any per-update step absent from probe/resume.
5. **Minor DTS note:** `pg_gpio` (`gpio47`) reads `0` even when `reg 0x0f = 0xfa`; stock `live_fdt.dts` sets `bias-pull-up` on `gpio47` (already added in `v12`).
