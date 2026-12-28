#include "voice.h"

#include <stdint.h>

#include "lvgl.h"

#include "mic.h"
#include "muse_link.h"
#include "muse_view.h"
#include "pcm.h"

#define OPEN_MS     4000        /* これだけ待っても音が来なければ、あきらめる */
#define TAIL_MS     250         /* 離したあとも少し録る（マイクの音は遅れて届く） */
#define SHORT_MS    500

static enum { OFF, ON, TAIL } state;
static uint32_t start_ms, end_ms, read_ms;
static double tone;

void voice_use_tone(double hz)
{
    tone = hz;
}

static void stop(const char *notice)
{
    mic_close();
    state = OFF;
    muse_view_talk(false, false, 0, 0);
    if (notice)
        muse_view_notice(notice);
}

static void cancel(const char *notice)
{
    muse_link_voice_cancel();
    pcm_free();
    stop(notice);
}

bool voice_start(void)
{
    if (state != OFF)
        return false;
    if (!pcm_begin()) {
        muse_view_notice("メモリが足りないので、録音できません");
        return false;
    }
    if (!muse_link_voice_start()) {
        pcm_free();
        muse_view_notice("まだつながっていないので、話せません");
        return false;
    }
    if (tone > 0) {
        mic_open_tone(tone);
    } else if (!mic_open(NULL)) {
        cancel("マイクを開けません");
        return false;
    }
    state = ON;
    start_ms = read_ms = lv_tick_get();
    muse_view_talk(true, false, 0, 0);
    return true;
}

void voice_end(bool send)
{
    if (state != ON)
        return;
    if (!send)
        cancel("送るのをやめました");
    else if (lv_tick_elaps(start_ms) < SHORT_MS)
        cancel("押したまま話して、離すと送ります");
    else {
        state = TAIL;
        end_ms = lv_tick_get();
    }
}

void voice_failed(const char *reason)
{
    if (state != OFF)
        cancel(reason);
}

static void finish(void)
{
    if (!pcm_finish()) {
        cancel("声が聞こえませんでした。マイクを確かめてください");
        return;
    }
    stop(NULL);
    if (!muse_link_voice_send(pcm_samples(), pcm_count()))
        muse_view_notice("つながりが切れたので、送れませんでした");
    pcm_free();
}

void voice_poll(void)
{
    if (state == OFF)
        return;
    int16_t buf[4800];
    uint32_t now = lv_tick_get();
    int n = mic_read(buf, (int)(sizeof buf / sizeof buf[0]), now - read_ms);
    read_ms = now;
    if (n < 0) {
        cancel("マイクが使えません");
        return;
    }
    bool room = pcm_feed(buf, n);
    if (!room || (state == TAIL && now - end_ms >= TAIL_MS)) {
        finish();
        return;
    }
    if (pcm_count() == 0 && now - start_ms >= OPEN_MS) {
        cancel("マイクから音が来ません");
        return;
    }
    muse_view_talk(true, pcm_count() > 0, pcm_level(), pcm_count() / PCM_RATE);
}

void voice_close(void)
{
    if (state != OFF)
        cancel(NULL);
}
