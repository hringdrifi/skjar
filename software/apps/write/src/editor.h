/*
 * skjar-write の画面：文章の編集、日本語の入力（ローマ字 → かな → 漢字）、ファイルを開く・保存する。
 * 表示は layout.c、変換は kkc.c、文書の中身は text.c。
 */
#ifndef SKJAR_WRITE_EDITOR_H
#define SKJAR_WRITE_EDITOR_H

#include <stdint.h>

#include "lvgl.h"

typedef struct {
    const char *data_dir;   /* 設定（write.conf）と覚えた候補（write-learn.txt）のフォルダ。NULL なら読み書きしない */
    const char *docs_dir;   /* 文書のフォルダ。NULL なら write.conf の dir=、なければホームの Documents */
    const char *dict_path;  /* SKK の辞書。NULL なら write.conf の dict=、なければ決まった場所を探す */
    const char *font_path;  /* 日本語のフォント。NULL なら write.conf の font=、なければ決まった場所を探す */
    const char *open_path;  /* 開く文書。NULL なら、前に開いていた文書（なければ新しい文書） */
    int font_px;            /* 本文の字の大きさ。0 なら write.conf の size=、なければ 26 */
} editor_options_t;

void editor_create(lv_obj_t *parent, const editor_options_t *opt, void (*quit)(void));
/* 定期的に呼ぶ（10 ms ごとくらい）：キーを読む、お知らせを消す */
void editor_poll(void);
/* キーを 1 つ渡す（keys_source.h のキー。確認用の画面の写しで、決まった打ち方をするときにも使う） */
void editor_key(uint32_t key);
/* 終わるとき：設定と覚えた候補を書く */
void editor_close(void);

#endif /* SKJAR_WRITE_EDITOR_H */
