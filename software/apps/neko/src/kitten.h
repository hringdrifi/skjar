/*
 * 部屋でくつろぐドット絵の子猫（LVGL を使わない）。
 *
 * 放っておくと、座る・歩く・毛づくろい・ごはん・ベッドで寝る を気ままに繰り返す。
 * kitten_meow（キーが押された）で、こちらを向いて鳴く。しぐさと吹き出しは押すたびに変わる。
 * kitten_hiss（Enter）で、毛を逆立てて威嚇する。寝ていても起きる。
 * 音（ears.c が聞き分ける）にも反応する：呼ぶと振り向き、手を叩くと「!」、続けて叩くと寄って来る。
 * 大きな音には跳び上がって驚き、部屋の遠い方へ逃げる。
 */
#ifndef SKJAR_KITTEN_H
#define SKJAR_KITTEN_H

#include <stdbool.h>
#include <stdint.h>

void kitten_init(uint32_t seed, uint32_t now_ms);

/* 定期的に呼ぶ（50 ms ごとくらい）。night は、夜（寝に行きやすくなる） */
void kitten_tick(uint32_t now_ms, bool night);

void kitten_meow(uint32_t now_ms);
void kitten_hiss(uint32_t now_ms);
/* 呼ばれた（声）：振り向いて「?」。寝ていれば起きる。ときどき鳴いて返事をする（kitten_reply_due） */
void kitten_hear_call(uint32_t now_ms);
/* 手を叩いた：「!」とこちらを見る。count（続けて叩いた数）が 2 以上なら、部屋の真ん中まで来て見上げる */
void kitten_hear_clap(int count, uint32_t now_ms);
/* 大きな音：跳び上がって驚き、部屋の遠い方へ逃げて、しばらく用心して見る */
void kitten_startle(uint32_t now_ms);
/* 鳴いて返事をする時刻になったら true（1 回だけ）。呼んだ側が鳴き声を出して kitten_meow を呼ぶ */
bool kitten_reply_due(uint32_t now_ms);
/* 床の x（部屋のドット）まで歩かせる（画面を叩いたとき） */
void kitten_walk_to(int x, uint32_t now_ms);
/* 部屋の点（x, y）が子猫の上か */
bool kitten_hit(int x, int y);

/* 部屋の絵 fb（ROOM_W × ROOM_H、0x00RRGGBB）に、子猫と吹き出しを描く */
void kitten_draw(uint32_t *fb, uint32_t now_ms);
/* 威嚇している最中か（部屋を赤くする） */
bool kitten_hissing(void);

/* 確認用：決まった姿にする（"sit" "meow" "wink" "paw" "walk" "groom" "eat" "sleep" "hiss"
 * "look" "startle" "flee"）。
 * 知らない名前なら false */
bool kitten_pose(const char *name, uint32_t now_ms);

/* 紹介の動画用：台本どおりに動かす。on のあいだ、子猫は自分では次のことを決めない
 * （座る・ごはん・毛づくろい・寝る は、次の kitten_cue まで続く。鳴く・威嚇は終われば座る） */
void kitten_set_scripted(bool on);
/* 台本の 1 つ："sit"（その場で座る）、"walk"（x まで歩いて座る）、"eat"（器まで歩いて食べる）、
 * "groom"（毛づくろい）、"sleep"（ベッドまで歩いて寝る）。知らない名前なら false */
bool kitten_cue(const char *what, int x, uint32_t now_ms);

#endif /* SKJAR_KITTEN_H */
