/*
 * Live-stats E-Ink dashboard card for Onyx Boox C69HD (ED060XH7 + MXO4300).
 *
 * Uses ONLY the crash-safe kernel HV guard (/dev/tps6518x) — zero direct
 * userspace I2C or GPIO HV access. Safe under SIGKILL, crash, or hang.
 *
 * Wakes MXO4300/DSI0 (fb0/blank=0), renders a minimalist Swiss-grid card via
 * double-buffered vblank-synced DRM ABGR8888 page flips, shuts HV off via
 * /dev/tps6518x, and returns display + FPGA to 0 mW idle sleep (fb0/blank=4).
 *
 * Usage:
 *   eink_dashboard          (full anti-ghosting clear + live stats card)
 *   eink_dashboard --fast   (skip clear flash; draw card directly)
 */

#include <arpa/inet.h>
#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>
#include <errno.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <netinet/in.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/statvfs.h>
#include <sys/utsname.h>
#include <time.h>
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

static int g_tps_fd = -1;
static volatile sig_atomic_t g_stop_sig = 0;
static void on_sig(int s) { g_stop_sig = s; }

static void blank_set(const char *val) {
    int fd = open("/sys/class/graphics/fb0/blank", O_WRONLY);
    if (fd >= 0) {
        (void)write(fd, val, strlen(val));
        close(fd);
    }
}

static int tps_set(int on) {
    if (g_tps_fd < 0) return -1;
    const char *s = on ? "1" : "0";
    return write(g_tps_fd, s, 1) == 1 ? 0 : -1;
}

static void cleanup_all(void) {
    if (g_tps_fd >= 0) {
        (void)write(g_tps_fd, "0", 1);
        close(g_tps_fd);
        g_tps_fd = -1;
    }
    blank_set("4");
}

static inline uint32_t abgr_word(uint32_t v) {
    uint32_t b0 = v & 0xff, b1 = (v >> 8) & 0xff, b2 = (v >> 16) & 0xff;
    return 0xff000000U | (b2 << 16) | (b0 << 8) | b1;
}

static int create_dumb(int fd, uint32_t w, uint32_t h, struct dumb_buf *b) {
    struct drm_mode_create_dumb cd = { .width = w, .height = h, .bpp = 32 };
    if (ioctl(fd, DRM_IOCTL_MODE_CREATE_DUMB, &cd) < 0) return -1;
    b->handle = cd.handle; b->pitch = cd.pitch; b->size = (uint32_t)cd.size;
    struct drm_mode_fb_cmd2 fb = {
        .width = w, .height = h, .pixel_format = DRM_FORMAT_ABGR8888,
        .handles = { b->handle }, .pitches = { b->pitch },
    };
    if (ioctl(fd, DRM_IOCTL_MODE_ADDFB2, &fb) < 0) return -1;
    b->fb_id = fb.fb_id;
    struct drm_mode_map_dumb md = { .handle = b->handle };
    if (ioctl(fd, DRM_IOCTL_MODE_MAP_DUMB, &md) < 0) return -1;
    b->map = mmap(NULL, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, md.offset);
    return b->map == MAP_FAILED ? -1 : 0;
}

static void destroy_dumb(int fd, struct dumb_buf *b) {
    if (b->map && b->map != MAP_FAILED) munmap(b->map, b->size);
    if (b->fb_id) ioctl(fd, DRM_IOCTL_MODE_RMFB, &b->fb_id);
    if (b->handle) {
        struct drm_mode_destroy_dumb dd = { .handle = b->handle };
        ioctl(fd, DRM_IOCTL_MODE_DESTROY_DUMB, &dd);
    }
}

static int flip_and_wait(int fd, uint32_t crtc_id, uint32_t fb_id) {
    struct drm_mode_crtc_page_flip pf = {
        .fb_id = fb_id, .crtc_id = crtc_id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT, .user_data = 1,
    };
    if (ioctl(fd, DRM_IOCTL_MODE_PAGE_FLIP, &pf) < 0) return -1;
    struct pollfd pfd = { .fd = fd, .events = POLLIN };
    while (!g_stop_sig) {
        int r = poll(&pfd, 1, 600);
        if (r < 0) { if (errno == EINTR) continue; return -1; }
        if (r == 0) return -1;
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
                        uint32_t code = n ? 1U : 2U;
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
    if (tps_set(1) < 0) { perror("tps6518x ON"); return -1; }
    for (int i = 0; i < frames; i++)
        if (flip_and_wait(drm_fd, crtc_id, b_act->fb_id) < 0) { tps_set(0); return -1; }
    (void)flip_and_wait(drm_fd, crtc_id, b_idle->fb_id);
    (void)flip_and_wait(drm_fd, crtc_id, b_idle->fb_id);
    tps_set(0);
    return 0;
}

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
    case 'J': { static const uint8_t g[5]={0x20,0x40,0x41,0x3f,0x01}; return g; }
    case 'K': { static const uint8_t g[5]={0x7f,0x08,0x14,0x22,0x41}; return g; }
    case 'L': { static const uint8_t g[5]={0x7f,0x40,0x40,0x40,0x40}; return g; }
    case 'M': { static const uint8_t g[5]={0x7f,0x02,0x0c,0x02,0x7f}; return g; }
    case 'N': { static const uint8_t g[5]={0x7f,0x04,0x08,0x10,0x7f}; return g; }
    case 'O': { static const uint8_t g[5]={0x3e,0x41,0x41,0x41,0x3e}; return g; }
    case 'P': { static const uint8_t g[5]={0x7f,0x09,0x09,0x09,0x06}; return g; }
    case 'Q': { static const uint8_t g[5]={0x3e,0x41,0x51,0x21,0x5e}; return g; }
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
    case '+': { static const uint8_t g[5]={0x08,0x08,0x3e,0x08,0x08}; return g; }
    case '=': { static const uint8_t g[5]={0x14,0x14,0x14,0x14,0x14}; return g; }
    case '_': { static const uint8_t g[5]={0x40,0x40,0x40,0x40,0x40}; return g; }
    case '/': { static const uint8_t g[5]={0x20,0x10,0x08,0x04,0x02}; return g; }
    case '(': { static const uint8_t g[5]={0x00,0x1c,0x22,0x41,0x00}; return g; }
    case ')': { static const uint8_t g[5]={0x00,0x41,0x22,0x1c,0x00}; return g; }
    case ',': { static const uint8_t g[5]={0x00,0x80,0x60,0x00,0x00}; return g; }
    case '%': { static const uint8_t g[5]={0x23,0x13,0x08,0x64,0x62}; return g; }
    case '!': { static const uint8_t g[5]={0x00,0x00,0x5f,0x00,0x00}; return g; }
    default: return sp;
    }
}

static inline void set_px(uint8_t *fb, int x, int y, uint8_t v) {
    if (x >= 0 && x < W && y >= 0 && y < H) fb[y * W + x] = v;
}
static void fill_rect(uint8_t *fb, int x, int y, int w, int h, uint8_t v) {
    for (int j = y; j < y + h; j++)
        for (int i = x; i < x + w; i++) set_px(fb, i, j, v);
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
static void draw_row(uint8_t *fb, int y, const char *lbl, const char *val) {
    draw_text(fb, 56, y, lbl, 3, 1);
    int vlen = (int)strlen(val);
    int vx = (W - 56) - vlen * 18;
    if (vx < 240) vx = 240;
    draw_text(fb, vx, y, val, 3, 1);
    fill_rect(fb, 56, y + 30, W - 112, 1, 1);
}

static int read_str(const char *path, char *buf, size_t sz) {
    FILE *f = fopen(path, "r");
    if (!f) { buf[0] = '\0'; return -1; }
    if (!fgets(buf, (int)sz, f)) buf[0] = '\0';
    fclose(f);
    buf[strcspn(buf, "\r\n")] = '\0';
    return 0;
}

static int read_int(const char *path, int *out) {
    char b[64];
    if (read_str(path, b, sizeof(b)) < 0 || !b[0]) return -1;
    *out = atoi(b);
    return 0;
}

static void get_if_ip(const char *ifname, char *out, size_t sz) {
    struct ifaddrs *ifaddr = NULL;
    strcpy(out, "DOWN");
    if (getifaddrs(&ifaddr) != 0) return;
    for (struct ifaddrs *ifa = ifaddr; ifa; ifa = ifa->ifa_next) {
        if (!ifa->ifa_addr || ifa->ifa_addr->sa_family != AF_INET) continue;
        if (strcmp(ifa->ifa_name, ifname) == 0) {
            struct sockaddr_in *sa = (struct sockaddr_in *)ifa->ifa_addr;
            inet_ntop(AF_INET, &sa->sin_addr, out, sz);
            break;
        }
    }
    freeifaddrs(ifaddr);
}

static void get_cmd_line(const char *cmd, char *out, size_t sz) {
    FILE *f = popen(cmd, "r");
    if (!f) { out[0] = '\0'; return; }
    out[0] = '\0';
    if (fgets(out, (int)sz, f)) out[strcspn(out, "\r\n")] = '\0';
    pclose(f);
}

static void render_dashboard(uint8_t *fb) {
    char line[128], tmp[128];
    memset(fb, 0, W * H);

    /* Outer hairline frame */
    draw_rect(fb, 18, 18, W - 36, H - 36, 3, 1);

    /* Header block */
    time_t now = time(NULL);
    struct tm *tm = gmtime(&now);
    char ts[32];
    if (tm && tm->tm_year >= 120)
        strftime(ts, sizeof(ts), "%Y-%m-%d %H:%M UTC", tm);
    else
        strcpy(ts, "SYNCING NTP");

    draw_text(fb, 46, 40, "MAINLINE LINUX DASHBOARD", 2, 1);
    draw_text(fb, W - 46 - (int)strlen(ts) * 12, 40, ts, 2, 1);

    fill_rect(fb, 42, 66, W - 84, 114, 1);
    draw_text(fb, 66, 86, "ONYX C69HD", 8, 0);
    char os_ver[32] = "3.25.1";
    FILE *f = fopen("/etc/os-release", "r");
    if (f) {
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "VERSION_ID=", 11) == 0) {
                strncpy(os_ver, line + 11, sizeof(os_ver) - 1);
                os_ver[strcspn(os_ver, "\"\r\n")] = '\0';
            }
        }
        fclose(f);
    }
    struct utsname u = { 0 };
    uname(&u);
    snprintf(tmp, sizeof(tmp), "ALPINE %s / %s", os_ver, u.release);
    draw_text(fb, 68, 150, tmp, 2, 0);

    /* 01 SYSTEM */
    draw_text(fb, 42, 204, "01 SYSTEM", 2, 1);
    fill_rect(fb, 42, 224, W - 84, 2, 1);

    double up_s = 0;
    if ((f = fopen("/proc/uptime", "r"))) {
        (void)fscanf(f, "%lf", &up_s);
        fclose(f);
    }
    long up = (long)up_s;
    long d = up / 86400, h = (up % 86400) / 3600, m = (up % 3600) / 60;
    if (d > 0) snprintf(tmp, sizeof(tmp), "%ldD %ldH %ldM", d, h, m);
    else snprintf(tmp, sizeof(tmp), "%ldH %ldM %ldS", h, m, up % 60);
    draw_row(fb, 240, "UPTIME", tmp);

    long mem_tot = 0, mem_avail = 0;
    if ((f = fopen("/proc/meminfo", "r"))) {
        while (fgets(line, sizeof(line), f)) {
            if (strncmp(line, "MemTotal:", 9) == 0) mem_tot = atol(line + 9) / 1024;
            if (strncmp(line, "MemAvailable:", 13) == 0) mem_avail = atol(line + 13) / 1024;
        }
        fclose(f);
    }
    snprintf(tmp, sizeof(tmp), "%ld / %ld MIB", mem_tot - mem_avail, mem_tot);
    draw_row(fb, 286, "MEMORY", tmp);

    struct statvfs sv = { 0 };
    if (statvfs("/", &sv) == 0) {
        double tot_g = (double)sv.f_blocks * sv.f_frsize / (1024.0 * 1024.0 * 1024.0);
        double used_m = (double)(sv.f_blocks - sv.f_bfree) * sv.f_frsize / (1024.0 * 1024.0);
        snprintf(tmp, sizeof(tmp), "%.0fM / %.1fG", used_m, tot_g);
    } else strcpy(tmp, "N/A");
    draw_row(fb, 332, "EMMC ROOT", tmp);

    char slot_ok[64] = "UNKNOWN";
    get_cmd_line("qbootctl -n a 2>/dev/null", line, sizeof(line));
    if (strstr(line, "not marked")) strcpy(slot_ok, "A (UNMARKED)");
    else if (strstr(line, "marked successful")) strcpy(slot_ok, "A (SUCCESS)");
    draw_row(fb, 378, "BOOT SLOT", slot_ok);

    /* 02 WIRELESS */
    draw_text(fb, 42, 434, "02 WIRELESS", 2, 1);
    fill_rect(fb, 42, 454, W - 84, 2, 1);

    char ip[32];
    get_if_ip("wlan0", ip, sizeof(ip));
    draw_row(fb, 470, "WLAN0 IP", ip);

    char freq[32] = "?", dbm[32] = "?", rate[32] = "?";
    FILE *wf = popen("iw dev wlan0 link 2>/dev/null", "r");
    if (wf) {
        while (fgets(line, sizeof(line), wf)) {
            char *p;
            if ((p = strstr(line, "freq:"))) {
                int fmhz = atoi(p + 5);
                snprintf(freq, sizeof(freq), fmhz >= 5000 ? "5GHZ" : "2.4GHZ");
            }
            if ((p = strstr(line, "signal:"))) snprintf(dbm, sizeof(dbm), "%d DBM", atoi(p + 7));
            if ((p = strstr(line, "rx bitrate:"))) snprintf(rate, sizeof(rate), "%d MBIT", atoi(p + 11));
        }
        pclose(wf);
    }
    snprintf(tmp, sizeof(tmp), "%s %s", freq, rate);
    draw_row(fb, 516, "LINK RATE", tmp);
    draw_row(fb, 562, "SIGNAL", dbm);

    get_cmd_line("iw dev wlan0 get power_save 2>/dev/null", line, sizeof(line));
    draw_row(fb, 608, "POWER SAVE", strstr(line, "on") ? "ON" : "OFF");

    /* 03 POWER & THERMAL */
    draw_text(fb, 42, 664, "03 POWER + THERMAL", 2, 1);
    fill_rect(fb, 42, 684, W - 84, 2, 1);

    int vbat = 0, vph = 0, vbus = 0, chg_t = 0, die_t = 0, online = 0, chg_en = 0;
    (void)read_int("/sys/class/power_supply/onyx-c69-charger/voltage_now", &vbat);
    (void)read_int("/sys/class/power_supply/onyx-c69-charger/online", &online);
    (void)read_int("/sys/class/power_supply/onyx-c69-charger/charging_enabled", &chg_en);
    (void)read_int("/sys/bus/iio/devices/iio:device0/in_voltage_vph_pwr_input", &vph);
    (void)read_int("/sys/bus/iio/devices/iio:device0/in_voltage_usb_in_v_div_16_input", &vbus);
    (void)read_int("/sys/bus/iio/devices/iio:device0/in_temp_chg_temp_input", &chg_t);
    (void)read_int("/sys/bus/iio/devices/iio:device0/in_temp_die_temp_input", &die_t);

    snprintf(tmp, sizeof(tmp), "%.3f V", vbat / 1e6);
    draw_row(fb, 700, "BATTERY", tmp);

    const char *mode_s = online ? (chg_en ? "CHARGING" : "WALL HOLD") : "BATTERY";
    draw_row(fb, 746, "PMIC MODE", mode_s);

    if (online && chg_t < 150000) snprintf(tmp, sizeof(tmp), "%.1f C", chg_t / 1000.0);
    else strcpy(tmp, "OFFLINE");
    draw_row(fb, 792, "CHG TEMP", tmp);

    snprintf(tmp, sizeof(tmp), "%.1f C", die_t / 1000.0);
    draw_row(fb, 838, "DIE TEMP", tmp);

    /* Battery bar (3.50V .. 4.20V) with 3.95V hold marker */
    int bx = 56, by = 894, bw = W - 112, bh = 38;
    draw_rect(fb, bx, by, bw, bh, 3, 1);
    int fill = ((vbat - 3500000) * (bw - 12)) / 700000;
    if (fill < 0) fill = 0;
    if (fill > bw - 12) fill = bw - 12;
    if (fill > 0) fill_rect(fb, bx + 6, by + 6, fill, bh - 12, 1);
    int tick_x = bx + 6 + ((3950000 - 3500000) * (bw - 12)) / 700000;
    fill_rect(fb, tick_x, by - 6, 3, bh + 12, 1);
    draw_text(fb, bx, by + 44, "3.50V", 2, 1);
    draw_text(fb, tick_x - 30, by + 44, "3.95V", 2, 1);
    draw_text(fb, bx + bw - 60, by + 44, "4.20V", 2, 1);

    /* Footer */
    fill_rect(fb, 42, 962, W - 84, 2, 1);
    draw_text(fb, 46, 974, "TPS6518X HV GUARD ACTIVE", 2, 1);
    draw_text(fb, W - 46 - 9 * 12, 974, "0MW SLEEP", 2, 1);
}

int main(int argc, char **argv) {
    int fast = (argc > 1 && strcmp(argv[1], "--fast") == 0);
    int frames = 12;

    atexit(cleanup_all);
    signal(SIGINT, on_sig);
    signal(SIGTERM, on_sig);

    /* Wake MXO4300 + l18 + l5 + DSI0 and let post-enable resync complete */
    blank_set("0");
    usleep(350000);

    g_tps_fd = open("/dev/tps6518x", O_RDWR | O_CLOEXEC);
    if (g_tps_fd < 0) {
        perror("open /dev/tps6518x");
        return 1;
    }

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

    uint8_t *old_px = calloc(W * H, 1);
    uint8_t *new_px = calloc(W * H, 1);
    if (!old_px || !new_px) return 1;

    if (!fast) {
        encode_diff(&b_act, old_px, new_px, 1);
        if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, 14) < 0) return 1;
        usleep(100000);
        encode_diff(&b_act, old_px, new_px, 2);
        if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, 14) < 0) return 1;
    }

    render_dashboard(new_px);
    encode_diff(&b_act, old_px, new_px, 0);
    if (drive_buf(drm_fd, crtc_id, &b_act, &b_idle, frames) < 0) return 1;

    free(old_px); free(new_px);
    destroy_dumb(drm_fd, &b_act); destroy_dumb(drm_fd, &b_idle);
    close(drm_fd);
    /* cleanup_all() guarantees /dev/tps6518x=0, close, and fb0/blank=4 */
    printf("Dashboard rendered cleanly (HV OFF, display sleeping)\n");
    return 0;
}
