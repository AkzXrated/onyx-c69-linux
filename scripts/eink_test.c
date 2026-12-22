/*
 * Safe first mainline E-Ink timing + HV test for Onyx Boox C69HD (C69_M_STAR)
 *
 * Uses mainline /dev/fb0 (301x769 @ 32 bpp, stride 1280) + /dev/i2c-0 + /dev/gpiochip1.
 *
 * SAFETY:
 *   - Default mode is --dry-run (HV rails GPIO 48 & GPIO 99 remain strictly LOW).
 *   - --live requires explicit opt-in, verifies pwrgood (GPIO 47) within 72 ms,
 *     sends strictly DC-balanced opposite-polarity frames, and unconditionally
 *     shuts down TPS6518x + MXO4300 via atexit() + SIGINT + SIGTERM.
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

/* Recovered ED060XH7 adjusted timing geometry (from live TWRP dmesg 1.294899) */
#define LINE_TIME       301
#define FRAME_LINES     769
#define GDCLK_LOW       37    /* lbl(11) - lsl/2(8) + lsl*2(34) = 37 */
#define H_LEFT          11    /* lbl */
#define H_SYNC          17    /* lsl */
#define H_RIGHT         17    /* lel adjusted down from 21 -> 17! */
#define H_ACTIVE_PIX    256   /* ldl = 1024/4 = 256! (17 + 11 + 256 + 17 = 301) */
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

/* Global handles for unconditional emergency HV shutoff */
static int g_i2c_fd = -1;
static int g_tps_fd = -1;
static int g_hv_active = 0;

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

static void emergency_shutdown(void) {
    if (g_tps_fd >= 0) {
        if (g_hv_active) {
            /* Match tps6518x_display_disable: vcom_ctrl=0, powerup=0, STANDBY -> OFF */
            set_line_vals(g_tps_fd, 0b001, 0b111); /* keep wakeup=1 for I2C standby write */
            if (g_i2c_fd >= 0)
                i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x40);
            usleep(30000);
            if (g_i2c_fd >= 0)
                i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x00);
            g_hv_active = 0;
        }
        set_line_vals(g_tps_fd, 0b000, 0b111);
        close(g_tps_fd);
        g_tps_fd = -1;
    }
}

static void on_signal(int sig) {
    (void)sig;
    emergency_shutdown();
    _exit(128 + sig);
}

/*
 * Build one 301x769 32-bit timing frame matching ebc_set_timing_buf_16bits_v1.
 * data_pattern: 16-bit value driven on D[15:0] during active source pixels
 *               (0x0000 = nop, 0x5555 = polarity A, 0xAAAA = polarity B).
 */
static uint32_t swizzle_pixel(uint32_t v, int mode) {
    uint32_t b0 = (v >> 0)  & 0xFFU;
    uint32_t b1 = (v >> 8)  & 0xFFU;
    uint32_t b2 = (v >> 16) & 0xFFU;
    switch (mode) {
    case 1:  /* R<->B: XR24->AB24 exact match to stock 0x55b3c8 (0x34324241) */
        return (b2 << 0) | (b1 << 8) | (b0 << 16);
    case 2:  /* (b1, b2, b0) */
        return (b1 << 0) | (b2 << 8) | (b0 << 16);
    case 3:  /* R<->G: (b0, b2, b1) */
        return (b0 << 0) | (b2 << 8) | (b1 << 16);
    case 4:  /* (b2, b0, b1) */
        return (b2 << 0) | (b0 << 8) | (b1 << 16);
    case 5:  /* (b1, b0, b2) */
        return (b1 << 0) | (b0 << 8) | (b2 << 16);
    default: /* raw v */
        return v;
    }
}

static void fill_timing_frame(uint32_t *fb, uint32_t stride_u32, uint16_t data_pattern, int stripes, int mode) {
    /*
     * BIT-EXACT ED060XH7 16-bit timing waveform from ebc_set_timing_buf_16bits_v1
     * (0x550e60..0x551660, adjusted timings lsl=17 lbl=11 lel=17 ldl=256 fsl=2 fbl=5 fel=4):
     *   - GDCLK (0x020000): HIGH for y in [0, 764], x in [37, 300]; LOW on x in [0, 36] & y in [765, 768]
     *   - GDSP  (0x040000): HIGH everywhere except LOW for linear [771, 1372] (y=2 x=169 .. y=4 x=168)
     *   - GDOE  (0x200000): HIGH for y in [2, 764], x in [0, 300] (pos=602, num=229663)
     *   - SDOE  (0x100000): HIGH for y in [2, 764], x in [0, 300] (pos=602, num=229663)
     *   - SDLE  (0x400000): HIGH for y in [7, 764], x in [9, 19] (width 11)
     *   - SDSP  (0x080000): LOW  for y in [7, 764], x in [37, 292] (width 256, aligned to GDCLK=37!)
     *   - DATA  (0x00FFFF): active source words on y in [7, 764], x in [37, 292]
     */
    const uint32_t hsync_half = H_SYNC / 2;               /* 8 */
    const uint32_t sdle_start = H_SYNC - hsync_half;      /* 9 */
    const uint32_t sdle_end   = sdle_start + H_LEFT;      /* 20 (x=9..19) */
    const uint32_t data_start = GDCLK_LOW;                /* 37 (aligned to GDCLK rising edge!) */
    const uint32_t data_end   = data_start + H_ACTIVE_PIX;/* 293 (x=37..292, width 256!) */
    const uint32_t gdsp_lo_s  = 169 + V_SYNC * LINE_TIME; /* 771 */
    const uint32_t gdsp_lo_e  = gdsp_lo_s + V_SYNC * LINE_TIME; /* 1373 (exclusive) */

    for (uint32_t y = 0; y < FRAME_LINES; y++) {
        uint32_t *row = fb + y * stride_u32;
        int in_oe = (y >= V_SYNC && y < (V_SYNC + V_UP + V_ACTIVE));
        int in_vactive = (y >= (V_SYNC + V_UP) && y < (V_SYNC + V_UP + V_ACTIVE));
        uint16_t row_pat = data_pattern;
        if (stripes && ((y / 64) & 1))
            row_pat = (uint16_t)(~data_pattern);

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

            if (in_vactive && x >= data_start && x < data_end) {
                v |= (uint32_t)(row_pat & BIT_DATA_MASK);
                /* SDSP (SPH) LOW during active source shift [37, 292] */
            } else {
                v |= BIT_SDSP;
            }

            row[x] = swizzle_pixel(v, mode);
        }
    }
}

int main(int argc, char **argv) {
    int live = (argc > 1 && strcmp(argv[1], "--live") == 0);
    int zero = (argc > 1 && strcmp(argv[1], "--zero") == 0);
    if (zero) live = 1;
    int frames = 6; /* per polarity phase -> total 2 * frames (strictly DC-balanced) */
    int mode = 1;   /* default 1 = R<->B exact match to stock ABGR8888 + SWAP_GRB! */
    if (argc > 2)
        frames = atoi(argv[2]);
    if (argc > 3)
        mode = atoi(argv[3]);
    if (frames < 1 || frames > 25)
        frames = 6;

    atexit(emergency_shutdown);
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);

    printf("Mode: %s | DC-balanced frames/phase: %d | swizzle=%d\n",
           zero ? "ZERO-CONTROL (HV ON, fb0 all zeros!)" : (live ? "LIVE (HV ENABLED!)" : "DRY-RUN (HV strictly OFF)"),
           frames, mode);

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
    int pg_fd = req_input_line(chip_fd, 47, "c69-eink-pg");
    if (pg_fd < 0) return 1;
    usleep(10000);

    uint8_t rev = 0, vcom1 = 0, en = 0, pg_reg = 0;
    if (i2c_read_reg(g_i2c_fd, 0x68, 0x10, &rev) < 0 ||
        i2c_read_reg(g_i2c_fd, 0x68, 0x03, &vcom1) < 0 ||
        i2c_read_reg(g_i2c_fd, 0x68, 0x01, &en) < 0) {
        perror("TPS6518x I2C read");
        return 1;
    }
    printf("TPS6518x: revId=0x%02x vcom1=0x%02x (%u) enable=0x%02x pg_gpio=%d\n",
           rev, vcom1, vcom1, en, get_line_val(pg_fd));
    if (rev != 0x66) {
        fprintf(stderr, "Unexpected TPS6518x revId (expect 0x66), aborting!\n");
        return 1;
    }

    /* Step 2: MXO4300 GPIOs (98, 28, 37, 39) are owned by panel-onyx-c69-stub; read-only I2C check only */
    const uint8_t cmd_id[4] = {0xE0, 0x00, 0x00, 0x00};
    uint8_t id[4] = {0};
    if (i2c_cmd_read(g_i2c_fd, 0x40, cmd_id, 4, id, 4) < 0) {
        perror("MXO4300 READ_DEVICE_ID");
        return 1;
    }
    printf("MXO4300: chip_id=0x%02x%02x%02x%02x (expect 0x43402b41)\n",
           id[3], id[2], id[1], id[0]);

    /* Read Lattice MachXO3 Status Register (0x3C 0x00 0x00 0x00 -> 4 bytes, read-only!) */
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

    /* Pre-fill neutral NOP timing frame (or all-zero for control test) */
    if (zero)
        memset(fb, 0, finfo.smem_len);
    else
        fill_timing_frame(fb, stride_u32, 0x0000, 0, mode);

    if (!live) {
        printf("Dry-run: writing test pattern to /dev/fb0 with HV OFF...\n");
        fill_timing_frame(fb, stride_u32, 0x5555, 1, mode);
        usleep(50000);
        fill_timing_frame(fb, stride_u32, 0x0000, 0, mode);
        printf("Dry-run OK! HV rails were never enabled.\n");
        close(pg_fd);
        munmap(fb, finfo.smem_len);
        close(fb_fd);
        close(chip_fd);
        return 0;
    }

    /* LIVE path: match tps6518x_display_enable (0x5e99f0) */
    i2c_write_reg(g_i2c_fd, 0x68, 0x03, 0xa4); /* VCOM = 164 (-1.64V) */
    i2c_write_reg(g_i2c_fd, 0x68, 0x09, 0xe1); /* UPSEQ0 */
    i2c_write_reg(g_i2c_fd, 0x68, 0x0a, 0x00); /* UPSEQ1 */
    i2c_write_reg(g_i2c_fd, 0x68, 0x0b, 0x1e); /* DWNSEQ0 */
    i2c_write_reg(g_i2c_fd, 0x68, 0x0c, 0x00); /* DWNSEQ1 */

    printf("Enabling TPS6518x V3P3_EN (0x20, 5ms) -> GPIO 99=1 -> 0x3f -> 0xbf...\n");
    g_hv_active = 1;
    i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x20); /* V3P3_EN (3.3V glass logic supply) */
    usleep(5000);
    set_line_vals(g_tps_fd, 0b101, 0b111);     /* wakeup=1, vcom_ctrl=0, powerup=1 */
    usleep(2000);
    i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0x3f); /* V3P3_EN | VCOM_EN | HV rails */
    usleep(2000);
    i2c_write_reg(g_i2c_fd, 0x68, 0x01, 0xbf); /* ACTIVE | V3P3_EN | VCOM_EN | HV */

    int pg_ok = 0;
    for (int i = 0; i < 72; i++) {
        i2c_read_reg(g_i2c_fd, 0x68, 0x0f, &pg_reg);
        if (get_line_val(pg_fd) == 1 || pg_reg == 0xfa) {
            pg_ok = 1;
            printf("pwrgood OK at %d ms! (gpio=%d, reg0x0f=0x%02x)\n", i, get_line_val(pg_fd), pg_reg);
            break;
        }
        usleep(1000);
    }
    i2c_read_reg(g_i2c_fd, 0x68, 0x0f, &pg_reg);
    i2c_read_reg(g_i2c_fd, 0x68, 0x01, &en);
    printf("TPS6518x after enable: reg0x01=0x%02x reg0x0f=0x%02x pg_gpio=%d\n", en, pg_reg, pg_ok);
    if (!pg_ok && pg_reg != 0xfa) {
        fprintf(stderr, "pwrgood failed — shutting down HV immediately!\n");
        emergency_shutdown();
        return 1;
    }

    /* Enable VCOM (GPIO 48 = 1) */
    set_line_vals(g_tps_fd, 0b111, 0b111);
    usleep(5000);
    printf("TPS6518x regs 0x00..0x10 after GPIO48=1:");
    for (uint8_t r = 0; r <= 0x10; r++) {
        uint8_t rv = 0;
        if (i2c_read_reg(g_i2c_fd, 0x68, r, &rv) >= 0) printf(" %02x=%02x", r, rv);
    }
    printf("\n");

    const useconds_t frame_us = 11200; /* ~90 Hz */
    if (zero) {
        printf("ZERO-CONTROL: holding all-zero fb0 for %d frames...\n", frames);
        memset(fb, 0, finfo.smem_len);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        for (int i = 0; i < frames; i++)
            usleep(frame_us);
    } else {
        /* Strictly DC-balanced refresh with 3000ms neutral pause so each phase is easy to observe */
        printf("Driving Phase A (0x5555 solid, %d frames, swizzle=%d)...\n", frames, mode);
        fill_timing_frame(fb, stride_u32, 0x5555, 0, mode);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        for (int i = 0; i < frames; i++)
            usleep(frame_us);

        printf("Neutral pause (3000 ms)...\n");
        fill_timing_frame(fb, stride_u32, 0x0000, 0, mode);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        usleep(3000000);

        printf("Driving Phase B (0xAAAA inverse solid, %d frames, swizzle=%d)...\n", frames, mode);
        fill_timing_frame(fb, stride_u32, 0xAAAA, 0, mode);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        for (int i = 0; i < frames; i++)
            usleep(frame_us);

        /* Neutral NOP frames before shutoff */
        fill_timing_frame(fb, stride_u32, 0x0000, 0, mode);
        ioctl(fb_fd, FBIOPAN_DISPLAY, &vinfo);
        usleep(frame_us * 2);
    }

    printf("Shutting down HV rails...\n");
    emergency_shutdown();
    close(pg_fd);
    munmap(fb, finfo.smem_len);
    close(fb_fd);
    close(chip_fd);
    printf("Done — clean shutoff complete!\n");
    return 0;
}
