#include "movie.h"

#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lvgl.h"

#include "link.h"
#include "platform.h"

/* LVGL の画像の覚え（キャッシュ）から、中身を書き換えた画像を外す（公開の見出しにない関数） */
void lv_image_cache_drop(const void *src);

#define FPS      30
#define SCALE    2              /* 画面のコマを縦横 2 倍にして出す（960 × 240 → 1920 × 480） */
#define KEYS     42

/* 枠の寸法（画素。スクリーンの画素の半分の細かさ）。スクリーンの表示領域は 219.88 × 55.72 mm（TOUCH-A の
 * 図面）で、中心は基板の (148.431, 51.275)。キーのある範囲は x 34.131〜262.731、下端 y 161.925 */
#define SCREEN_W 960
#define SCREEN_H 240
#define PX_PER_MM (960.0f / 219.88f)
#define FRAME_X0 34.131f                        /* 枠の左上（基板の座標、mm） */
#define FRAME_Y0 (51.275f - 55.72f / 2)
#define CANVAS_W 998                            /* (262.731 − 34.131) mm */
#define CANVAS_H 604                            /* (161.925 − FRAME_Y0) mm */
#define SCREEN_X 19                             /* 枠の中の、スクリーンの切り出しの左上 */
#define SCREEN_Y 1
/* キーの色を拾う絵：枠を縦横 1/8 に縮めたもの（1 画素が元の 8 × 8 画素の平均）。ffmpeg が、スクリーンの分の
 * 下に並べて渡す（1 コマ = SCREEN_W × (SCREEN_H + LED_H) 画素、1 画素 4 バイトで B、G、R、A） */
#define LED_W    124
#define LED_H    75
#define FRAME_BYTES ((size_t)SCREEN_W * (SCREEN_H + LED_H) * 4)
#define LED_REACH 2             /* キーの中心から、縮めた絵で何画素まで平均するか（元の絵で ±20 画素、約 0.25u） */
#define MAX_CATCH_UP 3          /* 1 回に読み進めるコマの上限（ffmpeg が遅いときに、画面を固めない） */

/* キーの中心（基板の座標、mm）。RMK のマトリクスの順（firmware/rp2040/src/keymap.rs） */
static const float key_pos[KEYS][2] = {
    { 43.656f, 95.25f }, { 62.706f, 95.25f }, { 81.756f, 95.25f }, { 100.806f, 95.25f }, { 119.856f, 95.25f }, { 138.906f, 95.25f },
    { 253.206f, 95.25f }, { 234.156f, 95.25f }, { 215.106f, 95.25f }, { 196.056f, 95.25f }, { 177.006f, 95.25f }, { 157.956f, 95.25f },
    { 46.038f, 114.3f }, { 67.469f, 114.3f }, { 86.519f, 114.3f }, { 105.569f, 114.3f }, { 124.619f, 114.3f }, { 143.669f, 114.3f },
    { 250.825f, 152.4f }, { 246.062f, 114.3f }, { 219.869f, 114.3f }, { 200.819f, 114.3f }, { 181.769f, 114.3f }, { 162.719f, 114.3f },
    { 50.8f, 133.35f }, { 76.994f, 133.35f }, { 96.044f, 133.35f }, { 115.094f, 133.35f }, { 134.144f, 133.35f }, { 153.194f, 133.35f },
    { 229.394f, 152.4f }, { 250.825f, 133.35f }, { 229.394f, 133.35f }, { 210.344f, 133.35f }, { 191.294f, 133.35f }, { 172.244f, 133.35f },
    { 46.038f, 152.4f }, { 67.469f, 152.4f }, { 88.9f, 152.4f }, { 207.963f, 152.4f }, { 127.0f, 152.4f }, { 174.625f, 152.4f },
};
/* キーの幅（u）。広いキーは見本でも広く描く */
static const float key_w[KEYS] = {
    1, 1, 1, 1, 1, 1,  1, 1, 1, 1, 1, 1,  1.25f, 1, 1, 1, 1, 1,  1.25f, 1.75f, 1, 1, 1, 1,
    1.75f, 1, 1, 1, 1, 1,  1, 1.25f, 1, 1, 1, 1,  1.25f, 1, 1.25f, 1.25f, 2.75f, 2.25f,
};

static lv_obj_t *overlay, *video, *led_box[KEYS];
static lv_image_dsc_t video_dsc;
static uint8_t *frame;          /* ffmpeg から受け取った 1 コマ */
static uint8_t *pixels;         /* スクリーンの分を縦横 2 倍にしたもの（XRGB8888） */
static lv_timer_t *timer;
static uint32_t start_ms;       /* 始めた時刻（LVGL の時計。録画のときは、録画の中の時計で進む） */
static uint32_t got;            /* 読んだコマの数 */
static uint32_t shown;          /* 出したコマの数（got との差が、間に合わずに飛ばした分） */
static uint32_t late_ms;        /* ffmpeg が追いつかず、時計を遅らせた分の合計 */
static int led_x[KEYS], led_y[KEYS];    /* 縮めた絵の中の、キーの中心 */

bool movie_playing(void)
{
    return overlay != NULL;
}

/* 受け取ったコマを出す：スクリーンの分を 2 倍にして pixels に、キーの色を RP2040 に */
static void show_frame(void)
{
    uint32_t w2 = SCREEN_W * SCALE;
    uint32_t *out = (uint32_t *)(void *)pixels;
    for (uint32_t y = 0; y < SCREEN_H; y++) {
        uint32_t *row = out + (size_t)y * SCALE * w2;
        const uint8_t *src = frame + (size_t)y * SCREEN_W * 4;
        for (uint32_t x = 0; x < SCREEN_W; x++) {
            uint32_t c;
            memcpy(&c, src + x * 4, 4);
            c |= 0xFF000000u;
            row[x * 2] = c;
            row[x * 2 + 1] = c;
        }
        memcpy(row + w2, row, (size_t)w2 * 4);
    }
    lv_image_cache_drop(&video_dsc);
    lv_obj_invalidate(video);

    const uint8_t *strip = frame + (size_t)SCREEN_W * SCREEN_H * 4;
    uint8_t rgb[KEYS][3];
    for (int i = 0; i < KEYS; i++) {
        uint32_t sum[3] = { 0, 0, 0 }, n = 0;
        for (int y = led_y[i] - LED_REACH; y <= led_y[i] + LED_REACH; y++) {
            for (int x = led_x[i] - LED_REACH; x <= led_x[i] + LED_REACH; x++) {
                if (x < 0 || x >= LED_W || y < 0 || y >= LED_H)
                    continue;
                const uint8_t *p = strip + ((size_t)y * SCREEN_W + (size_t)x) * 4;
                sum[0] += p[2];
                sum[1] += p[1];
                sum[2] += p[0];
                n++;
            }
        }
        for (int ch = 0; ch < 3; ch++)
            rgb[i][ch] = n ? (uint8_t)(sum[ch] / n) : 0;
        if (led_box[i])         /* 見本（RP2040 とつながっていないときだけ出している） */
            lv_obj_set_style_bg_color(led_box[i], lv_color_make(rgb[i][0], rgb[i][1], rgb[i][2]), 0);
    }
    link_send_leds_rgb(rgb, lv_tick_get());
    shown++;
}

static void tick(lv_timer_t *t)
{
    (void)t;
    uint32_t elapsed = lv_tick_get() - start_ms;
    uint32_t want = (uint32_t)((uint64_t)elapsed * FPS / 1000u) + 1;    /* 今までに読んでいるはずのコマの数 */
    if (want <= got)
        return;
    /* 遅れていたら、間のコマは読み捨てる。それでも追いつかないほど ffmpeg が遅いなら、時計のほうを遅らせる
     * （音とはずれるが、画面は固まらない） */
    for (int i = 0; i < MAX_CATCH_UP && got < want; i++) {
        if (platform_pipe_read(frame, FRAME_BYTES) != FRAME_BYTES) {
            movie_stop();       /* 終わりまで流した */
            return;
        }
        got++;
    }
    if (got < want) {
        uint32_t late = (want - got) * 1000u / FPS;
        start_ms += late;
        late_ms += late;
    }
    show_frame();
}

#define IGNORE_TAPS_MS 1000     /* 始まってすぐの叩き（時計を 1 回多く叩いた、など）では止めない */

static void overlay_clicked(lv_event_t *e)
{
    (void)e;
    if (lv_tick_get() - start_ms < IGNORE_TAPS_MS)
        return;
    movie_stop();
}

/* 左側に、キーボードの並びを小さく描く（キーのライトの見本） */
/* キーボードの並びを小さく描く（キーのライトの見本）。RP2040 とつながっていないとき（PC で試すとき）だけ、
 * 画面の左下に重ねる。実機ではキーそのものが光るので出さない */
static void create_led_preview(lv_obj_t *parent, int width_px)
{
    const float x0 = 34.131f, y0 = 85.725f, board_w = 228.6f, board_h = 76.2f;
    const int margin = 16, pad = 8;
    float s = (float)width_px / board_w;         /* mm → px */
    int height_px = (int)(board_h * s);

    lv_obj_t *box = lv_obj_create(parent);
    lv_obj_remove_style_all(box);
    lv_obj_set_size(box, width_px + 2 * pad, height_px + 2 * pad);
    lv_obj_align(box, LV_ALIGN_BOTTOM_LEFT, margin, -margin);
    lv_obj_set_style_bg_opa(box, LV_OPA_70, 0);
    lv_obj_set_style_bg_color(box, lv_color_black(), 0);
    lv_obj_set_style_radius(box, 8, 0);
    lv_obj_set_clickable(box, false);

    int left = pad, top = pad;
    int unit = (int)(19.05f * s);
    for (int i = 0; i < KEYS; i++) {
        lv_obj_t *parent_box = box;
        int w = (int)(key_w[i] * unit) - 3, h = unit - 3;
        int cx = left + (int)((key_pos[i][0] - x0) * s), cy = top + (int)((key_pos[i][1] - y0) * s);
        lv_obj_t *b = lv_obj_create(parent_box);
        lv_obj_remove_style_all(b);
        lv_obj_set_size(b, w, h);
        lv_obj_set_pos(b, cx - w / 2, cy - h / 2);
        lv_obj_set_style_radius(b, 3, 0);
        lv_obj_set_style_bg_opa(b, LV_OPA_COVER, 0);
        lv_obj_set_style_bg_color(b, lv_color_black(), 0);
        lv_obj_set_style_border_width(b, 1, 0);
        lv_obj_set_style_border_color(b, lv_color_hex(0x303030), 0);
        lv_obj_set_clickable(b, false);
        led_box[i] = b;
    }
}

/* path の動画を、枠に合わせてコマにする ffmpeg のコマンド（コマは標準出力へ）。
 * 枠に重ねるまでは yuv420p のまま扱い、RGB にするのは画面に出す 960 × 240 と、縮めたキーの絵だけにする（枠の
 * 全体を RGB にしてから切り出すと、CM0 ではほとんど余裕がない）。復号はソフトウェアに任せる：CM0 の
 * h264_v4l2m2m は、復号だけならソフトウェアと変わらず、このフィルターにつなぐと間に合わない（6 秒分に 12.8 秒。
 * ソフトウェアなら 5.8 秒。2026-12-26 に、色の変換を減らす前の形で、998 × 604 の動画で測った） */
static void video_command(char *cmd, size_t size, const char *path)
{
    snprintf(cmd, size,
             "ffmpeg -loglevel error -nostdin -i \"%s\" -an -vf \""
             "fps=%d,scale=%d:%d:force_original_aspect_ratio=decrease,format=yuv420p,"
             "pad=%d:%d:(ow-iw)/2:(oh-ih)/2:black,split[a][b];"
             "[a]crop=%d:%d:%d:%d,format=bgra[s];"
             "[b]scale=%d:%d:flags=area,format=bgra,pad=%d:%d:0:0[k];[s][k]vstack"
             "\" -pix_fmt bgra -f rawvideo -",
             path, FPS, CANVAS_W, CANVAS_H, CANVAS_W, CANVAS_H,
             SCREEN_W, SCREEN_H, SCREEN_X, SCREEN_Y, LED_W, LED_H, SCREEN_W, LED_H);
}

static void stop_reading(void)
{
    platform_pipe_close();
    free(frame);
    frame = NULL;
    free(pixels);
    pixels = NULL;
}

bool movie_start(const char *path, bool sound)
{
    if (overlay)
        return true;
    FILE *f = fopen(path, "rb");
    if (!f) {
        fprintf(stderr, "movie: cannot open %s\n", path);
        return false;
    }
    fclose(f);

    uint32_t w2 = SCREEN_W * SCALE, h2 = SCREEN_H * SCALE;
    frame = malloc(FRAME_BYTES);
    pixels = calloc(4, (size_t)w2 * h2);
    if (!frame || !pixels) {
        stop_reading();
        return false;
    }
    for (int i = 0; i < KEYS; i++) {
        led_x[i] = (int)((key_pos[i][0] - FRAME_X0) * PX_PER_MM * LED_W / CANVAS_W);
        led_y[i] = (int)((key_pos[i][1] - FRAME_Y0) * PX_PER_MM * LED_H / CANVAS_H);
    }

    /* 音：一時ファイルの .wav に取り出しておく（音のない動画なら、できない。映像だけ流す） */
    char wav_path[600] = "", cmd[2048];
    if (sound) {
        snprintf(wav_path, sizeof wav_path, "%s/skjar-movie.wav", platform_temp_dir());
        remove(wav_path);
        snprintf(cmd, sizeof cmd, "ffmpeg -loglevel error -nostdin -y -i \"%s\" -vn -ac 2 -ar 44100 -c:a pcm_s16le \"%s\"",
                 path, wav_path);
        platform_run_wait(cmd);
    }

    /* 映像：最初のコマが届くまで待つ（ここから時計を数え始めて、音も鳴らす） */
    video_command(cmd, sizeof cmd, path);
    if (!platform_pipe_open(cmd) || platform_pipe_read(frame, FRAME_BYTES) != FRAME_BYTES) {
        fprintf(stderr, "movie: cannot play %s (ffmpeg is needed on PATH)\n", path);
        stop_reading();
        return false;
    }
    got = 1;
    shown = 0;
    late_ms = 0;

    memset(&video_dsc, 0, sizeof video_dsc);
    video_dsc.header.magic = LV_IMAGE_HEADER_MAGIC;
    video_dsc.header.cf = LV_COLOR_FORMAT_XRGB8888;
    video_dsc.header.w = w2;
    video_dsc.header.h = h2;
    video_dsc.header.stride = w2 * 4;
    video_dsc.data_size = w2 * h2 * 4;
    video_dsc.data = pixels;

    /* 一番手前の層に、全画面の黒い面 */
    overlay = lv_obj_create(lv_layer_top());
    lv_obj_remove_style_all(overlay);
    lv_obj_set_size(overlay, LV_PCT(100), LV_PCT(100));
    lv_obj_set_style_bg_opa(overlay, LV_OPA_COVER, 0);
    lv_obj_set_style_bg_color(overlay, lv_color_black(), 0);
    lv_obj_set_scrollable(overlay, false);
    lv_obj_add_event_cb(overlay, overlay_clicked, LV_EVENT_CLICKED, NULL);

    video = lv_image_create(overlay);
    lv_image_set_src(video, &video_dsc);
    lv_obj_center(video);
    lv_obj_set_clickable(video, false);

    for (int i = 0; i < KEYS; i++)
        led_box[i] = NULL;
    if (!link_state()->connected)
        create_led_preview(overlay, 360);

    lv_obj_t *hint = lv_label_create(overlay);
    lv_label_set_text(hint, "tap to stop");
    lv_obj_set_style_text_color(hint, lv_color_hex(0x606060), 0);
    lv_obj_align(hint, LV_ALIGN_BOTTOM_RIGHT, -24, -16);

    if (sound)
        platform_audio_play(wav_path);
    start_ms = lv_tick_get();
    show_frame();
    timer = lv_timer_create(tick, 5, NULL);
    fprintf(stderr, "movie: playing %s\n", path);
    return true;
}

void movie_stop(void)
{
    if (!overlay)
        return;
    platform_audio_stop();
    fprintf(stderr, "movie: %u of %u frames shown, clock held back %u ms\n", (unsigned)shown, (unsigned)got,
            (unsigned)late_ms);
    lv_timer_delete(timer);
    timer = NULL;
    /* 叩いたときのイベントの中から呼ばれるので、面は後で消す（子の画像と見本のキーも消える）。
     * 画素はすぐ解放するので、その前に画像を外し、面を隠しておく */
    lv_image_set_src(video, NULL);
    lv_obj_set_hidden(overlay, true);
    lv_obj_delete_async(overlay);
    overlay = NULL;
    video = NULL;
    lv_image_cache_drop(&video_dsc);
    stop_reading();
    /* キーのライトは、RP2040 が LEDC が途絶えたら自分で消す（ここでは何も送らない） */
}
