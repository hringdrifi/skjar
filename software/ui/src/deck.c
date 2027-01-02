#include "deck.h"

#include <stdio.h>
#include <string.h>

#include "deck_cache.h"
#include "deck_model.h"
#include "link.h"
#include "sha256.h"

#define RAM_LIMIT (16u * 1024 * 1024)

static bool created;
static int cols = 12, rows = 2, cache_mb = 64;
static char wifi_address[24];

static void load_config(void)
{
    char path[600], line[200];
    snprintf(path, sizeof path, "%s/deck.conf", settings_dir());
    FILE *f = fopen(path, "r");
    if (!f)
        return;
    while (fgets(line, sizeof line, f)) {
        int v;
        if (sscanf(line, "cols=%d", &v) == 1 && v >= 1 && v <= DECK_COLS_MAX)
            cols = v;
        else if (sscanf(line, "rows=%d", &v) == 1 && v >= 1 && v <= DECK_ROWS_MAX)
            rows = v;
        else if (sscanf(line, "cache_mb=%d", &v) == 1 && v >= 0 && v <= 4096)
            cache_mb = v;
        else if (sscanf(line, "wifi_addr=%23[0-9./]", wifi_address) == 1)
            continue;
        else if (line[0] != '#' && line[0] != '\n' && line[0] != '\r')
            fprintf(stderr, "deck.conf: ignored: %s", line);
    }
    fclose(f);
}

/* 本体ごとに違い、起動し直しても変わらない 16 進 16 文字。番号そのものは出さず、ハッシュにする */
static void device_id(char out[17])
{
    static const char *const sources[] = { "/proc/device-tree/serial-number", "/etc/machine-id" };
    char text[128] = "skjar-deck";
    size_t len = strlen(text);
    for (size_t i = 0; i < sizeof sources / sizeof sources[0]; i++) {
        FILE *f = fopen(sources[i], "rb");
        size_t n = f ? fread(text + len, 1, sizeof text - len, f) : 0;
        if (f)
            fclose(f);
        if (n > 0) {
            len += n;
            break;
        }
    }
    uint8_t hash[32];
    sha256(text, len, hash);
    for (int i = 0; i < 8; i++)
        snprintf(out + i * 2, 3, "%02x", hash[i]);
}

lv_obj_t *deck_create(lv_obj_t *parent, int w, int h, const deck_hooks_t *hooks)
{
    static const deck_model_callbacks_t view = { .button = deck_view_button, .status = deck_view_status };
    char device[17], images[560];
    load_config();
    device_id(device);
    snprintf(images, sizeof images, "%s/deck", settings_cache_dir());
    deck_cache_init(settings_is_readonly() ? NULL : images, (size_t)cache_mb * 1024 * 1024, RAM_LIMIT);
    deck_model_init(cols, rows, deck_view_image_px(w, h, cols, rows), device, link_send_deck,
                    wifi_address[0] ? wifi_address : NULL, &view);
    lv_obj_t *panel = deck_view_create(parent, w, h, cols, rows, hooks);
    created = true;
    return panel;
}

void deck_receive(const char *body, uint32_t now_ms)
{
    if (created)
        deck_model_receive(body, now_ms);
}

void deck_poll(uint32_t now_ms)
{
    if (created)
        deck_model_poll(now_ms);
}

void deck_set_look(look_t look)
{
    if (created)
        deck_view_set_look(look);
}

void deck_release(void)
{
    if (created)
        deck_view_release();
}

void deck_shutdown(void)
{
    if (!created)
        return;
    created = false;
    deck_view_release();
    deck_model_deinit();
}
