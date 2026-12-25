/*
 * キーを打つと、CM0 がタイプライターのような音を鳴らす（Media タブの「Key sound」）。
 *
 * 音は起動時に計算で作り（録音は使わない）、一時フォルダに .wav で書いておく：
 *   キー  ：活字が紙を打つ音。種類は 3 つ（Clack、Thock、Snap）から選ぶ。それぞれ、少しずつ違う KEYSOUND_VARIANTS 種類から、順不同に選ぶ
 *   Enter ：キーの音に続けて、行の終わりのベル「チーン」
 *   知らせ ：ベルだけ（余韻は Enter より長い）。ポモドーロの区切りが終わったとき。Key sound が切でも鳴る
 * 鳴らすのは platform_audio_click（Linux は aplay、Windows は PlaySound）。音量は Media タブの音量。
 * どのキーかは RP2040 が知らせない（docs/protocol.md の ACT。Enter だけ ACT,ENT）ので、音の違いは Enter だけ。
 */
#ifndef SKJAR_KEYSOUND_H
#define SKJAR_KEYSOUND_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#define KEYSOUND_STYLES 3       /* 音の種類：0 Clack（中くらい）、1 Thock（低くて重い）、2 Snap（高くて乾いた） */
#define KEYSOUND_VARIANTS 4
#define KEYSOUND_RATE 48000     /* 実機の出力（dmix）と同じにして、変換の手間を省く */

/* 音を作って、一時フォルダに書く。書けたら true（書けなければ、鳴らさないだけ） */
bool keysound_init(void);
void keysound_cleanup(void);    /* 書いたファイルを消す */

void keysound_set_style(int style);     /* 鳴らす音の種類（0〜KEYSOUND_STYLES−1。初期値 0） */
void keysound_key(void);        /* キーが押された */
void keysound_enter(void);      /* Enter が押された */
void keysound_chime(void);      /* 知らせのベル（音の種類によらない） */

/* 種類 style の音を作る（テストと、確認用に書き出すとき）。variant が 0〜KEYSOUND_VARIANTS−1 ならキー、−1 なら Enter。
 * モノラル 16 ビットのサンプルを out に入れて、数を返す（max より長くはしない） */
size_t keysound_render(int style, int variant, int16_t *out, size_t max);
size_t keysound_render_chime(int16_t *out, size_t max);     /* 知らせのベル */

#endif /* SKJAR_KEYSOUND_H */
