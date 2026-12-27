/*
 * Clean double-buffered DRM page-flip E-Ink driver test for Onyx Boox C69HD
 * (ED060XH7 + MXO4300, v17: v=20/2/20 @ 21413 kHz, CLKOUT=0x0e36).
 *
 * - Uses /dev/dri/card0 dumb buffers directly (NO /dev/fb0, NO in-place writes!)
 * - Uses DRM_FORMAT_ABGR8888 (exact stock AB24 + SWAP_GRB: memory [b0, b1, b2, 0xff])
 * - Syncs every frame strictly to hardware vblank via DRM_IOCTL_MODE_PAGE_FLIP
 *   + DRM_MODE_PAGE_FLIP_EVENT (NO usleep frame timing!).
 * - Packs 4 px/word directly in byte[0] across x=37..292, y=7+(757-sx).
 * - Strict TPS6518x pwrgood: requires gpio47 == 1 && reg0x0f == 0xfa.
 *
 * Modes:
 *   eink_drm_flip --live  [frames]   (solid 01 black -> HV-off 1.5s -> solid 10 white)
 *   eink_drm_flip --zero  [frames]   (all-zero dumb buffer control)
 *   eink_drm_flip --geom  [frames]   (full 758x1024 border + upright F + 64x64 sq + diag)
 *   eink_drm_flip --erase [frames]   (10 erase of --geom)
 *   eink_drm_flip --comb  [frames]   (1px..4px sub-byte shift-order ramp in byte[0])
 *   eink_drm_flip --comb-rev [frames](same comb with reverse shift 0,2,4,6 for comparison)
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

#define PANEL_W       1024  /* sy: 0=top .. 1023=bottom (portrait) */
#define PANEL_H       758   /* sx: 0=left .. 757=right (portrait) */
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
            printf("pwrgood OK at %d ms (gpio=1, reg0x0f=0xfa)\n", i + 1);
            if (set_tps(1, 1, 1) < 0) return -1;
            usleep(5000);
            return 0;
        }
    }
    fprintf(stderr, "pwrgood FAILED (gpio=%d, reg0x0f=0x%02x)\n", get_pg(), pg);
    return -1;
}

/* ABGR8888 little-endian: byte0=R=v[7:0], byte1=G=v[15:8], byte2=B=v[23:16], byte3=A=0xff */
static inline uint32_t abgr_word(uint32_t v) {
    return (v & 0x00FFFFFFU) | 0xFF000000U;
}

static int create_dumb(int drm_fd, uint32_t w, uint32_t h, struct dumb_buf *b) {
    struct drm_mode_create_dumb cre = { .width = w, .height = h, .bpp = 32 };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_CREATE_DUMB, &cre) < 0) { perror("CREATE_DUMB"); return -1; }
    b->handle = cre.handle; b->pitch = cre.pitch; b->size = cre.size;
    struct drm_mode_map_dumb map = { .handle = b->handle };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_MAP_DUMB, &map) < 0) { perror("MAP_DUMB"); return -1; }
    b->map = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, drm_fd, map.offset);
    if (b->map == MAP_FAILED) { perror("mmap dumb"); return -1; }
    struct drm_mode_fb_cmd2 fb = {
        .width = w, .height = h, .pixel_format = DRM_FORMAT_ABGR8888,
        .handles = { b->handle }, .pitches = { b->pitch },
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) { perror("ADDFB2"); return -1; }
    b->fb_id = fb.fb_id;
    memset(b->map, 0, b->size);
    return 0;
}

static void destroy_dumb(int drm_fd, struct dumb_buf *b) {
    if (b->fb_id) ioctl(drm_fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
    if (b->map && b->map != MAP_FAILED) munmap(b->map, b->size);
    if (b->handle) {
        struct drm_mode_destroy_dumb d = { .handle = b->handle };
        ioctl(drm_fd, DRM_IOCTL_MODE_DESTROY_DUMB, &d);
    }
}

static int flip_and_wait(int drm_fd, uint32_t crtc_id, uint32_t fb_id) {
    struct drm_mode_crtc_page_flip pf = {
        .fb_id = fb_id, .crtc_id = crtc_id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT, .user_data = 1,
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) < 0) { perror("PAGE_FLIP"); return -1; }
    struct pollfd pfd = { .fd = drm_fd, .events = POLLIN };
    while (!g_stop_sig) {
        int r = poll(&pfd, 1, 500);
        if (r < 0) { if (errno == EINTR) continue; perror("poll"); return -1; }
        if (r == 0) { fprintf(stderr, "vblank flip timeout!\n"); return -1; }
        char ev[256];
        ssize_t n = read(drm_fd, ev, sizeof(ev));
        if (n >= (ssize_t)sizeof(struct drm_event_vblank)) {
            struct drm_event *e = (struct drm_event *)ev;
            if (e->type == DRM_EVENT_FLIP_COMPLETE) return 0;
        }
    }
    return -1;
}

static int is_geom_px(int sx, int sy) {
    if (sx >= 8 && sx < PANEL_H - 8 && sy >= 8 && sy < PANEL_W - 8) {
        if (sx < 12 || sx >= PANEL_H - 12 || sy < 12 || sy >= PANEL_W - 12) return 1;
    }
    if (sx >= 60 && sx < 88 && sy >= 80 && sy < 300)   return 1;
    if (sx >= 60 && sx < 220 && sy >= 80 && sy < 108)  return 1;
    if (sx >= 60 && sx < 180 && sy >= 176 && sy < 204) return 1;
    if (sx >= 634 && sx < 698 && sy >= 900 && sy < 964) return 1;
    int dy = 8 + ((sx - 8) * (PANEL_W - 16)) / (PANEL_H - 16);
    if (sx >= 8 && sx < PANEL_H - 8 && (sy == dy || sy == dy + 1)) return 1;
    return 0;
}

/* Sub-byte shift order comb: 4 horizontal strips near sy=100..900 testing single px%4 = 0,1,2,3 */
static void fill_frame(struct dumb_buf *b, const char *kind, uint32_t code, int rev_shift) {
    uint32_t st = b->pitch / 4;
    const uint32_t sdle_s = 9, sdle_e = 20, d_s = 37, d_e = 293;
    const uint32_t g_s = 169 + V_SYNC * LINE_TIME, g_e = g_s + V_SYNC * LINE_TIME;

    if (strcmp(kind, "zero") == 0) {
        memset(b->map, 0, b->size);
        return;
    }
    for (uint32_t y = 0; y < FRAME_LINES; y++) {
        uint32_t *row = b->map + y * st;
        int in_oe = (y >= V_SYNC && y < V_SYNC + V_UP + V_ACTIVE);
        int in_va = (y >= V_SYNC + V_UP && y < V_SYNC + V_UP + V_ACTIVE);
        uint8_t bytes[H_ACTIVE_PIX] = { 0 };

        if (in_va && code) {
            int py = (int)(y - (V_SYNC + V_UP));
            int sx = (PANEL_H - 1) - py;
            if (strcmp(kind, "solid") == 0) {
                uint8_t pat = (uint8_t)((code << 6) | (code << 4) | (code << 2) | code);
                memset(bytes, pat, sizeof(bytes));
            } else if (strcmp(kind, "geom") == 0) {
                for (int px = 0; px < PANEL_W; px++) {
                    if (is_geom_px(sx, px)) {
                        int sh = rev_shift ? (2 * (px % 4)) : (6 - 2 * (px % 4));
                        bytes[px / 4] |= (uint8_t)(code << sh);
                    }
                }
            } else if (strcmp(kind, "comb") == 0) {
                /* 4 huge strips verifying px%4 ordering directly:
                 * Top (sy=120..279): solid 4px-period 0,1,2,3 = [1,0,0,0] across sx=60..697
                 * Next (sy=340..499): staircase diagonal (sy%4 determines sx phase!)
                 * Bottom (sy=600..855): alternating 1px lines at sy%4==0 (left) vs sy%4==3 (right)
                 */
                if (sx >= 60 && sx < 700) {
                    if (sx < 210) {
                        /* 1px stepped staircase across every 4 vertical px! */
                        for (int px = 120; px < 280; px++) {
                            int sh = rev_shift ? (2 * (px % 4)) : (6 - 2 * (px % 4));
                            int want = (px % 4) == ((sx - 60) / 38);
                            if (want) bytes[px / 4] |= (uint8_t)(code << sh);
                        }
                    } else if (sx >= 240 && sx < 440) {
                        /* Clean 1px comb at sy%4 == 0 vs 3 (80px tall each) */
                        for (int px = 320; px < 520; px++) {
                            int sub = px % 4;
                            int sh = rev_shift ? (2 * sub) : (6 - 2 * sub);
                            int blk = (sx - 240) / 50; /* 0,1,2,3 -> light single slot! */
                            if (sub == blk) bytes[px / 4] |= (uint8_t)(code << sh);
                        }
                    } else if (sx >= 480 && sx < 680) {
                        /* Smooth 2px diagonal: breaks every 4 px if shift order is wrong! */
                        int sy = 560 + (sx - 480);
                        int sh0 = rev_shift ? (2 * (sy % 4)) : (6 - 2 * (sy % 4));
                        bytes[sy / 4] |= (uint8_t)(code << sh0);
                        if (sy + 1 < PANEL_W) {
                            int sh1 = rev_shift ? (2 * ((sy + 1) % 4)) : (6 - 2 * ((sy + 1) % 4));
                            bytes[(sy + 1) / 4] |= (uint8_t)(code << sh1);
                        }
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

static int find_drm_display(int fd, uint32_t *conn_id, uint32_t *crtc_id, struct drm_mode_modeinfo *mode) {
    struct drm_mode_card_res res = { 0 };
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) return -1;
    uint32_t conns[16] = { 0 }, crtcs[16] = { 0 };
    res.connector_id_ptr = (uint64_t)conns; res.crtc_id_ptr = (uint64_t)crtcs;
    res.count_connectors = 16; res.count_crtcs = 16;
    res.count_fbs = 0; res.count_encoders = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) return -1;
    *crtc_id = crtcs[0];
    *conn_id = conns[0];
    struct drm_mode_get_connector c = { .connector_id = *conn_id };
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) return -1;
    struct drm_mode_modeinfo modes[8];
    uint32_t props[16]; uint64_t pvals[16]; uint32_t encs[8];
    c.modes_ptr = (uint64_t)modes; c.count_modes = c.count_modes < 8 ? c.count_modes : 8;
    c.props_ptr = (uint64_t)props; c.prop_values_ptr = (uint64_t)pvals; c.count_props = 0;
    c.encoders_ptr = (uint64_t)encs; c.count_encoders = 0;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0 || c.count_modes < 1) return -1;
    *mode = modes[0];
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) { fprintf(stderr, "Usage: %s --live|--zero|--geom|--erase|--comb|--comb-rev [frames]\n", argv[0]); return 1; }
    const char *cmd = argv[1];
    int frames = (argc > 2) ? atoi(argv[2]) : 15;
    if (frames < 1 || frames > 250) frames = 15;

    atexit(shutdown_all); signal(SIGINT, on_sig); signal(SIGTERM, on_sig);
    int drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (drm_fd < 0) { perror("open /dev/dri/card0"); return 1; }
    uint32_t conn_id = 0, crtc_id = 0;
    struct drm_mode_modeinfo mode = { 0 };
    if (find_drm_display(drm_fd, &conn_id, &crtc_id, &mode) < 0) { fprintf(stderr, "DRM find failed\n"); return 1; }

    struct dumb_buf b_idle = { 0 }, b_act = { 0 }, b_act2 = { 0 };
    if (create_dumb(drm_fd, 301, 769, &b_idle) < 0 ||
        create_dumb(drm_fd, 301, 769, &b_act) < 0 ||
        create_dumb(drm_fd, 301, 769, &b_act2) < 0) return 1;

    fill_frame(&b_idle, "zero", 0, 0);
    struct drm_mode_crtc scrtc = {
        .crtc_id = crtc_id, .fb_id = b_idle.fb_id, .mode = mode,
        .mode_valid = 1, .set_connectors_ptr = (uint64_t)&conn_id, .count_connectors = 1,
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_SETCRTC, &scrtc) < 0) { perror("SETCRTC"); return 1; }
    printf("DRM ABGR8888 vblank flip: conn=%u crtc=%u mode=%ux%u@%uHz clk=%u frames=%d cmd=%s\n",
           conn_id, crtc_id, mode.hdisplay, mode.vdisplay, mode.vrefresh, mode.clock, frames, cmd);

    g_i2c_fd = open("/dev/i2c-0", O_RDWR);
    int gfd = open("/dev/gpiochip1", O_RDONLY);
    struct gpiohandle_request rt = { 0 }, rp = { 0 };
    rt.lines = 3; rt.lineoffsets[0] = 46; rt.lineoffsets[1] = 48; rt.lineoffsets[2] = 99;
    rt.flags = GPIOHANDLE_REQUEST_OUTPUT; strcpy(rt.consumer_label, "df-tps");
    if (ioctl(gfd, GPIO_GET_LINEHANDLE_IOCTL, &rt) < 0) { perror("tps gpio"); return 1; }
    g_tps_fd = rt.fd;
    rp.lines = 1; rp.lineoffsets[0] = 47; rp.flags = GPIOHANDLE_REQUEST_INPUT; strcpy(rp.consumer_label, "df-pg");
    if (ioctl(gfd, GPIO_GET_LINEHANDLE_IOCTL, &rp) < 0) { perror("pg gpio"); return 1; }
    g_pg_fd = rp.fd; close(gfd);

    if (strcmp(cmd, "--zero") == 0) {
        if (tps_on() < 0) return 1;
        for (int i = 0; i < frames; i++) if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_standby();
    } else if (strcmp(cmd, "--live") == 0) {
        fill_frame(&b_act, "solid", 1, 0);
        fill_frame(&b_act2, "solid", 2, 0);
        if (tps_on() < 0) return 1;
        for (int i = 0; i < frames; i++) if (flip_and_wait(drm_fd, crtc_id, b_act.fb_id) < 0) return 1;
        if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0 || flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_standby();
        printf("HV-off pause 1500 ms (black should be latched)...\n");
        usleep(1500000);
        if (tps_on() < 0) return 1;
        for (int i = 0; i < frames; i++) if (flip_and_wait(drm_fd, crtc_id, b_act2.fb_id) < 0) return 1;
        if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0 || flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_standby();
    } else if (strcmp(cmd, "--geom") == 0 || strcmp(cmd, "--erase") == 0) {
        fill_frame(&b_act, "geom", strcmp(cmd, "--geom") == 0 ? 1 : 2, 0);
        if (tps_on() < 0) return 1;
        for (int i = 0; i < frames; i++) if (flip_and_wait(drm_fd, crtc_id, b_act.fb_id) < 0) return 1;
        if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0 || flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_standby();
    } else if (strcmp(cmd, "--comb") == 0 || strcmp(cmd, "--comb-rev") == 0) {
        fill_frame(&b_act, "comb", 1, strcmp(cmd, "--comb-rev") == 0 ? 1 : 0);
        if (tps_on() < 0) return 1;
        for (int i = 0; i < frames; i++) if (flip_and_wait(drm_fd, crtc_id, b_act.fb_id) < 0) return 1;
        if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0 || flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_standby();
    } else {
        fprintf(stderr, "Unknown mode: %s\n", cmd);
        return 1;
    }
    destroy_dumb(drm_fd, &b_act2); destroy_dumb(drm_fd, &b_act); destroy_dumb(drm_fd, &b_idle);
    close(drm_fd);
    printf("Done (rc=0)\n");
    return 0;
}
