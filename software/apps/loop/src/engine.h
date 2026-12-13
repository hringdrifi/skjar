/*
 * skjar-loop の音のエンジン：最大 128 ステップ、音源を選べる 8 トラック、
 * トラックの音量とミュート、マスターのリミッター。LVGL を使わない（テストする）。
 *
 * 48 kHz・ステレオ・16 ビットの音を engine_render で作る。音を出す側（audio_out.c）は別のスレッドから
 * engine_render を呼ぶので、画面の側がエンジンを変えるときは audio_lock / audio_unlock で囲む。
 *
 * 1 トラックに単音または三和音（鳴っている途中でもう一度鳴らすと、頭から鳴らし直す）。
 */
#ifndef SKJAR_LOOP_ENGINE_H
#define SKJAR_LOOP_ENGINE_H

#include <stdbool.h>
#include <stdint.h>
#include "effects.h"

#define ENGINE_RATE     48000
#define ENGINE_BAR      16
#define ENGINE_STEPS    128
#define ENGINE_TRACKS   8
#define ENGINE_PATTERNS 16
#define ENGINE_DRUMS    4

#define ENGINE_TEMPO_MIN    40
#define ENGINE_TEMPO_MAX    240
#define ENGINE_SWING_MIN    50      /* まっすぐ */
#define ENGINE_SWING_MAX    75      /* 3 連符に近い */
#define ENGINE_VOLUME_MAX   100

/* サンプルの長さの上限（ENGINE_RATE で 10 秒） */
#define ENGINE_SAMPLE_MAX   (ENGINE_RATE * 10)

typedef enum {
    DRUM_KICK = 0,
    DRUM_SNARE,
    DRUM_CLAP,
    DRUM_HAT,
    SAMPLER, BASS, LEAD, MIDI_OUT, SOUND_COUNT
} sound_t;

/* 保存済みの音源番号を変えずに、選択順と初期配置を揃える。 */
extern const int engine_sound_order[SOUND_COUNT];

typedef struct {
    float *data;                /* ENGINE_RATE・モノラル・−1〜1。NULL なら鳴らない。持ち主はエンジン */
    int frames;
} sample_t;

/*
 * 音色のパラメーター（トラックごとに最大 ENGINE_PARAMS 個。整数で持つ）。トラックの種類で中身が変わる：
 *   KICK ：TUNE（高さ）、DECAY（長さ）、PUNCH（高さの落ち方とアタック）
 *   SNARE：TUNE、DECAY（雑音の長さ）、SNAPPY（雑音の割合）
 *   CLAP ：TONE（帯域の中心）、DECAY（残りの長さ）、SPREAD（たたく間隔）
 *   HAT  ：TONE（明るさ）、DECAY（閉じたハット → 開いたハット）
 *   SMP  ：PITCH（±12 半音）、START（頭を削る %）、DECAY（100 で切らない）、REVERSE（0 / 1）
 * TUNE・DECAY などの 0〜100 は、50 が初めの音（MVP の固定の音）。
 */
#define ENGINE_PARAMS   4

typedef struct {
    const char *name;           /* 画面に出す名前（"TUNE"）。保存の名前は小文字にしたもの */
    int min, max, def, step;    /* step はキー・ボタン 1 回で変える量 */
} param_def_t;

/* 鳴らし始めるときにパラメーターから決める値（鳴っている途中で変えても、その音は変えない） */
typedef struct {
    float f0, sweep, sweep_tau; /* 正弦波の高さ（Hz）、上乗せの高さと、その落ち方（秒） */
    float tau, tau2;            /* 大きさの落ち方（秒）。tau2 は雑音や残り */
    float body, noise_amt;      /* 胴の音と雑音の大きさ */
    float coef;                 /* フィルターの係数（HAT の 1 次、CLAP の状態変数） */
    float spread;               /* CLAP のたたく間隔（秒） */
    float length;               /* これを過ぎたら声を止める（秒） */
    double rate;                /* サンプルを読む速さ（1 が元の高さ） */
    double from, to;            /* サンプルを読む範囲（from から to へ。逆再生は from > to） */
} voice_t;

typedef struct {
    bool on;
    uint8_t note, velocity, gate, chance, repeats;
    int8_t timing;              /* 16分音符の -20〜+20% */
    uint8_t every;              /* 0=毎回、2〜8=N周ごと */
    uint8_t lock_mask, lock_sound;
    int8_t locks[ENGINE_PARAMS];
    uint8_t chord;              /* 0=単音、1=major、2=minor、3=dim */
    uint8_t slice;              /* 0 = トリム全体、1〜8 = 等分した位置 */
} step_t;

#define STEP_DEFAULT ((step_t){.note=60, .velocity=127, .chance=100, .repeats=1})

typedef struct {
    int length;
    uint8_t lengths[ENGINE_TRACKS]; /* 0=パターンに追従 */
    step_t cells[ENGINE_TRACKS][ENGINE_STEPS];
} pattern_t;

typedef struct {
    int sound;
    float gain;
    int cut_left;
    step_t repeat;
    int remaining;
    double interval, repeat_at, early_at;
    bool early, played_live;
    int chord;
    int gate_left, midi_channel, midi_note;
    channel_fx_t fx;
    int volume;                 /* 0〜ENGINE_VOLUME_MAX */
    bool mute;
    int param[ENGINE_PARAMS];   /* 音色（param_def_t の範囲） */
    int trim_in, trim_out;      /* 先頭を含み、末尾を含まない。末尾0ならファイル末尾 */
    int choke;                  /* 0 = OFF、1〜8 = 同じ番号の声を止める */
    sample_t sample;            /* サンプラーのトラックだけ */

    /* 声（鳴っている音） */
    bool active;
    uint32_t pos;               /* 鳴らし始めてからのサンプルの数 */
    double spos;                /* サンプルを読んでいる位置 */
    voice_t v;
    float phase;                /* ドラムの正弦波の位相（0〜1） */
    float noise_lp, noise_hp;   /* ドラムの雑音のフィルターの状態 */
    float bp_low, bp_band;      /* クラップの帯域通過（状態変数フィルター）の状態 */

    uint32_t triggers;          /* 鳴らした回数（画面が光らせるのに使う） */
} track_t;

typedef struct {
    track_t tracks[ENGINE_TRACKS];
    track_t harmony[ENGINE_TRACKS][2]; /* サンプルは元のトラックと共有 */
    int key, scale, octave, chord, quantize;
    int mode, chain_len, chain_pos; /* 0=pattern, 1=chain, 2=song */
    uint8_t chain[16];
    unsigned solo, temporary, fill;
    int sync; /* 0=internal, 1=send, 2=receive */
    double pulse_at;
    uint32_t pulses;
    pattern_t patterns[ENGINE_PATTERNS];
    int selected, current;
    uint32_t chance_seed;
    void (*midi)(int status, int note, int velocity);
    int tempo;                  /* BPM（4 分音符） */
    int swing;                  /* ENGINE_SWING_MIN〜MAX（%）。裏の 16 分をずらす量 */
    bool playing;

    /* シーケンサー */
    int step;                   /* 最後に鳴らしたステップ（止まっているときは −1） */
    uint32_t pattern_tick;      /* ポリメーター用。パターン切替時だけ頭に戻す */
    uint32_t next_index;        /* 次に鳴らすステップの通し番号（play から数える） */
    double next_step_at;        /* 次のステップの、スウィングでずらす前の位置（play を始めてからのサンプルの数） */
    double clock;               /* play を始めてからのサンプルの数 */

    /* UI owns this preallocated buffer. The audio thread only appends. */
    float *capture;
    int captured, capture_limit;

    /* リミッター */
    fx_rack_t *rack;            /* allocated before playback, released by engine_free */
    unsigned held_fx;           /* momentary, never saved */
    float lim_env;
    uint32_t noise_seed;
} engine_t;

static inline int track_length(const pattern_t *p, int t)
{
    int n = p->lengths[t];
    return n && n < p->length ? n : p->length;
}

void engine_init(engine_t *e);
/* 初めのパターン（キック・スネア・クラップ・ハット）と、テンポ・音量 */
void engine_default_pattern(engine_t *e);
void engine_free(engine_t *e);

/* 頭から鳴らす・止める */
void engine_set_sound(engine_t *e, int track, int sound);
void engine_note(engine_t *e, int track, int note);
void engine_note_off(engine_t *e, int track);
int engine_key(const engine_t *e, int degree);
/* Returns the cell to write after taking the undo snapshot, or -1 past song end. */
int engine_record_position(engine_t *e, int track, step_t *note, int *pattern);
void engine_realtime(engine_t *e, int status);
void engine_select(engine_t *e, int pattern);
void engine_preview(engine_t *e, int track, step_t step);
void engine_play(engine_t *e);
void engine_stop(engine_t *e);

/* トラックの音をいますぐ鳴らす（選んだとき、パッドを叩いたとき） */
void engine_trigger(engine_t *e, int track);

/* サンプラーのトラックにサンプルを入れる（data の持ち主はエンジンになる。前のサンプルは返すので、ロックの外で free する） */
float *engine_set_sample(engine_t *e, int track, float *data, int frames);

/* 切り出し範囲とスライス。サンプルのデータそのものは変えない。 */
bool engine_region(const track_t *track, int slice, int *start, int *end);
void engine_map_slices(engine_t *e, float *data[ENGINE_TRACKS], int frames, int start, int end,
                       float *old[ENGINE_TRACKS]);
void engine_start_capture(engine_t *e, float *buffer, int capacity);
int engine_stop_capture(engine_t *e);

void engine_set_tempo(engine_t *e, int bpm);
void engine_set_swing(engine_t *e, int swing);

/* 1 ステップ（16 分音符）のサンプルの数 */
double engine_step_frames(const engine_t *e);
/* ステップ s が鳴る位置（小節の頭から。スウィングでずらしたあと） */
double engine_step_offset(const engine_t *e, int s);

/* frames 個のステレオのフレーム（L、R の順）を作る */
void engine_render(engine_t *e, int16_t *out, int frames);

/* 音源ごとの k 番目のパラメーター。なければ NULL */
const param_def_t *engine_param_def(int track, int k);
/* パラメーターの数 */
int engine_param_count(int track);
/* 範囲に収めて入れる */
void engine_set_param(engine_t *e, int track, int k, int value);
/* 画面に出す値（"+3 st"、"25 %"、"ON" など） */
void engine_param_text(int track, int k, int value, char *out, int size);

/* 音源の名前（"KICK"、"SAMPLE" など） */
const char *engine_track_name(int track);
static inline bool engine_is_drum(int track) { return track >= 0 && track < ENGINE_DRUMS; }

/* リミッターのかかり始め（フルスケールに対して）。これより大きい音は出さない */
#define ENGINE_LIMIT    0.89f       /* −1 dBFS */

#endif /* SKJAR_LOOP_ENGINE_H */
