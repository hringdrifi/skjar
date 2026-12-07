/*
 * CM0 で鳴らす音楽（Media タブの SKJAR）。SD カードのフォルダの曲を、順に鳴らす。
 *
 * 曲は、フォルダ（下のフォルダも見る）の音楽のファイル（mp3、flac、m4a、aac、ogg、opus、wav、wma）。
 * パスの順に並べ、最後の曲のあとは最初に戻る。鳴らすのは music_player.h（ffmpeg で復号して、aplay へ）。
 * このファイルは曲の並びと状態だけを持ち、LVGL も OS も使わない（テストは tests/music_test.c）。
 */
#ifndef SKJAR_MUSIC_H
#define SKJAR_MUSIC_H

#include <stdbool.h>
#include <stdint.h>

typedef enum { MUSIC_STOPPED = 0, MUSIC_PLAYING, MUSIC_PAUSED } music_state_t;

#define MUSIC_VOLUME_STEP 5     /* 音量のボタン 1 回の変化（0〜100 のうち） */

/* dir：曲のフォルダ。mixer：音量を変える ALSA のコントロール。volume：0〜100。曲はまだ探さない */
void music_init(const char *dir, const char *mixer, int volume);
/* 曲を探し直す（鳴っていれば止める）。見つけた曲の数を返す */
int music_rescan(void);
void music_shutdown(void);      /* 止めて、曲の並びを捨てる */

/* ボタン。曲の並びが空のときは、探し直してから */
void music_play_pause(void);    /* 止まっていれば鳴らす、鳴っていれば一時停止、一時停止なら続き */
void music_stop(void);          /* 止める（次に鳴らすと、同じ曲の頭から） */
void music_next(void);          /* 次の曲を鳴らす */
void music_prev(void);          /* 3 秒より先なら同じ曲の頭から、そうでなければ前の曲を鳴らす */
void music_volume_step(int delta);
void music_set_volume(int volume);  /* 0〜100（スライダー）。消音は解ける */
void music_mute_toggle(void);

/* ときどき呼ぶ：曲が終わっていたら次の曲へ。表示が変わるようなことが起きたら true */
bool music_poll(void);

music_state_t music_state(void);
int music_count(void);
int music_index(void);              /* いまの曲（0 から）。曲がなければ −1 */
const char *music_title(void);      /* いまの曲のファイル名から拡張子を除いたもの（UTF-8）。曲がなければ "" */
uint32_t music_elapsed_ms(void);    /* いまの曲を鳴らした時間（一時停止の間は進まない） */
int music_volume(void);
bool music_muted(void);
const char *music_dir(void);

/* 音楽のファイルの名前か（拡張子で見る。大文字と小文字は区別しない） */
bool music_is_audio_file(const char *name);

#endif /* SKJAR_MUSIC_H */
