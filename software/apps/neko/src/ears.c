#include "ears.h"

#include <math.h>
#include <stdbool.h>
#include <string.h>

#define FRAME       480                 /* 10 ms */
#define FRAME_MS    10
#define DECIM       4                   /* 声らしさは 12 kHz に落として見る */
#define DEC_FRAME   (FRAME / DECIM)     /* 120 */
#define DEC_WIN     (DEC_FRAME * 3)     /* 30 ms */
#define LAG_MIN     15                  /* 800 Hz */
#define LAG_MAX     150                 /* 80 Hz */

/* 床（まわりの静かなときの大きさ）：下がるときはすぐ、上がるときは 1 秒に 3 dB まで */
#define FLOOR_DOWN      0.3f
#define FLOOR_UP_DB     0.03f
#define FLOOR_MIN_DB    (-100.0f)

#define LOUD_OVER_FLOOR 20.0f
#define LOUD_QUIET_MS   1500            /* 大きな音を聞いたあと、次の大きな音までの間 */

#define CLAP_RISE_DB    18.0f           /* 30 ms 前より、これだけ急に大きくなる */
#define CLAP_OVER_FLOOR 20.0f
#define CLAP_MIN_DBFS   (-55.0f)
#define CLAP_DROP_DB    15.0f           /* いちばん大きいところから、これだけ下がる */
#define CLAP_MAX_FRAMES 12              /* 120 ms のうちに */
#define KEY_BEFORE_MS   150             /* キーの前後のこの間に始まった短い音は、キーの音 */
#define KEY_AFTER_MS    400             /* （離すときの音もあるので、後ろは長め） */

#define VOICE_CORR      0.55f           /* 声らしさ（繰り返しの強さ）がこれ以上 */
#define VOICE_OVER_FLOOR 10.0f
#define VOICE_MIN_DBFS  (-65.0f)
#define CALL_VOICED_MS  200
#define CALL_GAP_MS     300             /* これだけ静かになれば、次の声 */
#define QUIET_OVER_FLOOR 6.0f

static struct {
    float loud_dbfs;
    float hp_x, hp_y;                   /* 低い音（80 Hz 以下）を切る */
    float frame[FRAME];
    int filled;
    float dec[DEC_WIN];                 /* 12 kHz に落とした、直近の 30 ms */
    bool have_floor;
    float floor_db;
    float hist[3];                      /* 直前の 3 コマの大きさ */
    int hist_n;
    float level_db, voicing;
    /* 短く鋭い音を追っている */
    int tr_frames;
    float tr_peak;
    uint32_t tr_start;
    bool tr_voiced;
    /* 声 */
    int voiced_ms, quiet_ms;
    bool call_sent;
    uint32_t deaf_until, loud_until, key_ms;
    bool deaf, key_seen, loud_seen;
} e;

static bool before(uint32_t a, uint32_t b)
{
    return (int32_t)(a - b) < 0;
}

void ears_reset(float loud_dbfs)
{
    memset(&e, 0, sizeof e);
    e.loud_dbfs = loud_dbfs;
    e.floor_db = FLOOR_MIN_DB;
    e.level_db = FLOOR_MIN_DB;
}

void ears_key(uint32_t now_ms)
{
    e.key_ms = now_ms;
    e.key_seen = true;
}

void ears_deaf(uint32_t now_ms, uint32_t ms)
{
    uint32_t until = now_ms + ms;
    if (!e.deaf || before(e.deaf_until, until))
        e.deaf_until = until;
    e.deaf = true;
}

void ears_levels(float *level_db, float *floor_db, float *voicing)
{
    *level_db = e.level_db;
    *floor_db = e.floor_db;
    *voicing = e.voicing;
}

const char *ears_event_name(ears_event_t ev)
{
    switch (ev) {
    case EARS_CALL: return "call";
    case EARS_CLAP: return "clap";
    case EARS_LOUD: return "loud";
    default:        return "none";
    }
}

/* 声らしさ：80〜800 Hz の周期で、どれだけ同じ形を繰り返すか（正規化した自己相関のいちばん大きいもの） */
static float voicing(void)
{
    float best = 0.0f;
    for (int lag = LAG_MIN; lag <= LAG_MAX; lag++) {
        float xy = 0.0f, xx = 0.0f, yy = 0.0f;
        for (int i = 0; i + lag < DEC_WIN; i++) {
            float a = e.dec[i], b = e.dec[i + lag];
            xy += a * b;
            xx += a * a;
            yy += b * b;
        }
        if (xx <= 0.0f || yy <= 0.0f)
            continue;
        float r = xy / sqrtf(xx * yy);
        if (r > best)
            best = r;
    }
    return best;
}

static ears_event_t stronger(ears_event_t a, ears_event_t b)
{
    return a > b ? a : b;
}

static ears_event_t frame_done(uint32_t t)
{
    /* 大きさ（dBFS） */
    float sum = 0.0f;
    for (int i = 0; i < FRAME; i++)
        sum += e.frame[i] * e.frame[i];
    float db = 10.0f * log10f(sum / FRAME + 1e-3f) - 90.309f;
    e.level_db = db;

    /* 12 kHz に落として、30 ms の窓をずらす */
    memmove(e.dec, e.dec + DEC_FRAME, sizeof(float) * (DEC_WIN - DEC_FRAME));
    for (int i = 0; i < DEC_FRAME; i++) {
        const float *p = e.frame + i * DECIM;
        e.dec[DEC_WIN - DEC_FRAME + i] = (p[0] + p[1] + p[2] + p[3]) * 0.25f;
    }

    float prev_min = db;
    for (int i = 0; i < e.hist_n; i++)
        if (e.hist[i] < prev_min)
            prev_min = e.hist[i];
    memmove(e.hist + 1, e.hist, sizeof(float) * 2);
    e.hist[0] = db;
    if (e.hist_n < 3)
        e.hist_n++;

    if (e.deaf) {
        if (before(t, e.deaf_until)) {
            /* 子猫が鳴いている：聞かない（床も動かさない） */
            e.tr_frames = 0;
            e.voiced_ms = 0;
            e.quiet_ms = 0;
            e.call_sent = false;
            e.voicing = 0.0f;
            e.hist_n = 0;
            return EARS_NONE;
        }
        e.deaf = false;
    }

    if (!e.have_floor) {
        e.floor_db = db;
        e.have_floor = true;
    }
    float over = db - e.floor_db;
    ears_event_t ev = EARS_NONE;

    bool loud_now = db >= e.loud_dbfs && over >= LOUD_OVER_FLOOR;
    if (loud_now && (!e.loud_seen || !before(t, e.loud_until))) {
        e.loud_seen = true;
        e.loud_until = t + LOUD_QUIET_MS;
        e.tr_frames = 0;
        e.call_sent = true;     /* 同じ音を、続けて声として聞かない */
        ev = EARS_LOUD;
    }

    /* 声らしさ（十分な大きさのときだけ測る） */
    e.voicing = 0.0f;
    bool voiced = false;
    if (over >= VOICE_OVER_FLOOR && db >= VOICE_MIN_DBFS) {
        e.voicing = voicing();
        voiced = e.voicing >= VOICE_CORR;
    }

    /* 短く鋭い音 */
    if (e.tr_frames == 0) {
        if (!loud_now && db - prev_min >= CLAP_RISE_DB && over >= CLAP_OVER_FLOOR && db >= CLAP_MIN_DBFS) {
            e.tr_frames = 1;
            e.tr_peak = db;
            e.tr_start = t;
            e.tr_voiced = false;
        }
    } else {
        e.tr_frames++;
        if (db > e.tr_peak && e.tr_frames <= 3)
            e.tr_peak = db;
        if (voiced)
            e.tr_voiced = true;
        if (db <= e.tr_peak - CLAP_DROP_DB) {
            bool key = e.key_seen && !before(e.tr_start + KEY_BEFORE_MS, e.key_ms) &&
                       !before(e.key_ms + KEY_AFTER_MS, e.tr_start);
            /* 大きな音のすぐあとの響きも、手を叩いた音にしない */
            bool after_loud = e.loud_seen && before(t, e.loud_until);
            if (!key && !e.tr_voiced && !after_loud)
                ev = stronger(ev, EARS_CLAP);
            e.tr_frames = 0;
        } else if (e.tr_frames > CLAP_MAX_FRAMES) {
            e.tr_frames = 0;    /* 長く続いた：手を叩いた音ではない（声なら下で聞く） */
        }
    }

    /* 声 */
    if (voiced) {
        e.voiced_ms += FRAME_MS;
        e.quiet_ms = 0;
        if (!e.call_sent && e.voiced_ms >= CALL_VOICED_MS) {
            e.call_sent = true;
            ev = stronger(ev, EARS_CALL);
        }
    } else if (over < QUIET_OVER_FLOOR) {
        e.quiet_ms += FRAME_MS;
        if (e.quiet_ms >= CALL_GAP_MS) {
            e.voiced_ms = 0;
            e.call_sent = false;
        }
    }

    /* 床：静かになればすぐ下げ、うるさいままなら少しずつ上げる */
    if (db < e.floor_db)
        e.floor_db += (db - e.floor_db) * FLOOR_DOWN;
    else
        e.floor_db += over < FLOOR_UP_DB ? over : FLOOR_UP_DB;
    if (e.floor_db < FLOOR_MIN_DB)
        e.floor_db = FLOOR_MIN_DB;
    return ev;
}

ears_event_t ears_feed(const int16_t *samples, int count, uint32_t now_ms)
{
    ears_event_t ev = EARS_NONE;
    for (int i = 0; i < count; i++) {
        /* 80 Hz くらいから下を切る（風やマイクの直流） */
        float x = (float)samples[i];
        float y = x - e.hp_x + 0.99f * e.hp_y;
        e.hp_x = x;
        e.hp_y = y;
        e.frame[e.filled++] = y;
        if (e.filled == FRAME) {
            e.filled = 0;
            uint32_t t = now_ms - (uint32_t)((uint64_t)(count - 1 - i) * 1000u / EARS_RATE);
            ev = stronger(ev, frame_done(t));
        }
    }
    return ev;
}
