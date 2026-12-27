/*
 * Safe mainline E-Ink timing + HV test for Onyx Boox C69HD (C69_M_STAR)
 *
 * Uses mainline /dev/fb0 (301x769 @ 32 bpp, stride 1280) + /dev/i2c-0 + /dev/gpiochip1.
 *
 * Usage:
 *   eink_test [--dry-run]                      (default; HV strictly OFF)
 *   eink_test --zero    <frames> <mode>        (HV ON, all-zero fb0 control)
 *   eink_test --nop     <frames> <mode>        (HV ON, CTRL skeleton + D=0x0000, no pause)
 *   eink_test --live    <frames> <mode>        (DC-balanced 0x5555 -> HV-OFF pause -> 0xAAAA)
 *   eink_test --short   <frames> <mode>        (DC-balanced 0x5555 -> 0xAAAA back-to-back, no pause)
 *   eink_test --rev     <frames> <mode>        (DC-balanced 0xAAAA -> HV-OFF pause -> 0x5555)
 *   eink_test --spatial <frames> <mode>        (3-band DC-balanced -> HV-OFF pause -> inverse)
 *
 * SAFETY:
 *   - Default mode is --dry-run (HV rails GPIO 48 & GPIO 99 remain strictly LOW).
 *   - MXO4300 GPIOs (98, 28, 37, 39) are owned by panel-onyx-c69-stub; read-only I2C only.
 *   - Inter-phase pauses drop TPS6518x to HV-OFF STANDBY instead of scanning 0x0000 under HV.
 *   - Signal handlers only set a volatile sig_atomic_t flag; main loop shuts down cleanly
 *     (atexit() remains as best-effort backup). Every power-up I2C/GPIO call is checked.
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define EINK_TEST_REV   "2026-12-25-v3"

/* Recovered ED060XH7 adjusted timing geometry (from live TWRP dmesg, timing_version=0) */
#define LINE_TIME       301
#define FRAME_LINES     769
#define GDCLK_LOW       37    /* lbl(11) - lsl/2(8) + lsl*2(34) = 37 */
#define H_LEFT          11    /* lbl */
#define H_SYNC          17    /* lsl */
#define H_RIGHT         17    /* lel adjusted down from 21 -> 17 */
#define H_ACTIVE_PIX    256   /* ldl = 1024/4 = 256 (17 + 11 + 256 + 17 = 301) */
#define V_UP            5     /* fbl */
#define V_SYNC          2     /* fsl */
#define V_ACTIVE        758   /* height */
#define V_DOWN          4     /* fel */

/* Recovered 16-bit timing buffer control bits (ebc_set_timing_buf_16bits_v1/v2) */
#define BIT_DATA_MASK   0x0000FFFFU
#define BIT_GDCLK       0x00020000U
#define BIT_GDSP        0x00040000U
#define BIT_SDSP        0x00080000U
#define BIT_SDOE        0x00100000U
#define BIT_GDOE        0x00200000U
#define BIT_SDLE        0x00400000U

/* Global handles for unconditional HV shutoff */
static int g_i2c_fd = -1;
static int g_tps_fd = -1;
static int g_pg_fd = -1;
static int g_hv_active = 0;
static volatile sig_atomic_t g_stop_sig = 0;

static int i2c_read_reg(int fd, uint8_t addr, uint8_t reg, uint8_t *val) {
    struct i2c_msg msgs[2] = {
        { .addr = addr, .flags = 0,        .len = 1, .buf = &reg },
        { .addr = addr, .flags = I2C_M_RD, .len = 1, .buf = val },
    };
    struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &data);
}

static int i2c_write_reg(int fd, uint8_t addr, uint8_t reg, uint8_t val) {
    uint8_t buf[2] = { reg, val };
    struct i2c_msg msg = { .addr = addr, .flags = 0, .len = 2, .buf = buf };
    struct i2c_rdwr_ioctl_data data = { .msgs = &msg, .nmsgs = 1 };
    return ioctl(fd, I2C_RDWR, &data);
}

static int i2c_cmd_read(int fd, uint8_t addr, const uint8_t *cmd, uint16_t clen, uint8_t *out, uint16_t olen) {
    struct i2c_msg msgs[2] = {
        { .addr = addr, .flags = 0,        .len = clen, .buf = (uint8_t *)cmd },
        { .addr = addr, .flags = I2C_M_RD, .len = olen, .buf = out },
    };
    struct i2c_rdwr_ioctl_data data = { .msgs = msgs, .nmsgs = 2 };
    return ioctl(fd, I2C_RDWR, &data);
}

static int req_output_group(int chip_fd, const uint32_t *offsets, uint64_t init_mask, uint32_t num, const char *name) {
    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof(req));
    for (uint32_t i = 0; i < num; i++)
        req.offsets[i] = offsets[i];
    req.num_lines = num;
    req.config.flags = GPIO_V2_LINE_FLAG_OUTPUT;
    req.config.num_attrs = 1;
    req.config.attrs[0].attr.id = GPIO_V2_LINE_ATTR_ID_OUTPUT_VALUES;
    req.config.attrs[0].attr.values = init_mask;
    req.config.attrs[0].mask = (1ULL << num) - 1;
    strncpy(req.consumer, name, sizeof(req.consumer) - 1);
    if (ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        perror("GPIO_V2_GET_LINE_IOCTL(out)");
        return -1;
    }
    return req.fd;
}

static int req_input_line(int chip_fd, uint32_t offset, const char *name) {
    struct gpio_v2_line_request req;
    memset(&req, 0, sizeof(req));
    req.offsets[0] = offset;
    req.num_lines = 1;
    req.config.flags = GPIO_V2_LINE_FLAG_INPUT;
    strncpy(req.consumer, name, sizeof(req.consumer) - 1);
    if (ioctl(chip_fd, GPIO_V2_GET_LINE_IOCTL, &req) < 0) {
        perror("GPIO_V2_GET_LINE_IOCTL(in)");
        return -1;
    }
    return req.fd;
}

static int set_line_vals(int fd, uint64_t vals, uint64_t mask) {
    struct gpio_v2_line_values lv = { .bits = vals, .mask = mask };
    return ioctl(fd, GPIO_V2_LINE_SET_VALUES_IOCTL, &lv);
}

static int get_line_val(int fd) {
    struct gpio_v2_line_values lv = { .bits = 0, .mask = 1 };
    if (ioctl(fd, GPIO_V2_LINE_GET_VALUES_IOCTL, &lv) < 0)
        return -1;
    return (int)(lv.bits & 1);
}

static int tps_standby_off(void) {
    int rc = 0;
    if (g_tps_fd >= 0 && g_hv_active) {
        /* vcom_ctrl=0, powerup=0, keep wakeup=1 for I2C standby write */
        if (set_line_vals(g_tps_fd, 0b001, 0b111) < 0) {
            perror("tps_standby_off: GPIO");
            rc = -1;
        }
        if (g_i2c_fd >= 0 && i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x40) < 0) {
            perror("tps_standby_off: I2C 0x40");
            rc = -1;
        }
        usleep(30000);
        if (g_i2c_fd >= 0 && i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x00) < 0) {
            perror("tps_standby_off: I2C 0x00");
            rc = -1;
        }
        g_hv_active = 0;
    }
    return rc;
}

static void emergency_shutdown(void) {
    if (g_tps_fd >= 0) {
        tps_standby_off();
        set_line_vals(g_tps_fd, 0b000, 0b111);
        close(g_tps_fd);
        g_tps_fd = -1;
    }
}

static void on_signal(int sig) {
    g_stop_sig = sig;
}

static int tps_hv_enable(int print_regs) {
    uint8_t pg_reg = 0, en = 0;
    if (i2c_write_reg(g_i2c_fd, 0x68, 0x03, 0xa4) < 0 ||
        i2c_write_reg(g_i2c_fd, 0x68, 0x09, 0xe1) < 0 ||
        i2c_write_reg(g_i2c_fd, 0x68, 0x0a, 0x00) < 0 ||
        i2c_write_reg(g_i2c_fd, 0x68, 0x0b, 0x1e) < 0 ||
        i2c_write_reg(g_i2c_fd, 0x68, 0x0c, 0x00) < 0) {
        perror("TPS6518x sequence init write");
        return -1;
    }

    g_hv_active = 1;
    if (i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x20) < 0) { /* V3P3_EN (3.3V logic) */
        perror("TPS6518x V3P3_EN write");
        return -1;
    }
    usleep(5000);
    if (set_line_vals(g_tps_fd, 0b101, 0b111) < 0) {     /* wakeup=1, vcom=0, powerup=1 */
        perror("TPS6518x powerup GPIO");
        return -1;
    }
    usleep(2000);
    if (i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x3f) < 0) { /* V3P3_EN | VCOM_EN | HV */
        perror("TPS6518x 0x3f write");
        return -1;
    }
    usleep(2000);
    if (i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0xbf) < 0) { /* ACTIVE | V3P3_EN | VCOM_EN | HV */
        perror("TPS6518x 0xbf write");
        return -1;
    }

    int pg_ok = 0;
    for (int i = 0; i < 72; i++) {
        if (g_stop_sig)
            return -1;
        if (i2c_read_reg(g_i2c_fd, 0x68, 0x0f, &pg_reg) < 0) {
            perror("TPS6518x pwrgood read");
            return -1;
        }
        int pg_pin = get_line_val(g_pg_fd);
        if (pg_pin == 1 && pg_reg == 0xfa) {
            pg_ok = 1;
            if (print_regs)
                printf("pwrgood OK at %d ms! (gpio=%d, reg0x0f=0x%02x)\n", i, pg_pin, pg_reg);
            break;
        }
        usleep(1000);
    }
    if (!pg_ok) {
        fprintf(stderr, "pwrgood failed (gpio=%d, reg0x0f=0x%02x) — shutting down HV!\n",
                get_line_val(g_pg_fd), pg_reg);
        return -1;
    }

    if (set_line_vals(g_tps_fd, 0b111, 0b111) < 0) { /* VCOM_CTRL=1 */
        perror("TPS6518x VCOM GPIO");
        return -1;
    }
    usleep(5000);
    if (print_regs) {
        if (i2c_read_reg(g_i2c_fd, 0x68, 0x01, &en) >= 0 &&
            i2c_read_reg(g_i2c_fd, 0x68, 0x0f, &pg_reg) >= 0)
            printf("TPS6518x active: reg0x01=0x%02x reg0x0f=0x%02x\n", en, pg_reg);
        printf("TPS6518x regs 0x00..0x10 after GPIO48=1:");
        for (uint8_t r = 0; r <= 0x10; r++) {
            uint8_t rv = 0;
            if (i2c_read_reg(g_i2c_fd, 0x68, r, &rv) >= 0)
                printf(" %02x=%02x", r, rv);
        }
        printf("\n");
    }
    return 0;
}

static uint32_t swizzle_pixel(uint32_t v, int mode) {
    uint32_t b0 = (v >> 0)  & 0xFFU;
    uint32_t b1 = (v >> 8)  & 0xFFU;
    uint32_t b2 = (v >> 16) & 0xFFU;
    switch (mode) {
    case 1:  /* R<->B: XR24->AB24 exact match to stock ABGR8888 + SWAP_GRB -> wire (b1, b0, b2) */
        return (b2 << 0) | (b1 << 8) | (b0 << 16);
    case 2:  /* (b1, b2, b0) -> wire (b2, b0, b1) */
        return (b1 << 0) | (b2 << 8) | (b0 << 16);
    case 3:  /* R<->G: (b0, b2, b1) -> wire (b2, b1, b0) */
        return (b0 << 0) | (b2 << 8) | (b1 << 16);
    case 4:  /* (b2, b0, b1) -> wire (b0, b1, b2) */
        return (b2 << 0) | (b0 << 8) | (b1 << 16);
    case 5:  /* (b1, b0, b2) -> wire (b0, b2, b1) */
        return (b1 << 0) | (b0 << 8) | (b2 << 16);
    default: /* raw v -> wire (b1, b2, b0) */
        return v;
    }
}

/*
 * BIT-EXACT ED060XH7 16-bit timing waveform matching ebc_set_timing_buf_16bits_v1
 * (0x550e60..0x551660) and pixel packer (0x557c80..0x557e88).
 */
static void fill_timing_frame(uint32_t *fb, uint32_t stride_u32, uint16_t data_pattern,
                              int stripes, int spatial, int rev, int mode, uint32_t ctl_mask) {
    const uint32_t hsync_half = H_SYNC / 2;               /* 8 */
    const uint32_t sdle_start = H_SYNC - hsync_half;      /* 9 */
    const uint32_t sdle_end   = sdle_start + H_LEFT;      /* 20 (x=9..19) */
    const uint32_t data_start = GDCLK_LOW;                /* 37 */
    const uint32_t data_end   = data_start + H_ACTIVE_PIX;/* 293 (x=37..292, width 256) */
    const uint32_t gdsp_lo_s  = 169 + V_SYNC * LINE_TIME; /* 771 */
    const uint32_t gdsp_lo_e  = gdsp_lo_s + V_SYNC * LINE_TIME; /* 1373 */

    for (uint32_t y = 0; y < FRAME_LINES; y++) {
        uint32_t *row = fb + y * stride_u32;
        int in_oe = (y >= V_SYNC && y < (V_SYNC + V_UP + V_ACTIVE));
        int in_vactive = (y >= (V_SYNC + V_UP) && y < (V_SYNC + V_UP + V_ACTIVE));
        uint16_t row_pat = data_pattern;

        if (spatial) {
            if (y <= 250)
                row_pat = rev ? 0xAAAA : 0x5555;
            else if (y <= 500)
                row_pat = 0x0000;
            else
                row_pat = rev ? 0x5555 : 0xAAAA;
        } else if (stripes && ((y / 64) & 1)) {
            row_pat = (uint16_t)(~data_pattern);
        }

        for (uint32_t x = 0; x < LINE_TIME; x++) {
            uint32_t v = 0;
            uint32_t lin = y * LINE_TIME + x;

            if (y < (V_SYNC + V_UP + V_ACTIVE) && x >= GDCLK_LOW)
                v |= BIT_GDCLK;
            if (!(lin >= gdsp_lo_s && lin < gdsp_lo_e))
                v |= BIT_GDSP;
            if (in_oe)
                v |= BIT_GDOE | BIT_SDOE;
            if (in_vactive && x >= sdle_start && x < sdle_end)
                v |= BIT_SDLE;
            if (in_vactive && x >= data_start && x < data_end)
                v |= (uint32_t)(row_pat & BIT_DATA_MASK);
            else
                v |= BIT_SDSP;

            v &= (BIT_DATA_MASK | ctl_mask);
            row[x] = swizzle_pixel(v, mode);
        }
    }
}

static void push_fb(int fb_fd, uint32_t *fb, size_t len, struct fb_var_screeninfo *vinfo) {
    msync(fb, len, MS_SYNC);
    ioctl(fb_fd, FBIOPAN_DISPLAY, vinfo);
}

static int hold_frames(int count, useconds_t frame_us) {
    for (int i = 0; i < count; i++) {
        if (g_stop_sig)
            return -1;
        usleep(frame_us);
    }
    return 0;
}

static void sleep_ms_check(int ms) {
    for (int i = 0; i < ms && !g_stop_sig; i += 10)
        usleep(10000);
}

int main(int argc, char **argv) {
    const char *cmd = (argc > 1) ? argv[1] : "--dry-run";
    int zero = (strcmp(cmd, "--zero") == 0);
    int nop = (strcmp(cmd, "--nop") == 0);
    int short_mode = (strcmp(cmd, "--short") == 0);
    int spatial = (strcmp(cmd, "--spatial") == 0);
    int rev = (strcmp(cmd, "--rev") == 0);
    int live = zero || nop || short_mode || spatial || rev || (strcmp(cmd, "--live") == 0);
    int max_frames = (zero || nop || spatial) ? 400 : 25;
    int frames = (argc > 2) ? atoi(argv[2]) : 15;
    int mode = (argc > 3) ? atoi(argv[3]) : 1; /* default 1 = exact stock AB24 + SWAP_GRB */
    uint32_t ctl_mask = (argc > 4) ? (uint32_t)strtoul(argv[4], NULL, 0) : 0x007E0000U;

    if (frames < 1 || frames > max_frames) {
        fprintf(stderr, "Clamping frames %d -> %d (range 1..%d for %s)\n",
                frames, (frames < 1 ? 1 : max_frames), max_frames, cmd);
        frames = (frames < 1) ? 1 : max_frames;
    }

    struct sigaction sa;
    memset(&sa, 0, sizeof(sa));
    sa.sa_handler = on_signal;
    sigemptyset(&sa.sa_mask);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
    atexit(emergency_shutdown);

    printf("eink_test rev=%s | mode=%s | frames=%d | swizzle=%d | ctl_mask=0x%06x\n",
           EINK_TEST_REV, cmd, frames, mode, ctl_mask);

    int fb_fd = open("/dev/fb0", O_RDWR);
    if (fb_fd < 0) { perror("/dev/fb0"); return 1; }

    struct fb_fix_screeninfo finfo;
    struct fb_var_screeninfo vinfo;
    if (ioctl(fb_fd, FBIOGET_FSCREENINFO, &finfo) < 0 ||
        ioctl(fb_fd, FBIOGET_VSCREENINFO, &vinfo) < 0) {
        perror("FBIOGET_*SCREENINFO");
        close(fb_fd);
        return 1;
    }
    printf("fb0: %ux%u %ubpp stride=%u smem_len=%u\n",
           vinfo.xres, vinfo.yres, vinfo.bits_per_pixel, finfo.line_length, finfo.smem_len);
    if (vinfo.xres != LINE_TIME || vinfo.yres != FRAME_LINES || vinfo.bits_per_pixel != 32) {
        fprintf(stderr, "Unexpected fb0 geometry (expect 301x769 @ 32bpp)\n");
        close(fb_fd);
        return 1;
    }

    uint32_t *fb = mmap(NULL, finfo.smem_len, PROT_READ | PROT_WRITE, MAP_SHARED, fb_fd, 0);
    if (fb == MAP_FAILED) { perror("mmap fb0"); close(fb_fd); return 1; }
    uint32_t stride_u32 = finfo.line_length / 4;

    int chip_fd = open("/dev/gpiochip1", O_RDWR);
    if (chip_fd < 0) { perror("/dev/gpiochip1"); return 1; }
    g_i2c_fd = open("/dev/i2c-0", O_RDWR);
    if (g_i2c_fd < 0) { perror("/dev/i2c-0"); close(chip_fd); return 1; }

    /* Step 1: Safe low-voltage wake of TPS6518x (wakeup=46 HIGH, vcom_ctrl=48 LOW, v3p3=99 LOW) */
    const uint32_t tps_pins[3] = {46, 48, 99};
    g_tps_fd = req_output_group(chip_fd, tps_pins, 0b001, 3, "c69-eink-tps");
    if (g_tps_fd < 0) return 1;
    g_pg_fd = req_input_line(chip_fd, 47, "c69-eink-pg");
    if (g_pg_fd < 0) return 1;
    usleep(10000);

    uint8_t rev_id = 0, vcom1 = 0, en = 0;
    if (i2c_read_reg(g_i2c_fd, 0x68, 0x10, &rev_id) < 0 ||
        i2c_read_reg(g_i2c_fd, 0x68, 0x03, &vcom1) < 0 ||
        i2c_read_reg(g_i2c_fd, 0x68, 0x01, &en) < 0) {
        perror("TPS6518x I2C read");
        return 1;
    }
    printf("TPS6518x: revId=0x%02x vcom1=0x%02x (%u) enable=0x%02x pg_gpio=%d\n",
           rev_id, vcom1, vcom1, en, get_line_val(g_pg_fd));
    if (rev_id != 0x66) {
        fprintf(stderr, "Unexpected TPS6518x revId (expect 0x66), aborting!\n");
        return 1;
    }

    /* Step 2: Read-only MXO4300 I2C check (GPIOs 98, 28, 37, 39 owned by kernel panel driver) */
    const uint8_t cmd_id[4] = {0xE0, 0x00, 0x00, 0x00};
    uint8_t id[4] = {0};
    if (i2c_cmd_read(g_i2c_fd, 0x40, cmd_id, 4, id, 4) < 0) {
        perror("MXO4300 READ_DEVICE_ID");
        return 1;
    }
    printf("MXO4300: chip_id=0x%02x%02x%02x%02x (expect 0x43402b41)\n",
           id[3], id[2], id[1], id[0]);

    const uint8_t cmd_st[4] = {0x3C, 0x00, 0x00, 0x00};
    uint8_t st[4] = {0};
    if (i2c_cmd_read(g_i2c_fd, 0x40, cmd_st, 4, st, 4) >= 0) {
        uint32_t sr = ((uint32_t)st[0] << 24) | ((uint32_t)st[1] << 16) |
                      ((uint32_t)st[2] << 8)  | (uint32_t)st[3];
        printf("MXO4300 status(0x3C): raw=%02x %02x %02x %02x -> 0x%08x (DONE=%u EN=%u BUSY=%u FAIL=%u)\n",
               st[0], st[1], st[2], st[3], sr,
               (sr >> 8) & 1, (sr >> 10) & 1, (sr >> 12) & 1, (sr >> 13) & 1);
    } else {
        perror("MXO4300 READ_STATUS(0x3C)");
    }

    if (zero)
        memset(fb, 0, finfo.smem_len);
    else
        fill_timing_frame(fb, stride_u32, 0x0000, 0, 0, 0, mode, ctl_mask);
    push_fb(fb_fd, fb, finfo.smem_len, &vinfo);

    if (!live) {
        printf("Dry-run: writing test pattern to /dev/fb0 with HV OFF...\n");
        fill_timing_frame(fb, stride_u32, 0x5555, 1, 0, 0, mode, ctl_mask);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        usleep(50000);
        fill_timing_frame(fb, stride_u32, 0x0000, 0, 0, 0, mode, ctl_mask);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        printf("Dry-run OK! HV rails were never enabled.\n");
        close(g_pg_fd);
        munmap(fb, finfo.smem_len);
        close(fb_fd);
        close(chip_fd);
        return 0;
    }

    const useconds_t frame_us = 11200; /* ~90 Hz */
    int rc = 0;

    printf("Enabling TPS6518x V3P3_EN (0x20, 5ms) -> GPIO 99=1 -> 0x3f -> 0xbf...\n");
    if (tps_hv_enable(1) < 0) {
        rc = 1;
        goto out;
    }

    if (zero) {
        printf("ZERO-CONTROL: all-zero fb0 for %d frames (~%.2f s)...\n", frames, frames * 0.0112);
        memset(fb, 0, finfo.smem_len);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        if (hold_frames(frames, frame_us) < 0) rc = 128 + g_stop_sig;
    } else if (nop) {
        printf("NOP-CONTROL: CTRL skeleton + D[15:0]=0x0000 for %d frames (~%.2f s, swizzle=%d)...\n",
               frames, frames * 0.0112, mode);
        fill_timing_frame(fb, stride_u32, 0x0000, 0, 0, 0, mode, ctl_mask);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        if (hold_frames(frames, frame_us) < 0) rc = 128 + g_stop_sig;
    } else {
        uint16_t pat_a = rev ? 0xAAAA : 0x5555;
        uint16_t pat_b = rev ? 0x5555 : 0xAAAA;

        printf("Phase A (%s, %d frames, swizzle=%d)...\n",
               spatial ? (rev ? "spatial-rev" : "spatial") : (rev ? "0xAAAA" : "0x5555"),
               frames, mode);
        fill_timing_frame(fb, stride_u32, pat_a, 0, spatial, rev, mode, ctl_mask);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        if (hold_frames(frames, frame_us) < 0) {
            rc = 128 + g_stop_sig;
            goto out;
        }

        if (!short_mode) {
            /* Drop HV OFF cleanly during observation pause (no 270 active 0x0000 scans!) */
            memset(fb, 0, finfo.smem_len);
            push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
            printf("HV-OFF standby pause (2500 ms so Phase A stays latched for inspection)...\n");
            if (tps_standby_off() < 0) {
                rc = 1;
                goto out;
            }
            sleep_ms_check(2500);
            if (g_stop_sig) {
                rc = 128 + g_stop_sig;
                goto out;
            }
            if (tps_hv_enable(0) < 0) {
                rc = 1;
                goto out;
            }
        }

        printf("Phase B (%s, %d frames, swizzle=%d)...\n",
               spatial ? (rev ? "spatial-inv-rev" : "spatial-inv") : (rev ? "0x5555" : "0xAAAA"),
               frames, mode);
        fill_timing_frame(fb, stride_u32, pat_b, 0, spatial, !rev, mode, ctl_mask);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
        if (hold_frames(frames, frame_us) < 0) {
            rc = 128 + g_stop_sig;
            goto out;
        }

        /* Leave fb0 zeroed right before shutoff */
        memset(fb, 0, finfo.smem_len);
        push_fb(fb_fd, fb, finfo.smem_len, &vinfo);
    }

out:
    printf("Shutting down HV rails...\n");
    emergency_shutdown();
    if (g_pg_fd >= 0) { close(g_pg_fd); g_pg_fd = -1; }
    munmap(fb, finfo.smem_len);
    close(fb_fd);
    close(chip_fd);
    printf("Done (rc=%d)\n", rc);
    return rc;
}
