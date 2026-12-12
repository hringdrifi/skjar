/*
 * skjar-agent の画面。PC で動く Claude Code と Codex を、SKJÁR から使う（software/apps/agent/）。
 *
 * 2 つの画面を行き来する：
 *   一覧：PC にあるセッションを新しい順に並べる。Claude と Codex を切り替え、選んで続きから再開するか、
 *         選んだセッションと同じフォルダで新しく始める。
 *   会話：やり取りを上から下へ並べ、下の欄に打って送る。応答は届いた分から出す。コマンドの実行や
 *         ファイルの変更の承認を求められたら、右に出る枠で許可・拒否を答える。
 *
 * キー（物理キー。画面のボタンでも同じことができる）：
 *   一覧：↑ ↓ 選ぶ、Enter 開く、N 新しいセッション、Tab Claude / Codex、R 読み直す、Esc 終わる
 *   会話：文字と Backspace、← → カーソル、Enter 送る、↑ ↓ 会話を上下に送る、
 *         Esc ターンの途中なら止める・そうでなければ一覧へ
 *   承認：Y 許可、S このセッションでは聞かない、N 拒否
 *
 * Ctrl+Space で英数と日本語を切り替える。変換中の Enter は確定だけ。表示は日本語も出す（フォントを起動時に読む）。
 */
#ifndef SKJAR_AGENT_VIEW_H
#define SKJAR_AGENT_VIEW_H

#include <stdint.h>

#include "agent_link.h"
#include "lvgl.h"

/* 画面（1920 × 480）いっぱいに作る。bridge_command はブリッジを起動するコマンド（NULL なら起動しない。
 * 確認用）。font_path は日本語のフォント（NULL なら決まった場所を探す）。quit は終わるときに呼ぶ */
void agent_view_create(lv_obj_t *screen, const char *bridge_command, const char *font_path, void (*quit)(void));

/* 定期的に呼ぶ（10 ms ごとくらい） */
void agent_view_poll(void);

/* 確認用（agent_main.c の --snapshot）：ブリッジの代わりに行を渡す、キーを打ったことにする */
void agent_view_demo_line(const char *line);
void agent_view_demo_key(uint32_t key);

#endif /* SKJAR_AGENT_VIEW_H */
