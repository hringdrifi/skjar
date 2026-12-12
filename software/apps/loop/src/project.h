/*
 * skjar-loop のプロジェクト（パターン、テンポ、スウィング、トラックの音量・ミュート・音色、サンプルのファイル）を
 * テキストのファイルに保存する・読む。LVGL を使わない（テストする）。
 *
 * 1 行に 1 つ `名前=値`。知らない行は飛ばす。
 *   selected=0
 *   patternA.length=16
 *   tempo=112
 *   swing=54
 *   track1.sound=0                  （音色のパラメーターより先に書く）
 *   patternA.track1=15             （トラックの周期。省略時はパターンの長さ）
 *   patternA.1.1=1,60,127,0,100,1,0,0,0,0,0,0,0,0,0,0
 *   発音、音程、強さ、ゲート、確率、連打、タイミング、周回条件、音源、ロックのビット列、値4個、スライス番号、コード
 *   track1.volume=80
 *   track1.mute=0
 *   track1.fx=0,0,0,0,0,0          （ローパス、ハイパス、歪み、ディレイ、リバーブ、パン）
 *   track1.tune=50                     （音色のパラメーター。名前は engine.h の表を小文字にしたもの）
 *   track5.trim=1200,24000
 *   track5.choke=1
 *   track5.sample=/home/pi/Recordings/loop-20261212-101500.wav
 *
 * サンプルの中身は保存しない（ファイルの場所だけ）。読んだあと、呼んだ側が sample_load_wav で読む。
 */
#ifndef SKJAR_LOOP_PROJECT_H
#define SKJAR_LOOP_PROJECT_H

#include <stdbool.h>

#include "engine.h"

#define PROJECT_PATH_MAX 512

typedef char project_paths_t[ENGINE_TRACKS][PROJECT_PATH_MAX];

/* 書けたら true */
bool project_save(const char *file, const engine_t *e, project_paths_t paths);
/* 読めたら true（ファイルがなければ false で、e と paths は変えない）。サンプルは読まない */
bool project_load(const char *file, engine_t *e, project_paths_t paths);

#endif /* SKJAR_LOOP_PROJECT_H */
