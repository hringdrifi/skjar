/*
 * skjar-rogue の音。音声のファイルはなく、効果音は起動のときに式から作り、洞窟の音はその場で作る。
 *
 * 効果音：snd_open で 1 つずつ波形を作っておき、snd_play で高さ・左右・遅れを変えて重ねる（同時に 24 個まで）。
 *   全体に、洞窟の響き（左右で長さの違うこだま）を少し足す。
 * 洞窟の音：低い風と、ときどき落ちる水滴。火鉢や溶岩が見えていると、近さに合わせて、はぜる音と泡の音が入る。
 * 出すのは software/common/src/audio_out.c（48 kHz ステレオ）。音が出せなくても、ゲームはそのまま動く。
 */
#ifndef ROGUE_SOUND_H
#define ROGUE_SOUND_H

#include <stdbool.h>
#include <stdint.h>

#define SND_RATE 48000

typedef enum {
    SND_STEP, SND_SPLASH, SND_SWING, SND_HIT, SND_KILL, SND_HURT, SND_GOLD, SND_ITEM, SND_HEAL, SND_GLOW,
    SND_LEVEL, SND_TELEPORT, SND_FOUND, SND_DIE, SND_WIN, SND_STEAL, SND_DRINK, SND_READ, SND_EAT, SND_EQUIP,
    SND_DROP, SND_DRIP, SND_COUNT
} snd_id_t;

/* 波形を作って、鳴らし始める。device は aplay の -D（NULL なら既定）。音が出せなければ false */
bool snd_open(const char *device);
void snd_close(void);

/* pitch：高さ（1 が元のまま）、pan：-1（左）〜 1（右）、gain：大きさ（1 が元のまま）。
 * snd_open の前なら何もしない */
void snd_play(snd_id_t id, float pitch, float pan, float gain, int delay_ms);

/* まわりの音の強さ（0〜1）。火鉢と溶岩は、近いほど大きくする */
void snd_ambience(float wind, float fire, float lava);

void snd_set_on(bool on);

/* ---- テストから直接呼ぶ ---- */
void snd_prepare(void);                                 /* 波形だけ作る（鳴らさない） */
const int16_t *snd_wave(snd_id_t id, int *frames);
void snd_render(int16_t *stereo, int frames);           /* 鳴らす側のスレッドが呼ぶもの */

#endif /* ROGUE_SOUND_H */
