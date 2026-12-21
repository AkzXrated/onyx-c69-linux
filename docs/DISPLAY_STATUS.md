# E-Ink Display Bring-Up Status (`C69_M_STAR`, Mainline Linux `v6.19.14`)

> **Purpose:** Self-contained technical handoff summarizing everything verified live, every fix attempted, every reference consulted, and the exact open questions blocking clean solid fills on the **Onyx Boox C69HD / Star Education (`C69_M_STAR`)** E-Ink panel under mainline Linux `v6.19.14`.
>
> **Safety notice:** No serial numbers, MAC addresses, local paths, or proprietary firmware blobs are included. All mainline tests run strictly in RAM via `fastboot boot` (stock Android 11 on Slot A untouched).

---

## 1. Current Status & Exact Symptom

- **What works:**
  - Mainline Linux `v6.19.14` boots via `scripts/dtb_shim.S` with `CONFIG_DRM_MSM=y`, `DPU rev 0x60050000`, `/dev/dri/card0`, `/dev/fb0` (`msmdrmfb`, `301×769`, `32 bpp`, `stride 1280`), zero SMMU faults, zero MDP underruns.
  - All DSI/DPU/PLL clocks lock at exact stock frequencies (`21.413 MHz` pixel clock, `32.1195 MHz` byte clock, `192 MHz` MDP clock).
  - `TPS6518x @ 0x68` powers up cleanly to `pwrgood = 0xfa` (`pg_gpio = 1`) in `10–17 ms` and shuts down cleanly (`RC=0`).
  - `MXO4300 @ 0x40` responds to Lattice `READ_DEVICE_ID` (`0xE0 0 0 0`) with `0x43402b41`.
  - **The panel visibly reacts** when `scripts/eink_test.c --live` runs, and rebooting back to stock Android 11 restores the screen 100% cleanly (zero panel harm).
- **Exact symptom (the problem to solve):**
  - Instead of turning solid black or solid white, the Star Education splash screen becomes **streaked with horizontal/vertical lines** (depending on orientation: crisp row-wise streaks cutting across the Star logo along the edge, with most of the panel staying light grey/white).
  - Tested across all 4 byte-lane swizzles (`0=raw`, `1=R↔B`, `2=BGR→GRB`, `3=R↔G`), both traffic modes (`SYNC_PULSE` and `NON_BURST_SYNCH_EVENT`), and with/without `GPIO 82` reset — **still produces the same streaked vertical-line glitch.**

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

Horizontal formula verified directly at `0x550ed8`–`0x550ee0`:
```text
GDCLK_LOW  = left(11) - (hsync(17) >> 1) + (hsync(17) << 1) = 11 - 8 + 34 = 37
GDCLK_HIGH = LINE_TIME(301) - GDCLK_LOW(37) = 264
```
*(Discrepancy to double-check: `1024 / 4 = 256` data words vs `301 - 11 - 17 - 21 = 252`. We used `H_ACTIVE_PIX = 252` in `eink_test.c` after initially trying `256`.)*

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
| `v9` (`live 15`, `mode 0/1/3`) | Added **`ctx->panel.prepare_prev_first = true;`** + read-only `MXO4300` status (`0x3C`) | **1 total** (boot only!) | **`Sent LP DCS [3a 07] OK`!** | `MXO4300 status(0x3C) = 0x00080100` (`DONE=1 EN=0 BUSY=0 FAIL=0`). Still same vertical lines (`mode 2` not yet re-run on `v9`). |
| Reboot to Android | `reboot -f` | N/A | N/A | Screen cleared back to 100% normal in `21 s` |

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

## 9. Top Open Questions for External AI / Reviewer

1. **Why did `DCS [3a 07]` fail with `-EINVAL` (`-22`)? — SOLVED in `v9`!**
   - `dsi_host_transfer()` returns `-EINVAL` if `!msm_host->power_on`. Setting **`ctx->panel.prepare_prev_first = true;`** fixed it immediately (`Sent LP DCS [3a 07] OK`).
2. **Is `MXO4300` loaded & healthy (not stuck in programming/busy)? — VERIFIED in `v9`!**
   - Lattice `READ_STATUS` (`0x3C 0x00 0x00 0x00`) returned **`0x00080100` (`DONE=1, EN=0, BUSY=0, FAIL=0`)**.
3. **Why does `fb0` (`msmdrmfb`, `XR24`) + `qcom,dsi-rgb-swap-grb` give streaks instead of solid fills across all 4 swizzles?**
   - Remember `msm_dsi` writes `DSI_VID_CFG1_RGB_SWAP(SWAP_GRB)` — what about **MSB/LSB bit order**, **active-HIGH vs active-LOW `GDOE`/`SDOE`/`SDLE`/`GDCLK`**, **24-bit wire packing** (`RGB888` vs `BGR888` inside `msm_dpu` `XR24`), or **`SWAP_RGB (0)`** vs **`SWAP_GBR (5)`** / **`SWAP_BRG (3)`** / **`SWAP_RBG (1)`**?
4. **Why did `NON_BURST_SYNCH_EVENT` (`v7`, matching DTBO!) cause `DSI_ERR_STATE_TIMEOUT | DSI_ERR_STATE_FIFO` (`status=5`) every `11.11 ms` while `SYNC_PULSE` (`v6b`/`v8`) did not?**
   - Notice `porches = 2, 2, 2` (`hfp=2, hbp=2, hpw=2, vbp=2, vfp=2, vpw=2`) and `t_clk_pre = 0x36`, `t_clk_post = 0x0e`. Could mainline's `dsi_phy_14nm` calculated `t_clk_pre`/`t_clk_post` or `HSA/HBP/HFP` power-stop bits differ from stock `qcom,mdss-dsi-panel-phy-timings`?
5. **Does `/dev/fb0` need explicit `FBIOPAN_DISPLAY` or `DRM_IOCTL_MODE_ATOMIC` / `DIRTYFB` after `mmap` writes, or does `msmdrmfb` scan out continuously?**
   - Note: `plane[35]` is continuously bound to `crtc-0` (`enable=1, active=1`) with `msm` video mode enabled — checking whether cache flushing or `fb` panning matters.
