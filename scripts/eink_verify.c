/*
 * Step 2 E-Ink & /dev/tps6518x verification tool for Onyx Boox C69HD.
 * Uses ONLY the crash-safe kernel HV guard (/dev/tps6518x) and double-buffered
 * DRM ABGR8888 vblank page flips (no raw /dev/i2c-0 or /dev/gpiochip1 access).
 *
 * Modes:
 *   eink_verify --live [frames]       solid 01 black -> HV-off 1.5s -> solid 10 white
 *   eink_verify --zero [frames]       all-zero dumb buffer control (screen untouched)
 *   eink_verify --geom [frames]       border + upright F + 64x64 square + 2px diagonal
 *   eink_verify --erase [frames]      10 erase of --geom pixels
 *   eink_verify --partial [frames]    1-bit partial bar update (no full flash)
 *   eink_verify --hold [ms]           turn HV ON, sleep ms (for kill -9 / timeout test)
 */

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#define PANEL_W       1024
#define PANEL_H       758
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

static int g_tps_fd = -1;
static int g_tps_active = 0;
static volatile sig_atomic_t g_stop_sig = 0;
static void on_sig(int s) { g_stop_sig = s; }

static void write_blank(const char *v) {
    int fd = open("/sys/class/graphics/fb0/blank", O_WRONLY | O_CLOEXEC);
    if (fd >= 0) {
        (void)write(fd, v, strlen(v));
        close(fd);
    }
}

static int tps_set(int on) {
    const char *s = on ? "1\n" : "0\n";
    if (g_tps_fd < 0) return -1;
    if (write(g_tps_fd, s, 2) < 0) return -1;
    g_tps_active = on;
    return 0;
}

static void shutdown_all(void) {
    if (g_tps_fd >= 0) {
        if (g_tps_active) {
            (void)write(g_tps_fd, "0\n", 2);
            g_tps_active = 0;
        }
        close(g_tps_fd);
        g_tps_fd = -1;
    }
    write_blank("4\n");
}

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

static void fill_frame(struct dumb_buf *b, const char *kind, uint32_t code, int p0, int p1) {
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
                        int sh = 6 - 2 * (px % 4);
                        bytes[px / 4] |= (uint8_t)(code << sh);
                    }
                }
            } else if (strcmp(kind, "rect") == 0) {
                if (sx >= p0 && sx < p1) {
                    for (int px = 460; px < 560; px++) {
                        int sh = 6 - 2 * (px % 4);
                        bytes[px / 4] |= (uint8_t)(code << sh);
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
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { perror("GETRESOURCES1"); return -1; }
    uint32_t conns[16] = { 0 }, crtcs[16] = { 0 }, fbs[16] = { 0 }, encs0[16] = { 0 };
    res.connector_id_ptr = (uint64_t)conns; res.crtc_id_ptr = (uint64_t)crtcs;
    res.fb_id_ptr = (uint64_t)fbs; res.encoder_id_ptr = (uint64_t)encs0;
    res.count_connectors = 16; res.count_crtcs = 16;
    res.count_fbs = 16; res.count_encoders = 16;
    if (ioctl(fd, DRM_IOCTL_MODE_GETRESOURCES, &res) < 0) { perror("GETRESOURCES2"); return -1; }
    if (res.count_connectors < 1 || res.count_crtcs < 1) {
        fprintf(stderr, "DRM counts: conn=%u crtc=%u\n", res.count_connectors, res.count_crtcs);
        return -1;
    }
    *crtc_id = crtcs[0];
    *conn_id = conns[0];
    struct drm_mode_get_connector c = { .connector_id = *conn_id };
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) { perror("GETCONNECTOR1"); return -1; }
    struct drm_mode_modeinfo modes[8] = { 0 };
    uint32_t props[32] = { 0 }; uint64_t pvals[32] = { 0 }; uint32_t encs[8] = { 0 };
    c.modes_ptr = (uint64_t)modes; c.count_modes = c.count_modes < 8 ? c.count_modes : 8;
    c.props_ptr = (uint64_t)props; c.prop_values_ptr = (uint64_t)pvals;
    c.count_props = c.count_props < 32 ? c.count_props : 32;
    c.encoders_ptr = (uint64_t)encs; c.count_encoders = c.count_encoders < 8 ? c.count_encoders : 8;
    if (ioctl(fd, DRM_IOCTL_MODE_GETCONNECTOR, &c) < 0) { perror("GETCONNECTOR2"); return -1; }
    if (c.count_modes < 1) { fprintf(stderr, "DRM count_modes=0\n"); return -1; }
    *mode = modes[0];
    return 0;
}

static int drive_buf(int drm_fd, uint32_t crtc_id, uint32_t fb_id, uint32_t idle_id, int frames) {
    for (int i = 0; i < frames; i++)
        if (flip_and_wait(drm_fd, crtc_id, fb_id) < 0) return -1;
    if (flip_and_wait(drm_fd, crtc_id, idle_id) < 0) return -1;
    if (flip_and_wait(drm_fd, crtc_id, idle_id) < 0) return -1;
    return 0;
}

int main(int argc, char **argv) {
    if (argc < 2) {
        fprintf(stderr, "Usage: %s --live|--zero|--geom|--erase|--partial [frames] | --hold [ms]\n", argv[0]);
        return 1;
    }
    const char *cmd = argv[1];
    int arg = (argc > 2) ? atoi(argv[2]) : 15;

    atexit(shutdown_all);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    g_tps_fd = open("/dev/tps6518x", O_RDWR | O_CLOEXEC);
    if (g_tps_fd < 0) { perror("open /dev/tps6518x"); return 1; }

    if (strcmp(cmd, "--hold") == 0) {
        int ms = (arg > 0 && arg <= 10000) ? arg : 6000;
        if (tps_set(1) < 0) { perror("tps6518x ON"); return 1; }
        printf("HV ON (holding %d ms, pid=%d)\n", ms, (int)getpid());
        fflush(stdout);
        usleep((useconds_t)ms * 1000U);
        char st[256] = { 0 };
        lseek(g_tps_fd, 0, SEEK_SET);
        ssize_t n = read(g_tps_fd, st, sizeof(st) - 1);
        if (n > 0) printf("After hold: %s", st);
        g_tps_active = 0; /* driver may already have forced shutoff on timeout */
        return 0;
    }

    int frames = (arg >= 1 && arg <= 250) ? arg : 15;

    write_blank("0\n");
    usleep(600000); /* generous margin after MXO4300 wake + post-enable DSI0 resync */

    int drm_fd = open("/dev/dri/card0", O_RDWR | O_CLOEXEC);
    if (drm_fd < 0) { perror("open /dev/dri/card0"); return 1; }
    uint32_t conn_id = 0, crtc_id = 0;
    struct drm_mode_modeinfo mode = { 0 };
    if (find_drm_display(drm_fd, &conn_id, &crtc_id, &mode) < 0) {
        fprintf(stderr, "DRM find failed\n"); return 1;
    }

    struct dumb_buf b_idle = { 0 }, b_act = { 0 }, b_act2 = { 0 };
    if (create_dumb(drm_fd, 301, 769, &b_idle) < 0 ||
        create_dumb(drm_fd, 301, 769, &b_act) < 0 ||
        create_dumb(drm_fd, 301, 769, &b_act2) < 0) return 1;

    fill_frame(&b_idle, "zero", 0, 0, 0);
    struct drm_mode_crtc scrtc = {
        .crtc_id = crtc_id, .fb_id = b_idle.fb_id, .mode = mode,
        .mode_valid = 1, .set_connectors_ptr = (uint64_t)&conn_id, .count_connectors = 1,
    };
    if (ioctl(drm_fd, DRM_IOCTL_MODE_SETCRTC, &scrtc) < 0) { perror("SETCRTC"); return 1; }
    printf("DRM ABGR8888 /dev/tps6518x: %ux%u@%uHz clk=%u frames=%d cmd=%s\n",
           mode.hdisplay, mode.vdisplay, mode.vrefresh, mode.clock, frames, cmd);

    if (strcmp(cmd, "--zero") == 0) {
        if (tps_set(1) < 0) { perror("tps ON"); return 1; }
        for (int i = 0; i < frames; i++)
            if (flip_and_wait(drm_fd, crtc_id, b_idle.fb_id) < 0) return 1;
        tps_set(0);
    } else if (strcmp(cmd, "--live") == 0) {
        fill_frame(&b_act, "solid", 1, 0, 0);
        fill_frame(&b_act2, "solid", 2, 0, 0);
        if (tps_set(1) < 0) { perror("tps ON"); return 1; }
        if (drive_buf(drm_fd, crtc_id, b_act.fb_id, b_idle.fb_id, frames) < 0) return 1;
        tps_set(0);
        printf("HV-off pause 1200 ms (solid black should be latched)...\n");
        fflush(stdout);
        usleep(1200000);
        if (tps_set(1) < 0) { perror("tps ON 2"); return 1; }
        if (drive_buf(drm_fd, crtc_id, b_act2.fb_id, b_idle.fb_id, frames) < 0) return 1;
        tps_set(0);
    } else if (strcmp(cmd, "--geom") == 0 || strcmp(cmd, "--erase") == 0) {
        if (strcmp(cmd, "--geom") == 0) {
            /* Clear previous image to clean white first so geometry is unmistakable */
            fill_frame(&b_act2, "solid", 2, 0, 0);
            if (tps_set(1) < 0) { perror("tps ON clear"); return 1; }
            if (drive_buf(drm_fd, crtc_id, b_act2.fb_id, b_idle.fb_id, frames) < 0) return 1;
            tps_set(0);
            usleep(250000);
        }
        fill_frame(&b_act, "geom", strcmp(cmd, "--geom") == 0 ? 1 : 2, 0, 0);
        if (tps_set(1) < 0) { perror("tps ON"); return 1; }
        if (drive_buf(drm_fd, crtc_id, b_act.fb_id, b_idle.fb_id, frames) < 0) return 1;
        tps_set(0);
    } else if (strcmp(cmd, "--partial") == 0) {
        /* Clean white clear then 3 progressive 1-bit partial bar steps without full flash */
        fill_frame(&b_act, "solid", 2, 0, 0);
        if (tps_set(1) < 0) { perror("tps ON"); return 1; }
        if (drive_buf(drm_fd, crtc_id, b_act.fb_id, b_idle.fb_id, frames) < 0) return 1;
        tps_set(0);
        usleep(200000);
        for (int step = 0; step < 3; step++) {
            int s0 = 100 + step * 180, s1 = s0 + 160;
            fill_frame(&b_act2, "rect", 1, s0, s1);
            if (tps_set(1) < 0) { perror("tps ON rect"); return 1; }
            if (drive_buf(drm_fd, crtc_id, b_act2.fb_id, b_idle.fb_id, frames) < 0) return 1;
            tps_set(0);
            usleep(400000);
            fill_frame(&b_act2, "rect", 2, s0, s1);
            if (tps_set(1) < 0) { perror("tps ON erase"); return 1; }
            if (drive_buf(drm_fd, crtc_id, b_act2.fb_id, b_idle.fb_id, frames) < 0) return 1;
            tps_set(0);
            usleep(200000);
        }
    } else {
        fprintf(stderr, "Unknown mode: %s\n", cmd);
        return 1;
    }

    destroy_dumb(drm_fd, &b_act2);
    destroy_dumb(drm_fd, &b_act);
    destroy_dumb(drm_fd, &b_idle);
    close(drm_fd);
    printf("Done (rc=0)\n");
    return 0;
}
