/*
 * 実機の描画先：DRM / KMS のページフリップ（display_drm.h）。
 *
 * LVGL には、変わったところだけを小さなバッファに描かせる（PARTIAL。フレームバッファのときと同じ）。
 * 描けた帯は、パネルの向きに回して shadow（ふつうのメモリにある 1 画面）に入れる。1 回の描き直しの最後に、
 * 変わったところを shadow から「表示していないほうのバッファ」へ写し、垂直帰線で入れ替える。
 * バッファは 2 枚あるので、変わったところは 2 枚それぞれについて覚えておく（1 枚に写しても、もう 1 枚は古い）。
 *
 * libdrm は使わず、カーネルの ioctl を直接呼ぶ（ヘッダは linux-libc-dev の <drm/...>。足すパッケージはない）。
 */
#include "display_drm.h"

#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <unistd.h>

#include <drm/drm.h>
#include <drm/drm_fourcc.h>
#include <drm/drm_mode.h>

#define PX         4            /* XRGB8888 */
#define DRAW_LINES 120          /* LVGL が 1 回に描く帯（パネルの向きで数えた行数。lv_conf.h の fbdev と同じ） */
#define MAX_RECTS  32
#define FLIP_WAIT_MS 100        /* 入れ替えの知らせを待つ上限（60 Hz なら 17 ms 以内に来る） */

typedef struct {
    lv_area_t r[MAX_RECTS];
    int n;
} rects_t;

typedef struct {
    uint32_t fb_id;
    uint8_t *map;
    size_t size;
    rects_t stale;              /* shadow から写し直すところ */
} buffer_t;

static int fd = -1;
static uint32_t conn_id, crtc_id, dpms_prop;
static struct drm_mode_modeinfo mode;
static uint32_t width, height, pitch;
static buffer_t buf[2];
static int front;               /* いま表示している（入れ替えを頼んだ）ほう */
static uint8_t *shadow;         /* パネルの向きの 1 画面（pitch × height） */
static uint8_t *draw_mem;
static bool flip_pending;
static bool powered = true;

static int xioctl(unsigned long req, void *arg)
{
    int r;
    do
        r = ioctl(fd, req, arg);
    while (r == -1 && (errno == EINTR || errno == EAGAIN));
    return r;
}

/* ---- 変わったところの覚え ---- */

static void rects_add(rects_t *s, const lv_area_t *a)
{
    if (s->n < MAX_RECTS) {
        s->r[s->n++] = *a;
        return;
    }
    /* あふれたら、全部を囲む 1 つにまとめる */
    lv_area_t all = *a;
    for (int i = 0; i < s->n; i++) {
        if (s->r[i].x1 < all.x1) all.x1 = s->r[i].x1;
        if (s->r[i].y1 < all.y1) all.y1 = s->r[i].y1;
        if (s->r[i].x2 > all.x2) all.x2 = s->r[i].x2;
        if (s->r[i].y2 > all.y2) all.y2 = s->r[i].y2;
    }
    s->r[0] = all;
    s->n = 1;
}

static void copy_stale(buffer_t *b)
{
    for (int i = 0; i < b->stale.n; i++) {
        const lv_area_t *a = &b->stale.r[i];
        size_t off = (size_t)a->y1 * pitch + (size_t)a->x1 * PX;
        size_t len = (size_t)(a->x2 - a->x1 + 1) * PX;
        for (int32_t y = a->y1; y <= a->y2; y++, off += pitch)
            memcpy(b->map + off, shadow + off, len);
    }
    b->stale.n = 0;
}

/* ---- 入れ替え ---- */

/* 前に頼んだ入れ替えが済むのを待つ（済むまでは、表示していないはずのバッファがまだ映っている） */
static void wait_flip(void)
{
    while (flip_pending) {
        struct pollfd p = { .fd = fd, .events = POLLIN };
        int r = poll(&p, 1, FLIP_WAIT_MS);
        if (r < 0 && errno == EINTR)
            continue;
        if (r <= 0) {
            flip_pending = false;       /* 知らせが来ない：待つのをやめる（固まらないように） */
            break;
        }
        char ev[256];
        ssize_t n = read(fd, ev, sizeof ev);
        for (ssize_t i = 0; i + (ssize_t)sizeof(struct drm_event) <= n;) {
            struct drm_event e;
            memcpy(&e, ev + i, sizeof e);
            if (e.type == DRM_EVENT_FLIP_COMPLETE)
                flip_pending = false;
            if (e.length < sizeof e)
                break;
            i += e.length;
        }
        if (n <= 0)
            flip_pending = false;
    }
}

static void present(void)
{
    if (fd < 0 || !powered)
        return;         /* 消している間は覚えておくだけ。戻すときにまとめて出す */
    wait_flip();
    buffer_t *back = &buf[1 - front];
    copy_stale(back);
    struct drm_mode_crtc_page_flip f = {
        .crtc_id = crtc_id,
        .fb_id = back->fb_id,
        .flags = DRM_MODE_PAGE_FLIP_EVENT,
    };
    if (xioctl(DRM_IOCTL_MODE_PAGE_FLIP, &f) != 0) {
        /* 入れ替えられなかった：表示はそのまま。次の描き直しで、同じバッファにもう一度頼む */
        static int warned;
        if (!warned++)
            fprintf(stderr, "drm: page flip failed: %s\n", strerror(errno));
        return;
    }
    flip_pending = true;
    front = 1 - front;
}

static void flush_cb(lv_display_t *disp, const lv_area_t *area, uint8_t *px)
{
    if (fd >= 0) {
        const lv_color_format_t cf = lv_display_get_color_format(disp);
        const lv_display_rotation_t rot = lv_display_get_rotation(disp);
        int32_t src_w = lv_area_get_width(area), src_h = lv_area_get_height(area);
        uint32_t src_stride = lv_draw_buf_width_to_stride((uint32_t)src_w, cf);
        lv_area_t a = *area;
        if (rot != LV_DISPLAY_ROTATION_0)
            lv_display_rotate_area(disp, &a);
        if (a.x1 >= 0 && a.y1 >= 0 && a.x2 < (int32_t)width && a.y2 < (int32_t)height) {
            uint8_t *dst = shadow + (size_t)a.y1 * pitch + (size_t)a.x1 * PX;
            if (rot == LV_DISPLAY_ROTATION_0) {
                for (int32_t y = 0; y < src_h; y++)
                    memcpy(dst + (size_t)y * pitch, px + (size_t)y * src_stride, (size_t)src_w * PX);
            } else {
                lv_draw_rotate(px, dst, src_w, src_h, (int32_t)src_stride, (int32_t)pitch, rot, cf);
            }
            rects_add(&buf[0].stale, &a);
            rects_add(&buf[1].stale, &a);
        }
        if (lv_display_flush_is_last(disp))
            present();
    }
    lv_display_flush_ready(disp);
}

/* ---- 準備 ---- */

/* つながっている出力を 1 つ選び、conn_id / crtc_id / mode / dpms_prop を決める。DSI のパネルを先に探す */
static bool pick_output(void)
{
    struct drm_mode_card_res res;
    memset(&res, 0, sizeof res);
    if (xioctl(DRM_IOCTL_MODE_GETRESOURCES, &res) != 0 || res.count_connectors == 0 || res.count_crtcs == 0)
        return false;   /* 画面の出口がないカード（4B の v3d など） */
    uint32_t n_conn = res.count_connectors, n_crtc = res.count_crtcs;
    uint32_t *conns = calloc(n_conn, sizeof *conns), *crtcs = calloc(n_crtc, sizeof *crtcs);
    bool found = false;
    if (!conns || !crtcs)
        goto out;
    memset(&res, 0, sizeof res);
    res.connector_id_ptr = (uintptr_t)conns;
    res.count_connectors = n_conn;
    res.crtc_id_ptr = (uintptr_t)crtcs;
    res.count_crtcs = n_crtc;
    if (xioctl(DRM_IOCTL_MODE_GETRESOURCES, &res) != 0 || res.count_connectors > n_conn || res.count_crtcs > n_crtc)
        goto out;

    for (int pass = 0; pass < 2 && !found; pass++) {
        for (uint32_t i = 0; i < n_conn && !found; i++) {
            /* 1 回目で数を聞き、2 回目で中身をもらう（カーネルは、入りきるときだけ写す） */
            struct drm_mode_get_connector c;
            memset(&c, 0, sizeof c);
            c.connector_id = conns[i];
            if (xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &c) != 0)
                continue;
            if (c.connection != 1 /* つながっている */ || c.count_modes == 0 || c.count_encoders == 0)
                continue;
            if (pass == 0 && c.connector_type != DRM_MODE_CONNECTOR_DSI)
                continue;
            uint32_t n_modes = c.count_modes, n_encs = c.count_encoders, n_props = c.count_props;
            struct drm_mode_modeinfo *modes = calloc(n_modes, sizeof *modes);
            uint32_t *encs = calloc(n_encs, sizeof *encs);
            uint32_t *props = calloc(n_props ? n_props : 1, sizeof *props);
            uint64_t *vals = calloc(n_props ? n_props : 1, sizeof *vals);
            if (modes && encs && props && vals) {
                memset(&c, 0, sizeof c);
                c.connector_id = conns[i];
                c.modes_ptr = (uintptr_t)modes;
                c.count_modes = n_modes;
                c.encoders_ptr = (uintptr_t)encs;
                c.count_encoders = n_encs;
                c.props_ptr = (uintptr_t)props;
                c.prop_values_ptr = (uintptr_t)vals;
                c.count_props = n_props;
                if (xioctl(DRM_IOCTL_MODE_GETCONNECTOR, &c) == 0 && c.count_modes == n_modes
                    && c.count_encoders == n_encs && c.count_props <= n_props) {
                    /* CRTC：いま使っているエンコーダのもの。なければ、使えるものの最初 */
                    struct drm_mode_get_encoder e;
                    memset(&e, 0, sizeof e);
                    e.encoder_id = c.encoder_id ? c.encoder_id : encs[0];
                    uint32_t crtc = 0;
                    if (xioctl(DRM_IOCTL_MODE_GETENCODER, &e) == 0) {
                        crtc = e.crtc_id;
                        for (uint32_t k = 0; !crtc && k < n_crtc && k < 32; k++)
                            if (e.possible_crtcs & (1u << k))
                                crtc = crtcs[k];
                    }
                    if (crtc) {
                        /* 解像度：いまの表示（コンソールが決めたもの。cmdline.txt の video= が効く）のまま。
                         * 表示が止まっていれば、パネルの勧めるもの */
                        struct drm_mode_crtc cr;
                        memset(&cr, 0, sizeof cr);
                        cr.crtc_id = crtc;
                        if (xioctl(DRM_IOCTL_MODE_GETCRTC, &cr) == 0 && cr.mode_valid) {
                            mode = cr.mode;
                        } else {
                            mode = modes[0];
                            for (uint32_t k = 0; k < n_modes; k++)
                                if (modes[k].type & DRM_MODE_TYPE_PREFERRED) {
                                    mode = modes[k];
                                    break;
                                }
                        }
                        dpms_prop = 0;
                        for (uint32_t k = 0; k < c.count_props; k++) {
                            struct drm_mode_get_property p;
                            memset(&p, 0, sizeof p);
                            p.prop_id = props[k];
                            if (xioctl(DRM_IOCTL_MODE_GETPROPERTY, &p) == 0 && strcmp(p.name, "DPMS") == 0)
                                dpms_prop = props[k];
                        }
                        conn_id = conns[i];
                        crtc_id = crtc;
                        found = true;
                    }
                }
            }
            free(modes);
            free(encs);
            free(props);
            free(vals);
        }
    }
out:
    free(conns);
    free(crtcs);
    return found;
}

static bool make_buffer(buffer_t *b)
{
    struct drm_mode_create_dumb c;
    memset(&c, 0, sizeof c);
    c.width = width;
    c.height = height;
    c.bpp = 8 * PX;
    if (xioctl(DRM_IOCTL_MODE_CREATE_DUMB, &c) != 0)
        return false;
    pitch = c.pitch;

    struct drm_mode_fb_cmd2 f;
    memset(&f, 0, sizeof f);
    f.width = width;
    f.height = height;
    f.pixel_format = DRM_FORMAT_XRGB8888;
    f.handles[0] = c.handle;
    f.pitches[0] = c.pitch;
    if (xioctl(DRM_IOCTL_MODE_ADDFB2, &f) != 0)
        return false;
    b->fb_id = f.fb_id;

    struct drm_mode_map_dumb m;
    memset(&m, 0, sizeof m);
    m.handle = c.handle;
    if (xioctl(DRM_IOCTL_MODE_MAP_DUMB, &m) != 0)
        return false;
    void *map = mmap(NULL, c.size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, (off_t)m.offset);
    if (map == MAP_FAILED)
        return false;
    b->map = map;
    b->size = c.size;
    memset(b->map, 0, b->size);
    b->stale.n = 0;
    return true;
}

static void close_card(void)
{
    for (int i = 0; i < 2; i++) {
        if (buf[i].map)
            munmap(buf[i].map, buf[i].size);
        memset(&buf[i], 0, sizeof buf[i]);
    }
    /* 閉じると、カーネルがバッファを片付け、コンソール（フレームバッファ）の表示に戻す */
    if (fd >= 0)
        close(fd);
    fd = -1;
    flip_pending = false;
}

static bool open_card(const char *path, bool quiet)
{
    fd = open(path, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        if (!quiet)
            fprintf(stderr, "drm: cannot open %s: %s\n", path, strerror(errno));
        return false;
    }
    if (!pick_output()) {
        if (!quiet)
            fprintf(stderr, "drm: %s has no connected display\n", path);
        close_card();
        return false;
    }
    /* 画面を持てるのは 1 つのプログラムだけ。ほかが持っていると（終わっていない Plymouth など）、ここで断られる */
    if (xioctl(DRM_IOCTL_SET_MASTER, NULL) != 0) {
        fprintf(stderr, "drm: %s is in use by another program (%s)\n", path, strerror(errno));
        close_card();
        return false;
    }
    width = mode.hdisplay;
    height = mode.vdisplay;
    if (!make_buffer(&buf[0]) || !make_buffer(&buf[1])) {
        fprintf(stderr, "drm: cannot make the buffers on %s: %s\n", path, strerror(errno));
        close_card();
        return false;
    }
    struct drm_mode_crtc s;
    memset(&s, 0, sizeof s);
    s.crtc_id = crtc_id;
    s.fb_id = buf[0].fb_id;
    s.set_connectors_ptr = (uintptr_t)&conn_id;
    s.count_connectors = 1;
    s.mode = mode;
    s.mode_valid = 1;
    if (xioctl(DRM_IOCTL_MODE_SETCRTC, &s) != 0) {
        fprintf(stderr, "drm: cannot show the buffer on %s: %s\n", path, strerror(errno));
        close_card();
        return false;
    }
    front = 0;
    fprintf(stderr, "drm: %s, %ux%u, page flipping\n", path, (unsigned)width, (unsigned)height);
    return true;
}

static void delete_cb(lv_event_t *e)
{
    (void)e;
    close_card();
}

lv_display_t *display_drm_create(const char *card)
{
    if (fd >= 0)
        return NULL;
    bool ok = false;
    if (card) {
        ok = open_card(card, false);
    } else {
        /* 4B は、画面のカードが card0 のことも card1 のこともある */
        for (int i = 0; i < 4 && !ok; i++) {
            char path[32];
            snprintf(path, sizeof path, "/dev/dri/card%d", i);
            ok = open_card(path, true);
        }
        if (!ok)
            fprintf(stderr, "drm: no usable /dev/dri/card*\n");
    }
    if (!ok)
        return NULL;

    size_t draw_size = (size_t)width * PX * DRAW_LINES;
    shadow = calloc(1, (size_t)pitch * height);
    draw_mem = malloc(draw_size + LV_DRAW_BUF_ALIGN - 1);
    lv_display_t *disp = shadow && draw_mem ? lv_display_create((int32_t)width, (int32_t)height) : NULL;
    if (!disp) {
        free(shadow);
        free(draw_mem);
        shadow = draw_mem = NULL;
        close_card();
        return NULL;
    }
    lv_display_set_color_format(disp, LV_COLOR_FORMAT_XRGB8888);
    lv_display_set_buffers(disp, lv_draw_buf_align(draw_mem, LV_COLOR_FORMAT_XRGB8888), NULL,
                           (uint32_t)draw_size, LV_DISPLAY_RENDER_MODE_PARTIAL);
    lv_display_set_flush_cb(disp, flush_cb);
    lv_display_add_event_cb(disp, delete_cb, LV_EVENT_DELETE, NULL);
    return disp;
}

bool display_drm_power(bool on)
{
    if (fd < 0 || !dpms_prop)
        return false;
    if (on == powered)
        return true;
    wait_flip();
    struct drm_mode_connector_set_property p;
    memset(&p, 0, sizeof p);
    p.value = on ? DRM_MODE_DPMS_ON : DRM_MODE_DPMS_OFF;
    p.prop_id = dpms_prop;
    p.connector_id = conn_id;
    if (xioctl(DRM_IOCTL_MODE_SETPROPERTY, &p) != 0) {
        fprintf(stderr, "drm: DPMS %s failed: %s\n", on ? "on" : "off", strerror(errno));
        return false;
    }
    powered = on;
    if (on)
        present();      /* 消している間に変わったところを出す */
    return true;
}

void display_drm_close(void)
{
    if (fd < 0)
        return;
    wait_flip();
    close_card();
}
