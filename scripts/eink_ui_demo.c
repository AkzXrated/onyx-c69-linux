/*
 * 1-bit DU display & partial-update demo for Onyx Boox C69HD
 * (ED060XH7 + MXO4300, mainline v6.19.14 v18).
 *
 * Verified hardware contract:
 *   - DRM /dev/dri/card0, ABGR8888 (stock AB24 + SWAP_GRB), double-buffered
 *     vblank-synced DRM_IOCTL_MODE_PAGE_FLIP (zero tearing).
 *   - Portrait 758x1024 (sx: 0..757 L->R, sy: 0..1023 T->B):
 *       y = 7 + (757 - sx), x = 37 + sy / 4, byte[0] shift = 6 - 2 * (sy % 4)
 *   - byte[1] is ignored on ED060XH7; polarity: 00=hold, 01=black, 10=white.
 *   - Strict TPS6518x pwrgood (gpio47 == 1 && reg0x0f == 0xfa) + unconditional
 *     HV-OFF shutdown between updates and on exit/SIGINT/SIGTERM.
 *
 * Usage:
 *   eink_ui_demo --clear [frames]
 *   eink_ui_demo --demo  [frames]   (clear -> status card -> 5 partial updates)
 *   eink_ui_demo --checker [frames] (full-screen 1px/2px/4px/8px test card)
 */

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/gpio.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define W 758
#define H 1024
#define LINE_TIME     301
#define FRAME_LINES   769
#define GDCLK_LOW     37
#define H_ACTIVE_PIX  256
#define V_SYNC        2
#define V_UP          5
#define V_ACTIVE      758

#define BIT_DATA_MASK 0x0000FFFFU
#define BIT_GDCLK     0x00020000U
#define BIT_GDSP      0x00040000U
#define BIT_SDSP      0x00080000U
#define BIT_SDOE      0x00100000U
#define BIT_GDOE      0x00200000U
#define BIT_SDLE      0x00400000U
#define CTL_ALL       0x007E0000U

struct dumb_buf {
    uint32_t handle, fb_id, pitch, size;
    uint32_t *map;
};

static int g_i2c_fd = -1, g_tps_fd = -1, g_pg_fd = -1, g_tps_active = 0;
static volatile sig_atomic_t g_stop_sig = 0;
static void on_sig(int s) { g_stop_sig = s; }

static int i2c_wr(uint8_t addr, uint8_t reg, uint8_t val) {
    uint8_t b[2] = { reg, val };
    struct i2c_msg m = { addr, 0, 2, b };
    struct i2c_rdwr_ioctl_data d = { &m, 1 };
    return ioctl(g_i2c_fd, I2C_RDWR, &d);
}
static int i2c_rd(uint8_t addr, uint8_t reg, uint8_t *val) {
    struct i2c_msg m[2] = { { addr, 0, 1, &reg }, { addr, I2C_M_RD, 1, val } };
    struct i2c_rdwr_ioctl_data d = { m, 2 };
    return ioctl(g_i2c_fd, I2C_RDWR, &d);
}
static int set_tps(uint8_t w, uint8_t v, uint8_t p) {
    struct gpiohandle_data d = { .values = { w, v, p } };
    return ioctl(g_tps_fd, GPIOHANDLE_SET_LINE_VALUES_IOCTL, &d);
}
static int get_pg(void) {
    struct gpiohandle_data d = { 0 };
    if (g_pg_fd < 0 || ioctl(g_pg_fd, GPIOHANDLE_GET_LINE_VALUES_IOCTL, &d) < 0) return -1;
    return d.values[0];
}
static void tps_standby(void) {
    if (!g_tps_active) return;
    if (g_tps_fd >= 0) set_tps(1, 0, 0);
    if (g_i2c_fd >= 0) { i2c_wr(0x68, 0x01, 0x40); usleep(30000); i2c_wr(0x68, 0x01, 0x00); }
    if (g_tps_fd >= 0) set_tps(0, 0, 0);
    g_tps_active = 0;
}
static void shutdown_all(void) {
    tps_standby();
    if (g_pg_fd >= 0) { close(g_pg_fd); g_pg_fd = -1; }
    if (g_tps_fd >= 0) { close(g_tps_fd); g_tps_fd = -1; }
    if (g_i2c_fd >= 0) { close(g_i2c_fd); g_i2c_fd = -1; }
}
static int tps_on(void) {
    if (set_tps(1, 0, 0) < 0) return -1;
    usleep(5000);
    uint8_t rev = 0, vc = 0, pg = 0;
    if (i2c_rd(0x68, 0x10, &rev) < 0 || rev != 0x66) return -1;
    if (i2c_rd(0x68, 0x03, &vc) < 0 || vc != 0xa4) return -1;
    g_tps_active = 1;
    if (i2c_wr(0x68, 0x03, 0xa4) < 0 || i2c_wr(0x68, 0x09, 0xe1) < 0 ||
        i2c_wr(0x68, 0x0a, 0x00) < 0 || i2c_wr(0x68, 0x0b, 0x1e) < 0 ||
        i2c_wr(0x68, 0x0c, 0x00) < 0 || i2c_wr(0x68, 0x01, 0x20) < 0) return -1;
    usleep(5000);
    if (set_tps(1, 0, 1) < 0) return -1;
    usleep(2000);
    if (i2c_wr(0x68, 0x01, 0x3f) < 0) return -1;
    usleep(2000);
    if (i2c_wr(0x68, 0x01, 0xbf) < 0) return -1;
    for (int i = 0; i < 72; i++) {
        usleep(1000);
        int g = get_pg();
        if (i2c_rd(0x68, 0x0f, &pg) < 0) return -1;
        if (g == 1 && pg == 0xfa) {
            if (set_tps(1, 1, 1) < 0) return -1;
            usleep(5000);
            return 0;
        }
    }
    fprintf(stderr, "pwrgood FAILED (gpio=%d, reg0x0f=0x%02x)\n", get_pg(), pg);
    return -1;
}

static inline uint32_t abgr_word(uint32_t v) { return (v & 0x00FFFFFFU) | 0xFF000000U; }

static int create_dumb(int fd, uint32_t w, uint32_t h, struct dumb_buf *b) {
    struct drm_mode_create_dumb cre = { .width = w, .height = h, .bpp = 32 };
    if (ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cre) < 0) { perror("CREATE_DUMB"); return -1; }
    b->handle = cre.handle; b->pitch = cre.pitch; b->size = cre.size;
    struct drm_mode_map_dumb map = { .handle = b->handle };
    if (ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) { perror("MAP_DUMB"); return -1; }
    b->map = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, map.offset);
    if (b->map == MAP_FAILED) { perror("mmap"); return -1; }
    struct drm_mode_fb_cmd2 fb = {
        .width = w, .height = h, .pixel_format = DRM_FORMAT_ABGR8888,
        .handles = { b->handle }, .pitches = { b->pitch },
    };
    if (ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) { perror("ADDFB2"); return -1; }
    b->fb_id = fb.fb_id;
    memset(b->map, 0, b->size);
    return 0;
}

static void destroy_dumb(int fd, struct dumb_buf *b) {
    if (b->fb_id) ioctl(fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
    if (b->map && b->map != MAP_FAILED) munmap(b->map, b->size);
    if (b->handle) {
        struct drm_mode_destroy_dumb d = { .handle = b->handle };
        ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
    }
}

static int flip_and_wait(int fd, uint32_t crtc_id, uint32_t fb_id) {
    struct drm_mode_crtc_page_flip pf = {
        .fb_id = fb_id, .crtc_id = crtc_id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT, .user_data = 1,
    };
    if (ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) < 0) { perror("PAGE_FLIP"); return -1; }
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    while (!g_stop_sig) {
        int r = poll(&pfd, 1, 500);
        if (r < 0) { if (errno == EINTR) continue; perror("poll"); return -1; }
        if (r == 0) { fprintf(stderr, "vblank timeout!\n"); return -1; }
        char ev[256];
        ssize_t n = read(fd, ev, sizeof(ev));
        if (n >= (ssize_t)sizeof(struct drm_event_vblank)) {
            if (((struct drm_event *)ev)->type == DRM_EVENT_FLIP_COMPLETE) return 0;
        }
    }
    return -1;
}

static int find_drm(int fd, uint32_t *conn_id, uint32_t *crtc_id, struct drm_mode_modeinfo *mode) {
    struct drm_mode_card_res res = { 0 };
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) return -1;
    uint32_t conns[16] = { 0 }, crtcs[16] = { 0 };
    res.connector_id_ptr = (uint64_t)conns; res.crtc_id_ptr = (uint64_t)crtcs;
    res.count_connectors = 16; res.count_crtcs = 16;
    res.count_fbs = 0; res.count_encoders = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) return -1;
    *crtc_id = crtcs[0]; *conn_id = conns[0];
    struct drm_mode_get_connector c = { .connector_id = *conn_id };
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) return -1;
    struct drm_mode_modeinfo modes[8];
    c.modes_ptr = (uint64_t)modes; c.count_modes = c.count_modes < 8 ? c.count_modes : 8;
    c.count_props = 0; c.count_encoders = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0 || c.count_modes < 1) return -1;
    *mode = modes[0];
    return 0;
}

/* Encode 1-bit frame diff (old_px -> new_px) into DSI ABGR8888 timing buffer.
 *   force_code != 0 overrides diff with uniform code (1=black, 2=white).
 */
static void encode_diff(struct dumb_buf *b, const uint8_t *old_px, const uint8_t *new_px, uint32_t force_code) {
    uint32_t st = b->pitch / 4;
    const uint32_t sdle_s = 9, sdle_e = 20, d_s = 37, d_e = 293;
    const uint32_t g_s = 169 + V_SYNC * LINE_TIME, g_e = g_s + V_SYNC * LINE_TIME;

    for (uint32_t y = 0; y < FRAME_LINES; y++) {
        uint32_t *row = b->map + y * st;
        int in_oe = (y >= V_SYNC && y < V_SYNC + V_UP + V_ACTIVE);
        int in_va = (y >= V_SYNC + V_UP && y < V_SYNC + V_UP + V_ACTIVE);
        uint8_t bytes[H_ACTIVE_PIX] = { 0 };

        if (in_va) {
            if (force_code) {
                uint8_t pat = (uint8_t)((force_code << 6) | (force_code << 4) | (force_code << 2) | force_code);
                memset(bytes, pat, sizeof(bytes));
            } else {
                int sx = (W - 1) - (int)(y - (V_SYNC + V_UP));
                for (int sy = 0; sy < H; sy++) {
                    uint8_t o = old_px[sy * W + sx];
                    uint8_t n = new_px[sy * W + sx];
                    if (o != n) {
                        uint32_t code = n ? 1U : 2U; /* 0->1: 01 black, 1->0: 10 white */
                        bytes[sy / 4] |= (uint8_t)(code << (6 - 2 * (sy % 4)));
                    }
                }
            }
        }
        for (uint32_t x = 0; x < LINE_TIME; x++) {
            uint32_t v = 0, lin = y * LINE_TIME + x;
            if (y < V_SYNC + V_UP + V_ACTIVE && x >= GDCLK_LOW) v |= BIT_GDCLK;
            if (!(lin >= g_s && lin < g_e)) v |= BIT_GDSP;
            if (in_oe) v |= BIT_GDOE | BIT_SDOE;
            if (in_va && x >= sdle_s && x < sdle_e) v |= BIT_SDLE;
            if (in_va && x >= d_s && x < d_e) v |= (uint32_t)bytes[x - d_s];
            else v |= BIT_SDSP;
            row[x] = abgr_word(v & (BIT_DATA_MASK | CTL_ALL));
        }
    }
}

static int drive_buf(int drm_fd, uint32_t crtc_id, struct dumb_buf *b_act, struct dumb_buf *b_idle, int frames) {
    if (tps_on() < 0) return -1;
    for (int i = 0; i < frames; i++)
        if (flip_and_wait(drm_fd, crtc_id, b_act->fb_id) < 0) return -1;
    if (flip_and_wait(drm_fd, crtc_id, b_idle->fb_id) < 0 ||
        flip_and_wait(drm_fd, crtc_id, b_idle->fb_id) < 0) return -1;
    tps_standby();
    return 0;
}

/* Minimal crisp 5x7 uppercase/digit/symbol font (column-major LSB top) */
static const uint8_t *glyph5x7(char c) {
    static const uint8_t sp[5] = {0,0,0,0,0};
    if (c >= 'a' && c <= 'z') c = (char)(c - 32);
    switch (c) {
    case '0': { static const uint8_t g[5]={0x3e,0x51,0x49,0x45,0x3e}; return g; }
    case '1': { static const uint8_t g[5]={0x00,0x42,0x7f,0x40,0x00}; return g; }
    case '2': { static const uint8_t g[5]={0x42,0x61,0x51,0x49,0x46}; return g; }
    case '3': { static const uint8_t g[5]={0x21,0x41,0x45,0x4b,0x31}; return g; }
    case '4': { static const uint8_t g[5]={0x18,0x14,0x12,0x7f,0x10}; return g; }
    case '5': { static const uint8_t g[5]={0x27,0x45,0x45,0x45,0x39}; return g; }
    case '6': { static const uint8_t g[5]={0x3c,0x4a,0x49,0x49,0x30}; return g; }
    case '7': { static const uint8_t g[5]={0x01,0x71,0x09,0x05,0x03}; return g; }
    case '8': { static const uint8_t g[5]={0x36,0x49,0x49,0x49,0x36}; return g; }
    case '9': { static const uint8_t g[5]={0x06,0x49,0x49,0x29,0x1e}; return g; }
    case 'A': { static const uint8_t g[5]={0x7e,0x11,0x11,0x11,0x7e}; return g; }
    case 'B': { static const uint8_t g[5]={0x7f,0x49,0x49,0x49,0x36}; return g; }
    case 'C': { static const uint8_t g[5]={0x3e,0x41,0x41,0x41,0x22}; return g; }
    case 'D': { static const uint8_t g[5]={0x7f,0x41,0x41,0x22,0x1c}; return g; }
    case 'E': { static const uint8_t g[5]={0x7f,0x49,0x49,0x49,0x41}; return g; }
    case 'F': { static const uint8_t g[5]={0x7f,0x09,0x09,0x09,0x01}; return g; }
    case 'G': { static const uint8_t g[5]={0x3e,0x41,0x49,0x49,0x7a}; return g; }
    case 'H': { static const uint8_t g[5]={0x7f,0x08,0x08,0x08,0x7f}; return g; }
    case 'I': { static const uint8_t g[5]={0x00,0x41,0x7f,0x41,0x00}; return g; }
    case 'K': { static const uint8_t g[5]={0x7f,0x08,0x14,0x22,0x41}; return g; }
    case 'L': { static const uint8_t g[5]={0x7f,0x40,0x40,0x40,0x40}; return g; }
    case 'M': { static const uint8_t g[5]={0x7f,0x02,0x0c,0x02,0x7f}; return g; }
    case 'N': { static const uint8_t g[5]={0x7f,0x04,0x08,0x10,0x7f}; return g; }
    case 'O': { static const uint8_t g[5]={0x3e,0x41,0x41,0x41,0x3e}; return g; }
    case 'P': { static const uint8_t g[5]={0x7f,0x09,0x09,0x09,0x06}; return g; }
    case 'R': { static const uint8_t g[5]={0x7f,0x09,0x19,0x29,0x46}; return g; }
    case 'S': { static const uint8_t g[5]={0x46,0x49,0x49,0x49,0x31}; return g; }
    case 'T': { static const uint8_t g[5]={0x01,0x01,0x7f,0x01,0x01}; return g; }
    case 'U': { static const uint8_t g[5]={0x3f,0x40,0x40,0x40,0x3f}; return g; }
    case 'V': { static const uint8_t g[5]={0x1f,0x20,0x40,0x20,0x1f}; return g; }
    case 'W': { static const uint8_t g[5]={0x3f,0x40,0x38,0x40,0x3f}; return g; }
    case 'X': { static const uint8_t g[5]={0x63,0x14,0x08,0x14,0x63}; return g; }
    case 'Y': { static const uint8_t g[5]={0x07,0x08,0x70,0x08,0x07}; return g; }
    case 'Z': { static const uint8_t g[5]={0x61,0x51,0x49,0x45,0x43}; return g; }
    case ':': { static const uint8_t g[5]={0x00,0x36,0x36,0x00,0x00}; return g; }
    case '.': { static const uint8_t g[5]={0x00,0x60,0x60,0x00,0x00}; return g; }
    case '-': { static const uint8_t g[5]={0x08,0x08,0x08,0x08,0x08}; return g; }
    case '/': { static const uint8_t g[5]={0x20,0x10,0x08,0x04,0x02}; return g; }
    case '(': { static const uint8_t g[5]={0x00,0x1c,0x22,0x41,0x00}; return g; }
    case ')': { static const uint8_t g[5]={0x00,0x41,0x22,0x1c,0x00}; return g; }
    case ',': { static const uint8_t g[5]={0x00,0x80,0x60,0x00,0x00}; return g; }
    case '!': { static const uint8_t g[5]={0x00,0x00,0x5f,0x00,0x00}; return g; }
    default: return sp;
    }
}

static inline void set_px(uint8_t *fb, int x, int y, uint8_t v) {
    if (x >= 0 && x < W && y >= 0 && y < H) fb[y * W + x] = v;
}
static void fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t v) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++)
            set_px(fb, i, j, v);
}
static void draw_rect(uint8_t *fb, int x, int y, int w, int h, int t, uint8_t v) {
    fill_rect(fb, x, y, w, t, v);
    fill_rect(fb, x, y + h - t, w, t, v);
    fill_rect(fb, x, y, t, h, v);
    fill_rect(fb, x + w - t, y, t, h, v);
}
static void draw_text(uint8_t *fb, int x, int y, const char *s, int scale, uint8_t v) {
    for (; *s; s++, x += 6 * scale) {
        const uint8_t *g = glyph5x7(*s);
        for (int col = 0; col < 5; col++)
            for (int row = 0; row < 7; row++)
                if ((g[col] >> row) & 1)
                    fill_rect(fb, x + col * scale, y + row * scale, scale, scale, v);
    }
}

static void render_card(uint8_t *fb, int step) {
    memset(fb, 0, W * H);
    draw_rect(fb, 16, 16, W - 32, H - 32, 4, 1);
    /* Header band */
    fill_rect(fb, 36, 36, W - 72, 148, 1);
    draw_text(fb, 76, 62, "ONYX C69HD", 9, 0);
    draw_text(fb, 76, 138, "MAINLINE LINUX 6.19.14", 3, 0);

    /* Info rows */
    draw_rect(fb, 36, 212, W - 72, 316, 3, 1);
    draw_text(fb, 64, 240, "KERNEL: V18 (3/3 OK)", 4, 1);
    draw_text(fb, 64, 294, "PANEL : 758X1024 86HZ", 4, 1);
    draw_text(fb, 64, 348, "DSI0  : FIFO 0X11001010", 4, 1);
    draw_text(fb, 64, 402, "PACK  : BYTE0 4PX 6420", 4, 1);
    draw_text(fb, 64, 456, "SYNC  : DRM VBLANK FLIP", 4, 1);

    /* Partial-update live counter box */
    draw_rect(fb, 36, 560, W - 72, 200, 4, 1);
    char num[32];
    snprintf(num, sizeof(num), "PARTIAL: %02d/05", step);
    draw_text(fb, 84, 598, num, 6, 1);
    draw_rect(fb, 64, 678, W - 128, 48, 3, 1);
    int bar_w = ((W - 140) * step) / 5;
    if (bar_w > 0) fill_rect(fb, 70, 684, bar_w, 36, 1);

    /* Fine calibration strip (1px, 2px, 4px, 8px checkerboards) */
    draw_rect(fb, 36, 792, W - 72, 168, 3, 1);
    draw_text(fb, 64, 810, "CHECKER: 1PX  2PX  4PX  8PX", 3, 1);
    int sizes[4] = { 1, 2, 4, 8 };
    for (int k = 0; k < 4; k++) {
        int bx = 64 + k * 164, by = 848, bw = 136, bh = 88, sz = sizes[k];
        draw_rect(fb, bx - 2, by - 2, bw + 4, bh + 4, 2, 1);
        for (int j = 0; j < bh; j++)
            for (int i = 0; i < bw; i++)
                if (((i / sz) + (j / sz)) & 1) set_px(fb, bx + i, by + j, 1);
    }
}

static void render_checker_full(uint8_t *fb) {
    memset(fb, 0, W * H);
    draw_rect(fb, 12, 12, W - 24, H - 24, 3, 1);
    int sizes[4] = { 1, 2, 4, 8 };
    for (int k = 0; k < 4; k++) {
        int bx = 28 + (k % 2) * 356, by = 28 + (k / 2) * 484, bw = 340, bh = 444, sz = sizes[k];
        char lbl[16]; snprintf(lbl, sizeof(lbl), "%dPX CHECK", sz);
        draw_text(fb, bx + 4, by, lbl, 3, 1);
        draw_rect(fb, bx - 2, by + 30, bw + 4, bh + 4, 2, 1);
        for (int j = 0; j < bh; j++)
            for (int i = 0; i < bw; i++)
                if (((i / sz) + (j / sz)) & 1) set_px(fb, bx + i, by + 32 + j, 1);
    }
}

int main(int argc, char **argv) {
    const char *cmd = (argc > 1) ? argv[1] : "--demo";
    int frames = (argc > 2) ? atoi(argv[2]) : 12;
    if (frames < 1 || frames > 30) frames = 12;

    atexit(shutdown_all); signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    int drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (drm_fd < 0) { perror("open /dev/dri/card0"); return 1; }
    uint32_t conn_id = 0, crtc_id = 0;
    struct drm_mode_modeinfo mode = { 0 };
    if (find_drm(drm_fd, &conn_id, &crtc_id, &mode) < 0) return 1;

    struct dumb_buf b_idle = { 0 }, b_act = { 0 };
    if (create_dumb(drm_fd, 301, 769, &b_idle) < 0 || create_dumb(drm_fd, 301, 769, &b_act) < 0) return 1;
    memset(b_idle.map, 0, b_idle.size);
    struct drm_mode_crtc scrtc = {
        .crtc_id = crtc_id, .fb_id = b_idle.fb_id, .mode = mode,
        .mode_valid = 1, .set_connectors_ptr = (uint64_t)&conn_id, .count_connectors = 1,
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_SETCRTC, &scrtc) < 0) { perror("SETCRTC"); return 1; }

    g_i2c_fd = open("/dev/i2c-0", O_RDWR);
    int gfd = open("/dev/gpiochip1", O_RDONLY);
    struct gpiohandle_request rt = { 0 }, rp = { 0 };
    rt.lines = 3; rt.lineoffsets[0]=46; rt.lineoffsets[1]=48; rt.lineoffsets[2]=99;
    rt.flags = GPIOHANDLE_REQUEST_OUTPUT; strcpy(rt.consumer_label, "ui-tps");
    if (ioctl(gfd, GPIO_GET_LINEHANDLE_IOCTL, &rt) < 0) return 1;
    g_tps_fd = rt.fd;
    rp.lines = 1; rp.lineoffsets[0]=47; rp.flags = GPIOHANDLE_REQUEST_INPUT; strcpy(rp.consumer_label, "ui-pg");
    if (ioctl(gfd, GPIO_GET_LINEHANDLE_IOCTL, &rp) < 0) return 1;
    g_pg_fd = rp.fd; close(gfd);

    uint8_t *old_px = calloc(W * H, 1);
    uint8_t *new_px = calloc(W * H, 1);
    if (!old_px || !new_px) return 1;

    /* Clean anti-ghosting flash: black -> white */
    encode_diff(&b_act, old_px, new_px, 1);
    if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, 15) < 0) return 1;
    usleep(120000);
    encode_diff(&b_act, old_px, new_px, 2);
    if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, 15) < 0) return 1;
    printf("Clear flash complete (frames=%d)\n", frames);

    if (strcmp(cmd, "--clear") == 0) {
        /* already cleared */
    } else if (strcmp(cmd, "--checker") == 0) {
        render_checker_full(new_px);
        encode_diff(&b_act, old_px, new_px, 0);
        if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, frames) < 0) return 1;
    } else {
        /* Render initial status card (step 0) */
        render_card(new_px, 0);
        encode_diff(&b_act, old_px, new_px, 0);
        if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, frames) < 0) return 1;
        memcpy(old_px, new_px, W * H);
        printf("Card drawn (step 0/5) — starting 5 true 1-bit partial updates...\n");
        for (int step = 1; step <= 5 && !g_stop_sig; step++) {
            usleep(900000);
            render_card(new_px, step);
            encode_diff(&b_act, old_px, new_px, 0);
            if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, frames) < 0) return 1;
            memcpy(old_px, new_px, W * H);
            printf("  partial update %d/5 OK\n", step);
        }
    }

    free(old_px); free(new_px);
    destroy_dumb(drm_fd, &b_act); destroy_dumb(drm_fd, &b_idle);
    close(drm_fd);
    printf("Done (rc=0)\n");
    return 0;
}
