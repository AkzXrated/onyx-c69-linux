# E-Ink Display Bring-Up Status (`C69_M_STAR`, Mainline Linux `v6.19.14`)

> **Purpose:** Concise, verified handoff summarizing current status, hardware chain, stock disassembly findings, every test run, and the next steps blocking clean solid fills on the **Onyx Boox C69HD / Star Education (`C69_M_STAR`)** E-Ink panel under mainline Linux `v6.19.14`.
>
> **Safety notice:** No serial numbers, MAC addresses, local paths, or proprietary firmware blobs are included. All mainline tests run strictly in RAM via `fastboot boot` (stock Android 11 on Slot A untouched).

---

## 1. Current Status & Key Findings (`v18` Milestone — 3/3 Boots Reliable, Vblank DRM Verified!)

- **Known-good checkpoints preserved:** `out/c69-mainline-shim-v16.img`, `out/c69-mainline-shim-v17diag.img`, `out/c69-mainline-shim-v17.img`, and **`out/c69-mainline-shim-v18.img`** (3/3 boots reliable with zero manual pokes!).
- **🎉 `v18` PROVEN 3/3 ON FRESH BOOTS (`2026-12-27`):**
  - **Root cause of Boot #2 stuck-on-splash isolated:** `v17` (with `qcom,dsi-t-clk-post=<0x0e>`, `qcom,dsi-t-clk-pre=<0x36>` = `0x0e36` from boot, zero `c69diag`) **still stuck on Star logo**, then **immediately woke** when running just `LP-11 → DSI_SOFT_RESET (+0x118) → restore → HS` with `0x0e36` unchanged!
  - **Baked cleanly into `v18`:** `msm_dsi_host_c69_resync()` in `patches/dsi-host-c69.patch` (`b = msm_host->ctrl_base - 4`, since `ctrl_base` is `0x5e94004` on 6G v2.4) scheduled `200 ms` after `onyx_c69_stub_enable()`.
  - **3/3 fresh Android→fastboot→RAM boots passed** (`FIFO=0x11001010`, `95.6–95.7%` HS, `TMO=0`, `CLKOUT=0x0e36`, 1–3 transient `status=6` on reset only, **`0` ongoing errors**): every boot flashed **solid BLACK → solid WHITE** on `--live 15` and stayed **100% untouched WHITE** on `--zero 15`!
- **🎉 Double-buffered DRM `ABGR8888` vblank page flips ([scripts/eink_drm_flip.c](../scripts/eink_drm_flip.c)):**
  - Eliminated the moving ghost square & tearing completely (`F`, `64×64` square, inset `4 px` border, corner-to-corner diagonal are museum-quality razor-sharp; only a faint single-pixel vertical coupling trace under `F`'s stem remains on raw single-pulse `01`).
  - **Sub-byte bit order proven (`--comb` vs `--comb-rev`):** `shift = 6 - 2*(sy%4)` (**`MSB→LSB: 6, 4, 2, 0`**) produced a laser-straight 2-px diagonal; `shift = 2*(sy%4)` shattered it into a **4-px dashed sawtooth**!
  - **🎉 1-bit DU UI status card & partial updates verified ([scripts/eink_ui_demo.c](../scripts/eink_ui_demo.c)):** rendered full `758×1024` inverted header (`ONYX C69HD / MAINLINE LINUX 6.19.14`), 5 crisp status rows, progress bar, `1px/2px/4px/8px` checkerboards (1 px = smooth uniform 50% grey, 8 px = razor-sharp chess tiles), and **5 spotless zero-flash partial updates (`00/05 → 05/05`)** with zero ghosting, zero tearing, zero DSI errors, and HV safely OFF between ticks!
- **Fixed strict `pwrgood` check in [scripts/eink_test.c](../scripts/eink_test.c):** line `214` now requires `pg_pin == 1 && pg_reg == 0xfa` (matching `scripts/eink_drm_flip.c`).
- **🎉 FIRST SOLID BLACK-THEN-WHITE FILL ON MAINLINE LINUX `v6.19.14` (`2026-12-27`):**
  - **Root cause found & fixed:** stock `vfp=2, vbp=2, vpw=2` leaves only `6` vertical blanking lines, below QCM2290 DPU's `prog_fetch_lines_worst_case = 24` lines (`dpu_6_5_qcm2290.h:89`), causing `VIDEO_MDP_FIFO` + `DLN0/1_HS_FIFO` overflow/underflow on **990/990 frames**.
  - **Fix in `panel-onyx-c69-stub.c` (`v17diag`):** raised only vertical porches to **`vfp=20, vbp=20, vpw=2` (`vtotal=811`)** while keeping stock horizontal geometry (`h=301+2+2+2=307`) and stock link/line rate (**`21,413 kHz` ≈ `86.0 Hz`**).
  - **HV-off 60 s verification:** `Sent LP DCS [3a 07] OK`, zero `low vbp+vfp` warning, `dsi0pll = 21,413,000 Hz`, `dsi0pllbyte = 32,119,500 Hz`, `ACT_H=0x01310004`, `ACT_V=0x03170016`, `TOT=0x032a0132`, `INTF1 VPER=0x0003cc91`, `PFETCH=0x0003ca2c`, `FMT=0x00002100`, **`FIFO=0x11001010`**, `TMO=0`, `INTR=0xaa21aa00`, `MASK=0x13ff3be0`, **`95.4–95.6%` HS TX** (`d0_lo=190,803→191,240`, `d1_lo=190,791→191,249`), `INTF1_FC` advancing cleanly (`0x0738 → 0x078d` in 1 s → `0x1156` at 30 s → `0x1b75` at 60 s ≈ `86.3 Hz`), **ZERO `dsi_err_worker` / ZERO `c69diag` errors for 60+ s!**
  - **Strict two-part HV pass gate (Boot #1, `rc=0`, still `0` errors after all runs):**
    1. **`--live 15 1`** (`mode 1` = exact stock `AB24 + SWAP_GRB` byte order, `pwrgood OK at 18 ms`, `01=3f 07/08=00 0f=fa`): **100% solid BLACK screen, then 100% solid WHITE screen!** (Post-run: `d0_lo=191,032 d1_lo=191,034`, `FIFO=0x11001010`, `FC=0x2563`, `0` errors.)
    2. **`--zero 15 1`** (`pwrgood OK at 13 ms`): **100% untouched solid WHITE!** (Post-run: `d0_lo=191,269 d1_lo=191,270`, `FIFO=0x11001010`, `FC=0x35e0`, `0` errors.)
    3. **`--zero 250 1` ×2** (`~2.80 s`, `pwrgood OK at 11 ms`): **100% untouched solid WHITE!** (`0` errors.)
  - **🎉 Boot #2 wake breakthrough (`CLKOUT=0x0e36` + `LP-11 → SOFT_RESET → HS`) & full-screen `758×1024` geometry solved (`2026-12-27`):**
    - Boot #2 initially showed an **untouched Star splash** despite identical `FIFO=0x11001010`, `95.6%` HS, `TMO=0`, `0` errors, live `MISR_VAL` (`fb0=0 → 0xbd7adc77`, `fb0=0xFF → 0xb1dd7406`), all 6 swizzles `0..5`, `fb0/blank: 4 → 0`, AND even a cold `MXO4300` power-cycle (`GPIO 98/37/39`).
    - **What woke Boot #2 immediately:** `LP-11 → DSI_SOFT_RESET (+0x118) → CLKOUT_TIMING (+0x0c4) = 0x0e36` (stock `t_clk_post=0x0e, t_clk_pre=0x36`) + 3 stock timing regs → HS (`FIFO=0x11001010`, `d0_lo=191,359`, 1 transient `c69diag[0]` during reset) → **`--live 15 1` flashed solid BLACK → clean WHITE!**
    - **Full pixel format & orientation photo-verified (`eink_geom` → `eink_packtest` → `eink_geom2`):**
      - `eink_geom` (`8 px/word`, `x=37..164`): razor-sharp `F`/border/diagonal/rect stopped at **EXACTLY 50% height (`2:1` compressed)**!
      - `eink_packtest` (4 bands across `x=37..292`): **`0x0055` (`byte[0]` only)** painted `0%..25%` & `50%..75%` solid black; **`0x5500` (`byte[1]` only)** stayed **100% empty white!**
      - **`eink_geom2` (`4 px/word` in `byte[0]`, `x=37..292`):** **full-screen, razor-sharp upright portrait `F`, perfect `64×64` square, inset `4 px` border, and corner-to-corner diagonal!** (`INTF_PANEL_FORMAT=0x2100` lost zero bits!)
      - **Ghosting clue:** faint ghost square shifted from `sx ≈ 320` (first `eink_geom2`) to `sx ≈ 0` (second `eink_geom2` after clean flash) — proves **in-place `fb0` / `usleep` tearing** (or frame-boundary slip) rather than fixed hardware crosstalk!
- **What works:**
  - Mainline `v6.19.14` boots via `scripts/dtb_shim.S` with `CONFIG_DRM_MSM=y`, `DPU rev 0x60050000`, `/dev/dri/card0`, `/dev/fb0` (`msmdrmfb`, `301×769`, `32 bpp`, `stride 1280`), zero SMMU faults, zero MDP underruns.
  - Exact stock clocks lock (`21.413 MHz` pixel, `32.1195 MHz` byte, `192 MHz` MDP); `PLL_RESET_SM_READY_STATUS (+0x8cc) = 0x2f`.
  - **`DSI0` HS TX works (`99.39%` active on both data lanes)** after adding the 3 writes from vendor `dsi_ctrl_hw_cmn_set_video_timing` (`0xd6d5d8..0xd6d608`) **after `dsi_sw_reset()`** in `dsi_host.c`:
    - `REG_DSI_HS_TIMER_CTRL (+0x0bc) = 0x0003fd08` (mainline wrote `0x0000ffff`)
    - `+0x0a4 = 0x00010100` (MISR video ctrl, 1 frame)
    - `+0x1e4 = 0x00000001` (self-clearing timing flush)
    - Plus `VID_CFG0 = 0x00009130` (`NON_BURST_SYNCH_EVENT | BLLP_POWER_STOP | EOF_BLLP_POWER_STOP`) and `VID_CFG1 = 0x00004000` (`SWAP_GRB = 4`).
    - Boot readback on `v16`: `POLL 500000: d0_lo=496941 d1_lo=496929 d0_hi=3059 d1_hi=3071 ck_hi=0`, `or=0x1f0f and=0x1f0c`, `TIMEOUT=0x00000000`, `FIFO=0x11441010` (`MDP_OVERFLOW=0`, **`DLN0/1_HS_FIFO_OVERFLOW` bits 18/22 = `0x00440000` still set**).
  - **`TPS6518x @ 0x68` with `V3P3_EN (0x20)`** powers up cleanly (`pwrgood = 0xfa`, `pg_gpio = 1` in `11–17 ms`; `01=3f 07/08=00 0f=fa`), eliminating all HV-on-unpowered-logic vertical lines.
  - **`MXO4300 @ 0x40`** returns `DEVICE_ID = 0x43402b41`, `USERCODE = 16 81 98 08`, `STATUS (0x3C) = 00 08 01 00` (`DONE=1 FAIL=0`).
  - **`v16` panel tests (`2026-12-22` & `2026-12-25`):**
    - **`2026-12-22`:** `--zero 15 1` clean; `mode 5` alone none; `mode 4` Run 1 right `~1/3` grey + dotted lines, Run 2 100%, Run 3 darker; `--spatial 25 4` same right `~1/3`; `--nop 15 4` clean; `--nop 250 4` (`2.8 s`) full-screen grey woven mesh + white stripes on `STAR`.
    - **`2026-12-25` — HUGE course correction (disproved "`CTRL` alone" theory!):**
      - **Boot `20:07` (`FIFO=0x11441010`, `ERR=0x00088888`):** `--live 20 1`, `--live 20 4`, `--zero 250 1`, `--nop 250 3`, `--nop 250 0`, `--spatial 60 1`, `--spatial 250 1`, and `--nop 250 4` (even after `echo 0 > fb0/blank`, verified `0x36` in `/dev/fb0`) **all stayed 100% clean** — so those `wire[0]`/`wire[1]`/`--zero` results were inconclusive.
      - **Boot `20:26` (fresh Android reboot → `v16`, `d0_lo=198,823`, `FIFO=0x11441019`, `ERR=0x00089888`):**
        - `--nop 250 4` (`0x7e0000`, first run) → right `~20%` grey gradient + faint vertical weave + dotted lines.
        - `--spatial 250 1` (`0x7e0000`, `mode 1` stock `AB24 + SWAP_GRB`, `2.5 s` HV-OFF standby pause) → **no 3 bands; spread to 100% full screen at higher intensity** (`STAR` stayed solid black).
        - `--nop 250 4 0x0e0000` (no `GDOE | SDOE | SDLE`) → **still darkened & added lines** (`~10%` clean strip near right).
        - **`--nop 250 4 0x000000` (literal all-zero `fb0`: `D=0` and `CTRL=0`!) → still darkened!**
      - **Boot `20:36` (fresh Android reboot → `v16`):**
        - `--nop 250 4 0x000000` with `DSI0_CTRL = 0x132` (`ENABLE=0`, `d0_lo=d1_lo=200k`, `FIFO=0x11551010`): **100% clean**.
        - Re-run of `--nop 250 4 0x000000` with `DSI0_CTRL = 0x133` restored (`d0_lo=198,717`, `FIFO=0x11441019`, `w1c_100ms=0x11551011`, `ERR=0x00089888`): **still 100% clean!**
      - **What this means:** Huge course correction — **both** the "`CTRL` byte alone" theory (2026-12-22) **and** a naive "`0x132` vs `0x133` always darkens" conclusion are ruled out. `v16` shows **boot-to-boot/state sensitivity** (Boot `20:26` darkened on all 4 runs including all-zero `fb0`, while Boots `20:07` and `20:36` stayed clean with `DSI0_CTRL=0x133`!). That means `eink_test.c` timing/swizzle tweaks are **not** the blocker — we must capture `DSI0`'s raw errors (`dsi_error()` pre-W1C in `v16diag`) and restore stock link parity (`phy-timings`, `EOT`, `LANE_CTRL`, `post_enable` DCS, video pause mode).
  - **`v16diag` pre-W1C error capture (3 fresh boots, HV strictly OFF — [docs/v16diag_3boot_log.txt](v16diag_3boot_log.txt)):**
    - Period is exactly **`~11.11 ms` (`90 Hz`)** across every single frame on all 3 boots!
    - **Boot 1 (`n=990`):** `fifo_b0=978`, **`fifo_b3=990`**, **`fifo_b18=990`**, **`fifo_b22=990`**, **`lp0=980`**, `phy_oth=0`, `tmo=0`, `clk=0`, `ack=0`.
    - **Boot 2 (`n=990`):** `fifo_b0=982`, **`fifo_b3=990`**, **`fifo_b18=990`**, **`fifo_b22=990`**, **`lp0=984`**, `phy_oth=0`, `tmo=0`, `clk=0`, `ack=0`.
    - **Boot 3 (`n=990`):** `fifo_b0=979`, **`fifo_b3=990`**, **`fifo_b18=990`**, **`fifo_b22=990`**, **`lp0=982`**, `phy_oth=0`, `tmo=0`, `clk=0`, `ack=0`.
    - **Raw `fifo` patterns:** `11cc1019` (when `lane=00001f0c` HS), `11dd1018`/`11dd1019` (when `lane=00001f0f` LP-11), and occasional `11ee1019` (`FULL` bits `17`/`21`!). That means **bit 3 (`VIDEO_MDP_FIFO_UNDERFLOW`), bits 18/22 (`DLN0/1_HS_FIFO_OVERFLOW`), AND bits 19/23 (`DLN0/1_HS_FIFO_UNDERFLOW`) are ALL firing on 100.0% (990/990) of frames!** *(Note: `0x5e9400c` stays `0` for `tmo`/`clk`/`ack`/`phy_oth`.)*
  - **`v16diag` 3-phase `TPG=0x15` & 6-mode `SETCRTC` timing sweep (`2026-12-27`, HV strictly OFF — [docs/v16diag_timing_sweep.txt](v16diag_timing_sweep.txt)):**
    - **3-phase `TPG=0x15` test:** normal DPU video = `+90.0 / s` (`FIFO=0x11441010`, `99.25%` HS); soft reset + `TPG=0x15` = **`+0 / s` (`FIFO=0x11001010`, `99.39%` HS)** — proving `DSI0` + `14nm PHY` + `PLL` + `301×769 @ 90 Hz` are clean on their own (`LP0` `0x00089888` still reasserted without raising `DSI_IRQ_ERROR`, `INTR=0xaa21aa00`); restoring DPU without soft reset dropped to LP-11 dead link (`0/0`, `0x11551019`); restoring DPU **with** soft reset (`INTF1_FC 0x6d5e→0x6d67` = `90 Hz`) immediately resumed `+90.0 / s` (`FIFO=0x11441019`, `99.47%` HS).
    - **DPU `INTF1` vs `DSI0` decode:** exact mathematical match on active H/V, totals, sync pulses, and `DISPLAY_DATA_HCTL`; `INTF_PANEL_FORMAT (+0x090) = 0x00002100` (note: `BPC8=3` in `mdp_common.xml.h`, yet bits `5..0` read `0`); **`INTF_PROG_FETCH_START (+0x170) = 0x00039f00` (`307*773 + 1`, vs QCM2290 `prog_fetch_lines_worst_case = 24` lines!).**
    - **🎉 Breakthrough — `vporch_20` eliminates the 90 Hz `DPU → DSI0` FIFO storm!** Increasing only vertical porches (`vfp=20, vbp=20, vpw=2`, `vt=811`, `clk=22407 kHz`, keeping **`width=301` and `h=2/2/2` unchanged**) yielded **`FIFO=0x11001010`**, **`ERR=0x00089888`**, **`TMO=0`**, **`95.7%` HS** (`191,379/200,000` d0_lo, `4.3%` LP-11 matching `42/811` V-blank), and **`DELTA_c69diag_n=0` over 10 s!** (Widths `300`/`302` still hit `900/10 s`, `w304` dropped to LP-11 dead link, `hporch_20` hit LP-11 + `255,060/10 s` storm.) Step 3 (start-order test) was skipped because `vporch_20` passed.
- **Open issues (tracked in [Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6)):**
  - Display bring-up is **solved and 3/3 reliable** on `v18` (solid fills, untouched zeros, tearing-free `758×1024` vblank DRM, exact pixel/bit order proven).
  - Remaining display work: 1-bit DU partial updates (`01` darken, `10` lighten, `00` hold), multi-frame WBF greyscale engine, idle video pause / safe HV power-down, and optional `22407 kHz` (`90 Hz`) test.
  - Note: `DLN0_ERR_CONTENTION_LP0` (`0x00089888`, bit 12) still reads set in `ERR` even with `FIFO=0x11001010` and `0` `DSI_IRQ_ERROR` interrupts (same as clean `TPG=0x15`).
  - `BLLP_POWER_STOP` (`0x1000`: `0x9130` or `0x1130`) is required for `W=301` HS TX (`0x8130` and `0x0130` drop to `0/150k`).
- **Safety & pass-gate rules (updated `2026-12-27`):**
  - **Stop long `2.8 s` (`250`-frame) HV runs** until `fb0=0` is proven harmless (darkening on all-zero `fb0` means non-frame signals are driving the glass — repeating risks DC damage).
  - **Strict two-part pass gate on the *same* boot:** a `--live 15 1` that visibly changes the screen, **followed by** zeros that leave it untouched. Only run `250`-frame zeros after the first part passes, and abort at the first darkening.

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

- **Regulators (marked `regulator-always-on;` in `dts/qcs2290-onyx-c69.dts` until kernel consumers exist):** `pm4125_l5` (`1.232 V`, `mdss_dsi0`), `pm4125_l16` (`1.8 V`, `vddi2c`), `pm4125_l17` (`3.0 V`, `vdd3v`/`vddio`), `pm4125_l18` (`1.8 V`, `vdd1v8`), `onyx-vsys` (`1.8 V`, TLMM `54`).
- **TLMM GPIOs:**
  - `tps6518x@68`: `wakeup=46`, `pwrgood=47` (`bias-pull-up`), `vcom_ctrl=48`, `v3p3/powerup=99`
  - `mxo4300@40`: `fpga_12v_core_en=98`, `reset=39`, `program_enable=28`, `standby=37`
  - `dsi_epdc_cmd`: `te=81`, `reset/sec-reset=82`

---

## 3. Exact Stock DTBO & Live TWRP `dmesg` Ground Truth

From decompiled `dtbo` / `live_fdt.dts`:
- `panel-type = "dsi_video_mode"`, `bpp = 24`, `color-order = "rgb_swap_grb"` (`SWAP_GRB = 4`), `traffic-mode = "non_burst_sync_event"`, `lane-map = "lane_map_0123"`, `lane-0/1-state`, `bllp-eof-power-mode`, `bllp-power-mode`, `tx-eot-append`, `lp11-init`, `reset-sequence = <1 10, 0 10, 1 10>`.
- `301 × 769 @ 90 Hz`, `hfp=hbp=hpw=vfp=vbp=vpw=2`, `t-clk-post=0x0e`, `t-clk-pre=0x36`.
- `timing@0` (`live_fdt.dts:13030`, inside `qcom,mdss_dsi_epdc_cmd` — **confirmed belonging to `ED060XH7`, not only `td4330`!**) has `qcom,mdss-dsi-panel-phy-timings = <0x2620090b 0x60204a0 ...>` (parsed into `[x24+552]` in stock `Image` `0xd8ae94..0xd8af10`).
- `on-command = [15 01 00 00 09 00 02 3a 07]` (`dsi_lp_mode`); `off-command-state = "dsi_hs_mode"`.
- `eink_timings`: `ED060XH7`, `1024×758`, `16-bit`, `sdclk = 40 MHz`, `density = 212`, `L=11, R=21, U=5, D=4, hsync=17, vsync=2`.

Live stock TWRP `dmesg` (`backup/twrp_dmesg_full.txt`):
- `timing_version[0]` (`ebc_set_timing_buf_16bits_v1`), adjusted `lsl=17, lbl=11, lel=17, ldl=256, fsl=2, fbl=5, fel=4, bitspanel=16`, `xres_lcd_data[301] yres_lcd_data[769]`.
- `LINE_TIME=301, GDCLK_LOW=37, GDCLK_HIGH=264, GDCLK_LOW_REST=0`, `pos=602` (`2×301`, `V_SYNC=2`), `num=229663` (`301×763`, `V_UP+V_ACTIVE`), `V_DOWN=4`.
- **`create framebuffer: (301x769@AB24) pixel_format[875708993][0] num_planes[1] stride[1204]`** (`DRM_FORMAT_ABGR8888`, `stride = 301×4`).
- **`sde_encoder_phys_vid_init: epdc panel is video mode, so set video pause mode.`** (stock pauses video when idle — never streams `0x0000` over HV for seconds!).
- **`dsi_panel_post_enable` sends `cmd type[1]` (`DCS [3a 07]`)** right before `onyx_epdc_powerup()` (`40–42 ms`), followed by `mdss_mdp_epdc_send_null_frame` (`100 ms` wait); `onyx_epdc_powerdown()` fires after `pwrdown_delay = 500 ms`.

---

## 4. Bit-Exact 16-bit Timing Buffer & `D[15:0]` Pixel Packer

Verified directly from `unpacked/Image` (`ebc_set_timing_buf_16bits_v1` `0x550e60..0x551660`, `ebc_get_fdl_pos` `0x550770`, `ebc_get_ldl_pos` `0x5507d0`, and `onyx_get_waveform_one_frame_segment_16bit` `0x557c80..0x557e88`):

| Bit Mask | Bit # | Signal | Exact Range (`301×769`, `timing_version=0`) |
| --- | --- | --- | --- |
| `0x0000FFFF` | `0..15` | `D[15:0]` | **Live-verified on `ED060XH7` (`v17diag` `eink_packtest` + `eink_geom2`):** **`256` words (`x=37..292`) span full `1024`-px portrait height (`4 px/word`!)**; **only `byte[0]` (`v & 0xFF`) drives pixels (`byte[1]` ignored!).** Portrait `(sx: 0..757 L→R, sy: 0..1023 T→B)` maps to **`y = 7 + (757 - sx)`, `x = 37 + sy/4`, `shift = 6 - 2*(sy%4)`**. Polarity: `00`=hold, **`01`=darken/black (`0x5555`)**, **`10`=lighten/white (`0xAAAA`)**. *(Stock `0x557e10` packs 8 px/word across `byte[0]`+`byte[1]`.)* |
| `0x00020000` | `17` | `GDCLK` | HIGH for `y ∈ [0, 764], x ∈ [37, 300]`; LOW for `x ∈ [0, 36]` and `y ∈ [765, 768]` |
| `0x00040000` | `18` | `GDSP` | HIGH except LOW for linear `[771, 1372]` (`y=2 x=169` → `y=4 x=168`, `2` lines) |
| `0x00080000` | `19` | `SDSP` | LOW for `y ∈ [7, 764], x ∈ [37, 292]`; HIGH elsewhere |
| `0x00100000` | `20` | `SDOE` | HIGH for `y ∈ [2, 764], x ∈ [0, 300]` (`pos=602, num=229663`) |
| `0x00200000` | `21` | `GDOE` | HIGH for `y ∈ [2, 764], x ∈ [0, 300]` (`pos=602, num=229663`) |
| `0x00400000` | `22` | `SDLE` | HIGH for `y ∈ [7, 764], x ∈ [9, 19]` (width `11`) |

`GDCLK_LOW = left(11) - (hsync(17) >> 1) + (hsync(17) << 1) = 37`, `GDCLK_HIGH = 301 - 37 = 264`. `scripts/eink_test.c` matches this layout bit-for-bit (and has no stride bug: `stride_u32 = finfo.line_length / 4 = 320` for `1280`-byte lines).

### Critical Byte-Order Audit (`mode 1` vs `mode 4`!)
Stock uses `AB24` (`ABGR8888`, memory `[R=b0, G=b1, B=b2, A]`) + `SWAP_GRB (4)` → wire **`(G, R, B) = (b1, b0, b2)`** (`D[15:8], D[7:0], CTRL`).
Under mainline `/dev/fb0` (`XR24`, memory `[B, G, R, X]`):
- **`mode 1`** (`(b2, b1, b0)` in memory) → wire **`(b1, b0, b2)`** — **exact match to stock `AB24 + SWAP_GRB`!**
- **`mode 4`** (`(b2, b0, b1)` in memory) → wire **`(b0, b1, b2)`** — swaps `D[7:0]` ↔ `D[15:8]` vs. stock!
- *(Note: for `--nop`, `b0 = b1 = 0x00`, so `mode 1` and `mode 4` produce the exact same bytes on the wire.)*

---

## 5. Verified `TPS6518x` Power Sequence (`V3P3_EN` Fixed!)

`reg 0x01` (`ENABLE`): `0x0f` HV rails, `0x10` `VCOM_EN`, `0x20` `V3P3_EN` (3.3 V logic supply for `ED060XH7` gate/source drivers — **NOT** checked by `REG_PG = 0xfa`!), `0x40` `STANDBY`, `0x80` `ACTIVE`.

1. `wakeup (46)=1`, `vcom_ctrl (48)=0`, `powerup (99)=0` → verify `0x10 == 0x66`, `0x03 == 0xa4`.
2. Write `0x03=0xa4`, `0x09=0xe1`, `0x0a=0x00`, `0x0b=0x1e`, `0x0c=0x00`.
3. Write **`0x01 = 0x20` (`V3P3_EN`)**, wait `5 ms`.
4. Drive `powerup (99)=1`, wait `2 ms`, write `0x01 = 0x3f`, wait `2 ms`, write `0x01 = 0xbf`.
5. Poll `pwrgood (47)` / `reg 0x0f` up to `72 ms` → `pwrgood OK` (`0xfa`, `pg_gpio = 1` in `11–17 ms`).
6. Drive `vcom_ctrl (48)=1`, wait `5 ms`, verify `01=3f 07/08=00 0f=fa`.
7. Unconditional shutoff (`atexit` + `volatile sig_atomic_t` signal handling in `scripts/eink_test.c`): `vcom_ctrl=0`, `powerup=0`, `0x01=0x40`, wait `30 ms`, `0x01=0x00`, `wakeup=0`.

*(Earlier vertical lines across `v6b`–`v12` happened solely because `V3P3_EN` was `0`.)*

---

## 6. Mainline `v6.19.14` Patches & `MXO4300` Findings

- `scripts/c69_drm.fragment`: `CONFIG_DRM_MSM=y`, `DPU`, `DSI`, `14NM_PHY`, `DRM_PANEL_ONYX_C69_STUB=y`, `QCOM_OCMEM=n`, `QCOM_LLCC=n`.
- Local `linux/` patches (DT-gated, 5 modified + 2 untracked):
  - `dsi_host.c`: `qcom,dsi-rgb-swap-grb` (`SWAP_GRB = 4`), `qcom,dsi-no-bllp-power-stop`, `qcom,dsi-t-clk-post/pre`, **`qcom,dsi-stock-vid-timing-regs`** (`+0x0bc=0x3fd08, +0x0a4=0x10100, +0x1e4=0x1` after `dsi_sw_reset()`).
  - `dsi_phy_14nm.c`: `qcom,dsi-stock-phy-timings` (currently **disabled** on `v16`, which uses spec `257 Mbps` timings `CLKOUT=0x0918`).
  - `panel-onyx-c69-stub.c`: `prepare_prev_first = true`, `NON_BURST_SYNCH_EVENT` + `BLLP_POWER_STOP`, `50 ms` wait after `MXO4300` reset, `gpio28` as `GPIOD_IN` (reads `1`), `DCS [3a 07]`.
- `dts/qcs2290-onyx-c69.dts` (`v16`): enables `qcom,dsi-rgb-swap-grb` and `qcom,dsi-stock-vid-timing-regs` (no `stock-phy-timings`).
- **Stock `mxo4300` disassembly (`unpacked/Image`):**
  - No runtime I2C config/enable registers exist (I2C is NVCM flashing/verification only).
  - **`mxo_power_ctrl` is at `0x55e6d8`** (not `0x55cff0`); callers: `0x55e3f0` (probe, waits `50 ms`), `0x561138` (suspend), `0x5611f0` (resume).
  - Calls `gpiod_direction_output_raw` (`0x51ce88`) + `gpiod_set_raw_value` (`0x51e660`/`0x51e728`): raw `98=1, 37=1, 39=0→3 ms→1→3 ms`; **`gpio28` is `GPIOD_IN`** (reads `1`).
  - `register_ebc_transiver_ops` (`0x55b580`) registers `mxo_ops` (`0x1f4b8a8`); no `mxo_*` logs appear during `onyx_epdc_powerup`/`powerdown` in `twrp_dmesg_full.txt`.
  - `tps6518x_vcom_enable`/`disable` at `0x5ea284`/`0x5ea2a0` (`disable` masks `reg 0x01 &= 0x2f`).

---

## 7. Test Matrix Summary (`v6` → `v16`)

| Build / Run | Change Tested | `dsi_err_worker` | `DCS [3a 07]` | Result on Panel |
| --- | --- | --- | --- | --- |
| `v6` (`dry-run`) | First `CONFIG_DRM_MSM=y`, `SYNC_PULSE`, `SWAP_GRB` | 1 at boot | Not sent | `/dev/dri/card0` + `/dev/fb0` live; I2C timed out until `regulator-always-on;` |
| `v6b` (`live`, `0x0f→0x8f`) | Added `regulator-always-on;` + initial/swizzled timing | 1 at boot | Not sent | `pwrgood=0xfa`; vertical lines (later traced to `V3P3_EN=0` + no HS TX) |
| `v7` / `v8` | `SYNC_EVENT` / `SYNC_PULSE` + `GPIO 82` reset | `v7`: 90 Hz `status=5`; `v8`: 1 | `-EINVAL` | Same vertical lines |
| `v9` (`--live` / `--zero`) | `prepare_prev_first = true` + bit-exact timing + `--zero` | 1 at boot | **`OK`** | `MXO4300 DONE=1`; even `--zero` gave vertical lines |
| `v10` / `v11` | Stock `phy-timings` + direct DRM `ABGR8888` (`v11`: `SYNC_EVENT`, `TPS 0x3f→0xbf`) | `v10`: 1; `v11`: 90 Hz `status=5` | **`OK`** | Still vertical lines |
| `v12` Check 4 | Kernel `MXO4300` + `gpio47` pull-up; `fb0/blank=4` + `--zero` | `DSI0` off | N/A | **Case B proven:** HV on un-driven glass = same vertical lines |
| `v13` | `SYNC_EVENT` + spec `257 Mbps` timings (HV OFF) | 90 Hz `status=7` | **`OK`** | `FIFO=0x11441010`, `DLN0_PHY_ERR=0x00088888` |
| `v14` (`0x0f→0x8f`) | `no-bllp-power-stop` (`VID_CFG0=0x0130`) | `err_count=2` | **`OK`** | Vertical lines (`V3P3_EN=0`) |
| `v14` (`V3P3_EN=0x20`) | `0x20→5ms→99=1→0x3f→0xbf`, modes `0..5` + direct DRM | `err_count=2` | **`OK`** | **Vertical lines GONE!** 100% clean (no HS TX yet; `0x00FFFFFF/0` test invalid since `00`/`11` = no-drive) |
| `v12` (`V3P3_EN=0x20`) | `VID_CFG0=0x9030`, `phy-timings` override, modes `0..5` | 1 at boot | **`OK`** | `--zero` clean, modes `0..5` all no change (no HS TX yet) |
| `v15` | `VID_CFG0=0x9030`, spec timings, `50 ms` wait, `gpio28` input | 1 at boot | **`OK`** | **`LANE_STATUS=0x1f0f` 500k/500k times** — proved `v6b`–`v15` sent **0 HS data**! |
| `v14` diag (`TPG` + 3 regs) | `SOFT_RESET` + `TPG=0x15` + stock `+0x0bc/+0x0a4/+0x1e4` + `VID_CFG0=0x9130` | 90 Hz `status=6` (`TMO=0`) | **`OK`** | **HS TX unlocked (99.43%)!** `--zero` clean; `mode 1` crisp right-side dotted lines; `mode 4` denser; `mode 5` (accumulated) full screen |
| **`v16` (checkpoint!)** | Baked `qcom,dsi-stock-vid-timing-regs` after `dsi_sw_reset()` + `VID_CFG0=0x9130` + spec timings | 90 Hz `status=6` (`TMO=0`) | **`OK`** | **`99.39%` HS TX at boot (`FIFO=0x11441010`).** `mode 5` alone = none; `mode 4` Run 1 = right `~1/3` grey + dotted lines, Run 2 = 100%, Run 3 = darker |
| `v16` (`--spatial 25 4`) | 3-band test (`5000 ms` active-HV pause) | 90 Hz `status=6` | **`OK`** | Same right `~1/3` grey gradient + dotted lines (no 3 bands) |
| `v16` (`--nop 15 4` / `250 4`) | `CTRL` + `D[15:0]=0x0000` (no `0x5555`/`0xAAAA`, no pause) | 90 Hz `status=6` | **`OK`** | `15` fr = **100% clean**; `250` fr (`2.8 s`) = **full-screen grey mesh + horizontal stripes on `STAR`** |
| `v16` Boot `20:07` (`2026-12-25`) | `eink_test` v2/v3: `--live 20 1/4`, `--zero 250 1`, `--nop 250 3/0/4`, `--spatial 60/250 1`, `echo 0 > fb0/blank` | 90 Hz `status=6` (`ERR=0x88888` on poll) | **`OK`** | **All 100% clean** (even `--nop 250 4` w/ `0x36` verified in `fb0`, `99.27%` HS TX) — boot-to-boot/sync difference! |
| `v16` Boot `20:26` (`2026-12-25`) | `--nop 250 4` → `--spatial 250 1` → `--nop 250 4 0x0e0000` → **`--nop 250 4 0x000000`** | 90 Hz `status=6` (`0x11441019`, `ERR=0x89888`) | **`OK`** | Right `~20%` → **100% full screen** (no 3 bands, `STAR` black) → **darker (`0x0e0000`, no OE/LE)** → **darker still (`0x000000`, ALL-ZERO `fb0`!)** |
| `v16` Boot `20:36` (`2026-12-25`) | `DSI0_CTRL = 0x132` then `0x133` + `--nop 250 4 0x000000` | `0x132` frozen; `0x133` `90 Hz` `status=6` | **`OK`** | **Both 100% clean** (confirms boot-to-boot/state sensitivity across `20:07` clean, `20:26` darkened even at `fb0=0`, `20:36` clean!) |
| `v16diag` (`2026-12-27`, HV OFF) | Pre-W1C capture in `dsi_error()` across 3 fresh boots ([v16diag_3boot_log.txt](v16diag_3boot_log.txt)) | 90 Hz `status=6` (`status=4` when LP-11) | **`OK`** | **All 3 boots identical (`n=990`):** `fifo_b3=990`, `fifo_b18=990`, `fifo_b22=990`, `fifo_b0=978..982`, `lp0=980..984`, `tmo=clk=ack=phy_oth=0`; raw `fifo` = `11cc1019`/`11dd1018`/`11ee1019` |
| `v16diag` `TPG=0x15` (`2026-12-27`, HV OFF) | 3-phase DPU vs soft-reset `TPG=0x15` vs DPU ([v16diag_timing_sweep.txt](v16diag_timing_sweep.txt)) | `TPG`: **`0 / s`**; DPU: `90 / s` | **`OK`** | `TPG=0x15`: **`FIFO=0x11001010`, `99.39%` HS, `+0/s`** (`LP0` `0x89888` benign); restoring DPU w/ soft reset resumed `90/s` (`0x11441019`) |
| `v16diag` `SETCRTC` sweep (`2026-12-27`, HV OFF) | `ctrl`, `w300/302/304`, `hporch_20`, **`vporch_20`** ([v16diag_timing_sweep.txt](v16diag_timing_sweep.txt)) | **`vporch_20`: `0 / 10 s`** (`ctrl`/`w300`/`w302`: `900–990`; `hporch_20`: `255k`) | **`OK`** | **`vporch_20` (`v=20/2/20`, `301` wide, `h=2/2/2`):** **`FIFO=0x11001010`, `95.7%` HS, `DELTA=0`!** *(HV not yet tested)* |
| **`v17diag` (HV OFF, `60 s`)** | Baked `vfp=20, vbp=20, vpw=2`, `vtotal=811`, **`21413 kHz` (~86 Hz)** in panel driver | **`0`** (`0` `c69diag`, `0` `dsi_err_worker`) | **`OK`** | **`FIFO=0x11001010`, `95.4–95.6%` HS, `TMO=0`, `FC 0x0738→0x1b75` (`~86.3 Hz`)** — rock solid for 60+ s! |
| **`v17diag` (`--live 15 1` + `--zero 15/250`)** | Boot #1, strict pass gate (`V3P3_EN=0x20→0x3f→0xbf`, `mode 1`) | **`0`** (all runs) | **`OK`** | **🎉 PASS! `--live 15 1` = 100% solid BLACK → 100% solid WHITE; `--zero 15 1` & `--zero 250 1` ×2 = 100% untouched WHITE!** |
| **`v17diag` Boot #2 (before Step A1)** | Fresh reboot, `blank 4→0`, cold `MXO4300` power-cycle, modes `0..5` | **`0`** | **`OK`** | Untouched Star splash (`MISR` live: `0xbd7adc77`/`0xb1dd7406`; `fb0/blank` read `4` at boot; `eink_test.c:214` logged `gpio=0 \|\| reg==0xfa` once) |
| **`v17diag` Boot #2 (Step A1: `0x0e36` + soft-reset)** | `LP-11 → SOFT_RESET → CLKOUT=0x0e36` + 3 timing regs → HS | 1 transient on reset | **`OK`** | **🎉 Woke Boot #2! `--live 15 1` = solid BLACK → clean WHITE!** |
| **`v17diag` (`eink_geom` / `packtest` / `geom2`)** | Full-screen `758×1024` orientation & `byte[0]` vs `byte[1]` proof | **`0`** new | **`OK`** | **🎉 Razor-sharp upright portrait `F`, `64×64` square, `4 px` border & diagonal!** Proved `4 px/word` in `byte[0]` (`x=37..292`); moving faint ghost (`sx≈320` → `sx≈0`) = `usleep`/in-place `fb0` tearing |
| **`v17` (clean non-diag, `CLKOUT=0x0e36`)** | Boot #1 with `0x0e36` from boot (no `c69diag`), then post-boot `DSI_SOFT_RESET` | **`0`** (1 on rst) | **`OK`** | Boot stuck on Star logo (proved **`0x0e36` alone is NOT the fix**); post-boot `LP-11 → SOFT_RESET → HS` immediately woke it (black→white)! |
| **`v17` + `eink_drm_flip` (`--geom`, `--comb`, `--comb-rev`)** | Double-buffered `ABGR8888` vblank `PAGE_FLIP` | **`0`** new | **`OK`** | **🎉 Ghost square & tearing GONE!** `--comb` (`6,4,2,0`) = laser-straight diagonal; `--comb-rev` (`0,2,4,6`) = 4-px sawtooth! |
| **`v18` (3/3 fresh boots, zero manual pokes!)** | Baked `msm_dsi_host_c69_resync()` (`ctrl_base - 4`) into kernel `enable()` + `200 ms` delayed work | 1–3 on rst, **`0`** ongoing | **`OK`** | **🎉 3/3 PASS!** All 3 boots (`FIFO=0x11001010`, `95.6–95.7%` HS, `CLKOUT=0x0e36`): `--live 15` = solid BLACK→WHITE, `--zero 15` = untouched WHITE! |
| **`v18` + `eink_ui_demo --demo 12`** | Full `758×1024` status card + 5 true 1-bit DU partial updates (`00/05→05/05`) | **`0`** new | **`OK`** | **🎉 Spotless!** Inverted header, crisp text, `1/2/4/8 px` checkerboards, zero-flash partial updates w/ zero ghosting! |
| Reboot to Android | `reboot -f` | N/A | N/A | Screen clears back to 100% normal in `~18 s` |

---

## 8. Decisive Next Steps (From Working `v18` to Daily-Driver Dashboard!)

1. **1-bit DU partial update renderer & clean crash-safe HV handling:**
   - Build a clean `758×1024` 1-bit framebuffer updater on top of [scripts/eink_drm_flip.c](../scripts/eink_drm_flip.c) driving only changed pixels (`01` darken, `10` lighten, `00` hold), with text/UI rendering + clean full-flash anti-ghosting every N updates.
   - Add idle **video pause** / `TPS6518x` power-down (`500 ms` delay, matching stock) and wrap `TPS6518x` in a minimal kernel driver or watchdog-protected daemon.
2. **Multi-frame WBF greyscale engine (optional after crisp 1-bit works):**
   - Implement GC16/DU LUTs from the locally extracted WBF or a clean open-source LUT; optionally test `22407 kHz` (`90 Hz`).
3. **System bring-up milestones (Issues #1, #4):**
   - Complete Wi-Fi (`regulatory.db`, runtime MAC from `onyxconfig/mac_address`, `wpa_supplicant` + DHCP, `dropbear`), `pm2250` charger/battery safety, touchscreen (`focaltech@08`), and then internal eMMC Alpine/Nura rootfs.

---

## 9. References

- Stock dumps/disassembly (local only): `dts/live_fdt.dts`, `dts/dtbo_entries/entry_0.dts`, `backup/twrp_dmesg_full.txt`, `unpacked/Image`.
- Mainline `v6.19.14`: `agatti.dtsi`, `pm4125.dtsi`, `qrb2210-rb1.dts`, `dsi_host.c`, `dsi_phy_14nm.c`, `dsi.xml`.
- Community: `Zeusx212/android_device_onyx_c69`, `7sarus/android_device_onyx_c69`, `spavikevik/palma2pro-eos`, `modos-labs/glider`, [Issue #6](https://github.com/AkzXrated/onyx-c69-linux/issues/6).
