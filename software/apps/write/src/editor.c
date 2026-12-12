#include "editor.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "dict.h"
#include "editor_priv.h"
#include "keys_source.h"
#include "markdown.h"
#include "platform.h"

#define DOC_MAX_BYTES   (8u * 1024u * 1024u)
#define DEFAULT_PX      26
#define MESSAGE_MS      5000

editor_state_t E;

static void (*quit_cb)(void);
static bool confirm_overwrite;      /* 確認が「上書きするか」のもの（そうでなければ「保存していない」） */

/* write.conf の中身（手で書く項目も、書き戻すために覚えておく） */
static char data_dir[900];
static char cfg_last[1024];
static char cfg_dir[900];
static char cfg_font[900];
static char cfg_dict[900];
static int cfg_size;
static bool japanese_font;

static lv_obj_t *lbl_name;
static lv_obj_t *lbl_info;
static lv_obj_t *lbl_ime;
static lv_obj_t *lbl_dict;
static lv_obj_t *lbl_msg;
static lv_obj_t *tools[4];

static void refresh(bool show_cursor);
static void do_action(pending_t act);

/* ---- お知らせ ---- */

static void set_message(bool error, const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(E.message, sizeof E.message, fmt, ap);
    va_end(ap);
    E.message_error = error;
    E.message_ms = lv_tick_get();
    if (error)
        fprintf(stderr, "write: %s\n", E.message);
}

/* ---- 設定のファイル ---- */

static void config_path(char *out, size_t size, const char *name)
{
    snprintf(out, size, "%s%s%s", data_dir, file_sep(), name);
}

static void config_load(void)
{
    char path[1024];
    char *data = NULL;
    size_t len = 0;
    if (!data_dir[0])
        return;
    config_path(path, sizeof path, "write.conf");
    if (!file_read_all(path, &data, &len, 65536))
        return;
    char *line = data;
    while (line && *line) {
        char *next = strchr(line, '\n');
        if (next)
            *next++ = '\0';
        line[strcspn(line, "\r")] = '\0';
        char *eq = strchr(line, '=');
        if (eq && line[0] != '#') {
            *eq = '\0';
            const char *v = eq + 1;
            if (strcmp(line, "last") == 0) snprintf(cfg_last, sizeof cfg_last, "%s", v);
            else if (strcmp(line, "dir") == 0) snprintf(cfg_dir, sizeof cfg_dir, "%s", v);
            else if (strcmp(line, "font") == 0) snprintf(cfg_font, sizeof cfg_font, "%s", v);
            else if (strcmp(line, "dict") == 0) snprintf(cfg_dict, sizeof cfg_dict, "%s", v);
            else if (strcmp(line, "size") == 0) cfg_size = atoi(v);
            else if (strcmp(line, "ime") == 0) E.ime_on = atoi(v) != 0;
        }
        line = next;
    }
    free(data);
}

static void config_save(void)
{
    char path[1024];
    char text[4200];
    if (!data_dir[0])
        return;
    file_make_dirs(data_dir);
    config_path(path, sizeof path, "write.conf");
    int n = snprintf(text, sizeof text, "last=%s\nime=%d\n", E.path, E.ime_on ? 1 : 0);
    if (cfg_dir[0])
        n += snprintf(text + n, sizeof text - (size_t)n, "dir=%s\n", cfg_dir);
    if (cfg_font[0])
        n += snprintf(text + n, sizeof text - (size_t)n, "font=%s\n", cfg_font);
    if (cfg_dict[0])
        n += snprintf(text + n, sizeof text - (size_t)n, "dict=%s\n", cfg_dict);
    if (cfg_size)
        n += snprintf(text + n, sizeof text - (size_t)n, "size=%d\n", cfg_size);
    file_write_all(path, text, (size_t)n);
}

static void learn_save(void)
{
    char path[1024];
    if (!data_dir[0] || E.kkc.anthy)
        return;
    file_make_dirs(data_dir);
    config_path(path, sizeof path, "write-learn.txt");
    kkc_learn_save(&E.kkc, path);
}

/* ---- 辞書 ---- */

static void load_dict(const char *path)
{
    char mine[1024];
    const char *candidates[8];
    int n = 0;
    if (path && path[0]) {
        candidates[n++] = path;
    } else {
        if (data_dir[0]) {
            config_path(mine, sizeof mine, "SKK-JISYO.L");
            candidates[n++] = mine;
        }
#if !defined(_WIN32)
        candidates[n++] = "/usr/share/skk/SKK-JISYO.L";     /* apt install skkdic */
        candidates[n++] = "/usr/share/skk/SKK-JISYO.ML";
        candidates[n++] = "/usr/share/skk/SKK-JISYO.M";
        candidates[n++] = "/usr/share/skk/SKK-JISYO.S";
#endif
    }
    for (int i = 0; i < n && !E.dict; i++) {
        E.dict = dict_load(candidates[i]);
        if (E.dict)
            fprintf(stderr, "write: dictionary %s (%u entries)\n", candidates[i], (unsigned)dict_count(E.dict));
    }
    if (!E.dict)
        fprintf(stderr, "write: no SKK dictionary found (kana only). Install skkdic or pass --dict\n");
}

/* ---- 日本語の入力 ---- */

/* 入力中の文字（未確定）を out に作る。変換中は、選んでいる文節の位置も返す */
static size_t build_composing(char *out, size_t size, size_t *focus_off, size_t *focus_len)
{
    size_t n = 0;
    *focus_off = *focus_len = 0;
    out[0] = '\0';
    if (E.ime == IME_PRE) {
        n = (size_t)snprintf(out, size, "%s%s", E.pre, E.roma.pending);
    } else if (E.ime == IME_CONV) {
        for (int i = 0; i < E.kkc.nseg; i++) {
            const kkc_seg_t *s = &E.kkc.seg[i];
            if (s->count == 0)
                continue;
            size_t len = strlen(s->cand[s->sel]);
            if (n + len + 1 > size)
                break;
            if (i == E.kkc.focus) {
                *focus_off = n;
                *focus_len = len;
            }
            memcpy(out + n, s->cand[s->sel], len);
            n += len;
        }
        out[n] = '\0';
    }
    return n < size ? n : size - 1;
}

static bool has_selection(void)
{
    return E.cursor != E.anchor;
}

/* 文書の、選んでいるところ（なければカーソルの位置）を s に置き換える */
static void insert_text(const char *s, size_t len)
{
    size_t a = E.cursor < E.anchor ? E.cursor : E.anchor;
    size_t b = E.cursor < E.anchor ? E.anchor : E.cursor;
    if (E.doc.len - (b - a) + len > DOC_MAX_BYTES) {
        set_message(true, "The document is too large");
        return;
    }
    if (text_replace(&E.doc, a, b - a, s, len, E.cursor, a + len))
        E.cursor = E.anchor = a + len;
    E.want_x = -1;
    E.bias_left = false;
}

/* 確定した文字を、文書か入力欄に入れる */
static void commit_text(const char *s, size_t len)
{
    if (len == 0)
        return;
    if (E.mode == MODE_PROMPT) {
        size_t have = strlen(E.prompt);
        if (have + len + 1 <= sizeof E.prompt) {
            memcpy(E.prompt + have, s, len);
            E.prompt[have + len] = '\0';
        }
    } else if (E.mode == MODE_EDIT) {
        insert_text(s, len);
    }
}

static void ime_reset(void)
{
    E.ime = IME_NONE;
    E.pre[0] = '\0';
    romaji_reset(&E.roma);
    kkc_clear(&E.kkc);
    E.cand_shown = false;
}

/* 入力中の文字を、見えているとおりに確定する */
static void ime_commit(void)
{
    char out[COMPOSE_MAX];
    size_t n = 0;
    if (E.ime == IME_PRE) {
        char tail[16];
        romaji_flush(&E.roma, tail, sizeof tail);
        n = (size_t)snprintf(out, sizeof out, "%s%s", E.pre, tail);
    } else if (E.ime == IME_CONV) {
        n = kkc_result(&E.kkc, out, sizeof out);
        if (data_dir[0])  /* --snapshot では学習しない */
            kkc_commit(&E.kkc);
    }
    ime_reset();
    commit_text(out, n);
}

static void pre_append(const char *s)
{
    size_t have = strlen(E.pre);
    size_t len = strlen(s);
    if (have + len + 8 < sizeof E.pre)
        memcpy(E.pre + have, s, len + 1);
}

/* 行の頭の、Markdown の記号を打つところか（そこでは、かなモードでも記号をそのまま入れる） */
static bool at_markdown_prefix(uint32_t k)
{
    if (strchr("-.>*+#)", (int)k) == NULL)
        return false;
    size_t ls = text_line_start(&E.doc, E.cursor);
    for (size_t i = ls; i < E.cursor; i++) {
        if (strchr(" \t#>-*+.0123456789", E.doc.data[i]) == NULL)
            return false;
    }
    return true;
}

/* 日本語の入力がキーを使ったら true */
static bool ime_key(uint32_t k, bool ctrl, bool shift)
{
    if (ctrl && (k == ' ' || k == 'j')) {
        ime_commit();
        E.ime_on = !E.ime_on;
        return true;
    }
    bool printable = !ctrl && k >= 0x20 && k <= 0x7E;

    if (E.ime == IME_CONV) {
        if (ctrl) {
            ime_commit();
            return false;
        }
        const kkc_seg_t *seg = &E.kkc.seg[E.kkc.focus];
        switch (k) {
        case ' ':
        case KEYS_DOWN:
            kkc_select(&E.kkc, 1);
            E.cand_shown = true;
            return true;
        case KEYS_UP:
            kkc_select(&E.kkc, -1);
            E.cand_shown = true;
            return true;
        case KEYS_PGDN:
        case KEYS_PGUP: {
            int to = seg->sel + (k == KEYS_PGDN ? 9 : -9);
            kkc_pick(&E.kkc, to < 0 ? 0 : to >= seg->count ? seg->count - 1 : to);
            E.cand_shown = true;
            return true;
        }
        case KEYS_LEFT:
        case KEYS_RIGHT:
            if (shift)
                kkc_resize(&E.kkc, k == KEYS_RIGHT ? 1 : -1);
            else
                kkc_focus(&E.kkc, k == KEYS_RIGHT ? 1 : -1);
            E.cand_shown = true;
            return true;
        case KEYS_TAB:
            kkc_focus(&E.kkc, shift ? -1 : 1);
            E.cand_shown = true;
            return true;
        case KEYS_ENTER:
            ime_commit();
            return true;
        case KEYS_ESC:
        case KEYS_BACKSPACE:
            /* 変換をやめて、かなに戻る */
            kkc_clear(&E.kkc);
            E.ime = IME_PRE;
            E.cand_shown = false;
            return true;
        default:
            break;
        }
        if (E.cand_shown && k >= '1' && k <= '9') {
            int index = seg->sel / 9 * 9 + (int)(k - '1');
            if (index < seg->count) {
                kkc_pick(&E.kkc, index);
                E.cand_shown = true;
                if (E.kkc.focus + 1 < E.kkc.nseg)
                    kkc_focus(&E.kkc, 1);
                else
                    ime_commit();
            }
            return true;
        }
        if (!printable)
            return true;
        /* 次の字を打った：確定して、その字から続ける */
        ime_commit();
    }

    if (E.ime == IME_PRE) {
        if (ctrl) {
            if (k == 'k') {
                /* カタカナで確定 */
                char tail[16], kata[COMPOSE_MAX];
                romaji_flush(&E.roma, tail, sizeof tail);
                pre_append(tail);
                size_t n = kana_to_katakana(E.pre, strlen(E.pre), kata, sizeof kata);
                ime_reset();
                commit_text(kata, n);
                return true;
            }
            ime_commit();
            return false;
        }
        if (printable && k != ' ') {
            char out[16];
            romaji_feed(&E.roma, (char)k, out, sizeof out);
            pre_append(out);
            return true;
        }
        switch (k) {
        case ' ':
        case KEYS_DOWN: {
            char tail[16];
            romaji_flush(&E.roma, tail, sizeof tail);
            pre_append(tail);
            if (kkc_convert(&E.kkc, E.pre))
                E.ime = IME_CONV;
            E.cand_shown = E.ime == IME_CONV;
            break;
        }
        case KEYS_ENTER:
            ime_commit();
            break;
        case KEYS_ESC:
            ime_reset();
            break;
        case KEYS_BACKSPACE:
            if (!romaji_backspace(&E.roma)) {
                size_t n = strlen(E.pre);
                while (n > 0 && ((unsigned char)E.pre[--n] & 0xC0) == 0x80)
                    ;
                E.pre[n] = '\0';
            }
            if (!E.pre[0] && !E.roma.pending[0])
                ime_reset();
            break;
        default:
            break;      /* 矢印などは、入力中は使わない */
        }
        return true;
    }

    if (!E.ime_on || !printable || E.mode == MODE_CONFIRM || E.mode == MODE_OPEN)
        return false;
    if (k >= 'a' && k <= 'z') {
        char out[16];
        E.ime = IME_PRE;
        E.pre[0] = '\0';
        romaji_reset(&E.roma);
        romaji_feed(&E.roma, (char)k, out, sizeof out);
        pre_append(out);
        if (E.mode == MODE_EDIT && has_selection())
            insert_text("", 0);     /* 選んでいるところは、打った字で置き換える */
        return true;
    }
    if (k == ' ' || (k >= '0' && k <= '9') || (k >= 'A' && k <= 'Z'))
        return false;
    if (E.mode == MODE_EDIT && at_markdown_prefix(k))
        return false;
    /* 記号：句読点やかっこは全角にして、すぐ入れる */
    romaji_t tmp;
    char out[16];
    romaji_reset(&tmp);
    romaji_feed(&tmp, (char)k, out, sizeof out);
    commit_text(out, strlen(out));
    return true;
}

/* ---- ファイル ---- */

static const char *base_name(const char *path)
{
    const char *a = strrchr(path, '/');
    const char *b = strrchr(path, '\\');
    const char *p = a > b ? a : b;
    return p ? p + 1 : path;
}

static void new_document(void)
{
    text_set(&E.doc, "", 0);
    E.cursor = E.anchor = 0;
    E.scroll_y = 0;
    E.path[0] = '\0';
    E.want_x = -1;
}

static bool load_file(const char *path)
{
    char *data = NULL;
    size_t len = 0;
    if (!file_read_all(path, &data, &len, DOC_MAX_BYTES)) {
        set_message(true, "Cannot open %s", base_name(path));
        return false;
    }
    /* UTF-8 の BOM は落とす */
    size_t skip = len >= 3 && memcmp(data, "\xEF\xBB\xBF", 3) == 0 ? 3 : 0;
    text_set(&E.doc, data + skip, len - skip);
    free(data);
    E.cursor = E.anchor = 0;
    E.scroll_y = 0;
    E.want_x = -1;
    snprintf(E.path, sizeof E.path, "%s", path);
    set_message(false, "Opened %s", base_name(path));
    return true;
}

static bool save_to(const char *path)
{
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", path);
    char *a = strrchr(dir, '/');
    char *b = strrchr(dir, '\\');
    char *sep = a > b ? a : b;
    if (sep) {
        *sep = '\0';
        file_make_dirs(dir);
    }
    if (!file_write_all(path, E.doc.data, E.doc.len)) {
        set_message(true, "Cannot save %s", base_name(path));
        return false;
    }
    if (path != E.path)
        snprintf(E.path, sizeof E.path, "%s", path);
    text_mark_saved(&E.doc);
    set_message(false, "Saved %s", base_name(E.path));
    config_save();
    learn_save();
    return true;
}

/* 名前を付けて保存の入力欄を出す。名前の初めの案は、最初の行（見出し）から */
static void open_save_as(void)
{
    E.mode = MODE_PROMPT;
    E.prompt_kind = PROMPT_SAVE_AS;
    E.prompt[0] = '\0';
    if (E.path[0]) {
        snprintf(E.prompt, sizeof E.prompt, "%s", base_name(E.path));
        return;
    }
    size_t le = text_line_end(&E.doc, 0);
    md_line_t ml = md_classify(E.doc.data, le, false);
    size_t n = 0;
    for (size_t i = (size_t)ml.marker_len; i < le && n < 60; i++) {
        char c = E.doc.data[i];
        if (strchr("/\\:*?\"<>|\t", c) != NULL)
            continue;
        /* 60 バイトを超えるところで、字の途中で切らない */
        if (n >= 48 && ((unsigned char)c & 0xC0) != 0x80)
            break;
        E.prompt[n++] = c;
    }
    while (n > 0 && E.prompt[n - 1] == ' ')
        n--;
    E.prompt[n] = '\0';
    if (n == 0) {
        time_t now = time(NULL);
        struct tm tm;
        platform_localtime(now, &tm);
        strftime(E.prompt, sizeof E.prompt, "note-%Y%m%d-%H%M", &tm);
    }
}

static void save(void)
{
    if (E.path[0]) {
        if (save_to(E.path))
            do_action(E.pending);
        else
            E.pending = ACT_NONE;
    } else {
        open_save_as();
    }
}

static void accept_save_as(void)
{
    char name[300];
    size_t n = 0;
    for (const char *p = E.prompt; *p && n < sizeof name - 8; p++) {
        if (strchr("/\\:*?\"<>|", *p) == NULL)
            name[n++] = *p;
    }
    while (n > 0 && name[n - 1] == ' ')
        n--;
    name[n] = '\0';
    if (n == 0)
        return;
    bool has_ext = (n > 3 && strcmp(name + n - 3, ".md") == 0) || (n > 4 && strcmp(name + n - 4, ".txt") == 0);
    snprintf(E.pending_path, sizeof E.pending_path, "%s%s%s%s", E.docs_dir, file_sep(), name, has_ext ? "" : ".md");
    E.mode = MODE_EDIT;
    if (file_exists(E.pending_path) && strcmp(E.pending_path, E.path) != 0) {
        E.mode = MODE_CONFIRM;
        confirm_overwrite = true;
        snprintf(E.prompt, sizeof E.prompt, "%s already exists.      Y: overwrite      Esc: cancel",
                 base_name(E.pending_path));
        return;
    }
    if (save_to(E.pending_path))
        do_action(E.pending);
    else
        E.pending = ACT_NONE;
}

static void do_action(pending_t act)
{
    char path[1024];
    E.pending = ACT_NONE;
    E.mode = MODE_EDIT;
    switch (act) {
    case ACT_QUIT:
        if (quit_cb)
            quit_cb();
        break;
    case ACT_NEW:
        new_document();
        break;
    case ACT_OPEN:
        if (E.pending_file >= 0 && E.pending_file < E.file_count) {
            snprintf(path, sizeof path, "%s%s%s", E.docs_dir, file_sep(), E.files[E.pending_file].name);
            load_file(path);
        }
        break;
    default:
        break;
    }
}

/* 保存していない変更があれば確かめてから、act をする */
static void request_action(pending_t act)
{
    ime_commit();
    if (text_modified(&E.doc)) {
        E.pending = act;
        E.mode = MODE_CONFIRM;
        confirm_overwrite = false;
        snprintf(E.prompt, sizeof E.prompt, "Unsaved changes.      S: save      D: discard      Esc: cancel");
    } else {
        do_action(act);
    }
}

static void open_file_list(void)
{
    ime_commit();
    file_make_dirs(E.docs_dir);
    E.file_count = file_list_documents(E.docs_dir, E.files, FILES_MAX);
    if (E.file_count < 0) {
        E.file_count = 0;
        set_message(true, "Cannot read %s", E.docs_dir);
    }
    E.file_sel = 0;
    E.mode = MODE_OPEN;
}

/* ---- 検索 ---- */

static void find_next(void)
{
    size_t n = strlen(E.prompt);
    if (n == 0)
        return;
    size_t from = E.cursor > E.anchor ? E.cursor : E.anchor;
    const char *hit = from <= E.doc.len ? strstr(E.doc.data + from, E.prompt) : NULL;
    if (!hit)
        hit = strstr(E.doc.data, E.prompt);
    if (!hit) {
        set_message(true, "Not found: %s", E.prompt);
        return;
    }
    E.anchor = (size_t)(hit - E.doc.data);
    E.cursor = E.anchor + n;
    E.want_x = -1;
    E.bias_left = false;
}

/* ---- 編集 ---- */

static void set_cursor(size_t pos, bool extend)
{
    E.cursor = pos > E.doc.len ? E.doc.len : pos;
    if (!extend)
        E.anchor = E.cursor;
    E.bias_left = false;
    text_break_undo(&E.doc);
}

static void move_lines(int delta, bool extend)
{
    if (E.line_count == 0)
        return;
    int line = layout_line_of(E.cursor, E.bias_left);
    int want = E.want_x >= 0 ? E.want_x : layout_x_of(line, E.cursor);
    int target = line + delta;
    if (target < 0) {
        set_cursor(0, extend);
    } else if (target >= E.line_count) {
        set_cursor(E.doc.len, extend);
    } else {
        size_t pos = layout_pos_at(target, want);
        set_cursor(pos, extend);
        E.bias_left = pos == E.lines[target].end && target + 1 < E.line_count && !E.lines[target + 1].first;
    }
    E.want_x = want;
}

static void delete_selection_or(size_t a, size_t b)
{
    if (has_selection()) {
        insert_text("", 0);
        return;
    }
    if (a == b)
        return;
    if (text_replace(&E.doc, a, b - a, "", 0, E.cursor, a))
        E.cursor = E.anchor = a;
    E.want_x = -1;
    E.bias_left = false;
}

static void copy_selection(void)
{
    if (!has_selection())
        return;
    size_t a = E.cursor < E.anchor ? E.cursor : E.anchor;
    size_t b = E.cursor < E.anchor ? E.anchor : E.cursor;
    char *p = malloc(b - a + 1);
    if (!p)
        return;
    memcpy(p, E.doc.data + a, b - a);
    p[b - a] = '\0';
    free(E.clip);
    E.clip = p;
    E.clip_len = b - a;
}

/* 選んでいるところを記号で囲む（太字の ** など）。選んでいなければ、記号を入れて間にカーソルを置く */
static void wrap_selection(const char *mark)
{
    size_t m = strlen(mark);
    size_t a = E.cursor < E.anchor ? E.cursor : E.anchor;
    size_t b = E.cursor < E.anchor ? E.anchor : E.cursor;
    size_t n = b - a;
    char *buf = malloc(n + 2 * m + 1);
    if (!buf)
        return;
    memcpy(buf, mark, m);
    memcpy(buf + m, E.doc.data + a, n);
    memcpy(buf + m + n, mark, m);
    text_break_undo(&E.doc);
    insert_text(buf, n + 2 * m);
    free(buf);
    if (n == 0)
        E.cursor = E.anchor = a + m;
    text_break_undo(&E.doc);
}

/* Enter：箇条書き・番号つき・引用の行では、次の行に同じ記号を付ける。記号だけの行なら、記号を消す */
static void enter_key(void)
{
    size_t ls = text_line_start(&E.doc, E.cursor);
    size_t le = text_line_end(&E.doc, E.cursor);
    md_line_t ml = md_classify(E.doc.data + ls, le - ls, false);
    int current = layout_line_of(E.cursor, E.bias_left);
    size_t task = E.line_count && E.lines[current].kind == MD_BULLET ? md_task(E.doc.data + ls, le - ls) : 0;
    bool list = ml.kind == MD_BULLET || ml.kind == MD_NUMBER || ml.kind == MD_QUOTE;
    text_break_undo(&E.doc);
    if (!list || has_selection() || E.cursor < ls + (size_t)ml.marker_len || (task && E.cursor < ls + task + 2)) {
        insert_text("\n", 1);
    } else if (le - ls == (size_t)ml.marker_len || (task && le - ls <= task + 3)) {
        E.anchor = ls;
        E.cursor = le;
        insert_text("", 0);
    } else {
        char next[64];
        int n;
        if (task) {
            n = snprintf(next, sizeof next, "\n%.*s[ ] ", ml.marker_len > 40 ? 40 : ml.marker_len, E.doc.data + ls);
        } else if (ml.kind == MD_NUMBER) {
            const char *num = E.doc.data + ls + ml.indent;
            char delim = E.doc.data[ls + (size_t)ml.marker_len - 2];
            n = snprintf(next, sizeof next, "\n%.*s%d%c ", ml.indent, E.doc.data + ls, atoi(num) + 1, delim);
        } else {
            n = snprintf(next, sizeof next, "\n%.*s", ml.marker_len > 40 ? 40 : ml.marker_len, E.doc.data + ls);
        }
        if (n > 0 && (size_t)n < sizeof next) insert_text(next, (size_t)n);
    }
    text_break_undo(&E.doc);
}

/* Tab：箇条書きの行は 1 段下げる（Shift で上げる）。ほかは字下げ（かなモードは全角の空白 1 つ） */
static void tab_key(bool shift)
{
    size_t ls = text_line_start(&E.doc, E.cursor);
    size_t le = text_line_end(&E.doc, E.cursor);
    md_line_t ml = md_classify(E.doc.data + ls, le - ls, false);
    text_break_undo(&E.doc);
    if (shift) {
        size_t n = ml.indent >= 2 ? 2 : (size_t)ml.indent;
        if (n && text_replace(&E.doc, ls, n, "", 0, E.cursor, E.cursor - n)) {
            E.cursor = E.cursor - ls >= n ? E.cursor - n : ls;
            E.anchor = E.cursor;
        }
    } else if (ml.kind == MD_BULLET || ml.kind == MD_NUMBER) {
        if (text_replace(&E.doc, ls, 0, "  ", 2, E.cursor, E.cursor + 2))
            E.cursor = E.anchor = E.cursor + 2;
    } else if (E.ime_on) {
        insert_text("\xE3\x80\x80", 3);
    } else {
        insert_text("  ", 2);
    }
    text_break_undo(&E.doc);
    E.want_x = -1;
}

/* かなモードでもチェックリストを作れるよう、行頭の記号をまとめて入れる。 */
static void task_key(void)
{
    size_t ls = text_line_start(&E.doc, E.cursor);
    size_t le = text_line_end(&E.doc, E.cursor);
    md_line_t ml = md_classify(E.doc.data + ls, le - ls, false);
    size_t task = md_task(E.doc.data + ls, le - ls);
    if (task) {
        editor_toggle_task(ls + task);
        return;
    }
    bool bullet = ml.kind == MD_BULLET;
    size_t pos = ls + (size_t)(bullet ? ml.marker_len : ml.indent);
    const char *prefix = bullet ? "[ ] " : "- [ ] ";
    size_t n = strlen(prefix);
    if (E.doc.len + n > DOC_MAX_BYTES) return;
    size_t cursor = (E.cursor < pos ? pos : E.cursor) + n;
    text_break_undo(&E.doc);
    if (text_replace(&E.doc, pos, 0, prefix, n, E.cursor, cursor))
        E.cursor = E.anchor = cursor;
    text_break_undo(&E.doc);
    E.want_x = -1;
}

static void edit_key(uint32_t k, bool ctrl, bool shift)
{
    int line;
    size_t pos;
    if (ctrl) {
        switch (k) {
        case 's':
            if (shift)
                open_save_as();
            else
                save();
            break;
        case 'o': open_file_list(); break;
        case 'n': request_action(ACT_NEW); break;
        case 'q': request_action(ACT_QUIT); break;
        case 'f':
            E.mode = MODE_PROMPT;
            E.prompt_kind = PROMPT_FIND;
            E.prompt[0] = '\0';
            break;
        case 'a':
            E.anchor = 0;
            E.cursor = E.doc.len;
            break;
        case 'c': copy_selection(); break;
        case 'x':
            copy_selection();
            text_break_undo(&E.doc);
            if (has_selection())
                insert_text("", 0);
            break;
        case 'v':
            text_break_undo(&E.doc);
            if (E.clip)
                insert_text(E.clip, E.clip_len);
            text_break_undo(&E.doc);
            break;
        case 'z':
            if (text_undo(&E.doc, &pos))
                E.cursor = E.anchor = pos;
            E.want_x = -1;
            break;
        case 'y':
            if (text_redo(&E.doc, &pos))
                E.cursor = E.anchor = pos;
            E.want_x = -1;
            break;
        case 't': task_key(); break;
        case 'b': wrap_selection("**"); break;
        case 'i': wrap_selection("*"); break;
        case KEYS_HOME: set_cursor(0, shift); E.want_x = -1; break;
        case KEYS_END: set_cursor(E.doc.len, shift); E.want_x = -1; break;
        default: break;
        }
        return;
    }
    switch (k) {
    case KEYS_LEFT:
        if (has_selection() && !shift)
            set_cursor(E.cursor < E.anchor ? E.cursor : E.anchor, false);
        else
            set_cursor(text_prev(&E.doc, E.cursor), shift);
        E.want_x = -1;
        break;
    case KEYS_RIGHT:
        if (has_selection() && !shift)
            set_cursor(E.cursor < E.anchor ? E.anchor : E.cursor, false);
        else
            set_cursor(text_next(&E.doc, E.cursor), shift);
        E.want_x = -1;
        break;
    case KEYS_UP: move_lines(-1, shift); break;
    case KEYS_DOWN: move_lines(1, shift); break;
    case KEYS_PGUP:
    case KEYS_PGDN: {
        int rows = layout_view_h() / E.line_h[F_BODY] - 1;
        move_lines(k == KEYS_PGUP ? -rows : rows, shift);
        break;
    }
    case KEYS_HOME:
        if (E.line_count) {
            line = layout_line_of(E.cursor, E.bias_left);
            set_cursor(E.lines[line].start, shift);
        }
        E.want_x = -1;
        break;
    case KEYS_END:
        if (E.line_count) {
            line = layout_line_of(E.cursor, E.bias_left);
            set_cursor(E.lines[line].end, shift);
            E.bias_left = line + 1 < E.line_count && !E.lines[line + 1].first;
        }
        E.want_x = -1;
        break;
    case KEYS_BACKSPACE:
        delete_selection_or(text_prev(&E.doc, E.cursor), E.cursor);
        break;
    case KEYS_DELETE:
        delete_selection_or(E.cursor, text_next(&E.doc, E.cursor));
        break;
    case KEYS_ENTER:
        enter_key();
        break;
    case KEYS_TAB:
        tab_key(shift);
        break;
    case KEYS_ESC:
        if (has_selection())
            E.anchor = E.cursor;
        else
            request_action(ACT_QUIT);
        break;
    default:
        if (k >= 0x20 && k <= 0x7E) {
            char c = (char)k;
            if (has_selection())
                text_break_undo(&E.doc);
            insert_text(&c, 1);
        }
        break;
    }
}

static void prompt_key(uint32_t k, bool ctrl)
{
    if (ctrl)
        return;
    if (k == KEYS_ESC) {
        E.mode = MODE_EDIT;
        E.pending = ACT_NONE;
    } else if (k == KEYS_ENTER) {
        if (E.prompt_kind == PROMPT_FIND)
            find_next();
        else
            accept_save_as();
    } else if (k == KEYS_BACKSPACE) {
        size_t n = strlen(E.prompt);
        while (n > 0 && ((unsigned char)E.prompt[--n] & 0xC0) == 0x80)
            ;
        E.prompt[n] = '\0';
    } else if (k >= 0x20 && k <= 0x7E) {
        char c = (char)k;
        commit_text(&c, 1);
    }
}

static void confirm_key(uint32_t k)
{
    if (k == KEYS_ESC || k == 'n' || k == 'N') {
        E.mode = MODE_EDIT;
        E.pending = ACT_NONE;
        return;
    }
    if (confirm_overwrite) {
        if (k == 'y' || k == 'Y') {
            E.mode = MODE_EDIT;
            if (save_to(E.pending_path))
                do_action(E.pending);
            else
                E.pending = ACT_NONE;
        }
    } else if (k == 's' || k == 'S') {
        E.mode = MODE_EDIT;
        save();
    } else if (k == 'd' || k == 'D') {
        do_action(E.pending);
    }
}

static void open_key(uint32_t k)
{
    switch (k) {
    case KEYS_UP:
        if (E.file_sel > 0)
            E.file_sel--;
        break;
    case KEYS_DOWN:
        if (E.file_sel + 1 < E.file_count)
            E.file_sel++;
        break;
    case KEYS_ENTER:
        if (E.file_count > 0) {
            E.pending_file = E.file_sel;
            E.mode = MODE_EDIT;
            request_action(ACT_OPEN);
        }
        break;
    case KEYS_ESC:
        E.mode = MODE_EDIT;
        break;
    default:
        break;
    }
}

static void handle_key(uint32_t key)
{
    uint32_t k = KEYS_KEY(key);
    bool ctrl = (key & KEYS_CTRL) != 0;
    bool shift = (key & KEYS_SHIFT) != 0;
    E.blink_on = true;
    if (E.mode == MODE_CONFIRM) {
        confirm_key(k);
        return;
    }
    if (E.mode == MODE_OPEN) {
        open_key(k);
        return;
    }
    if (E.mode == MODE_EDIT && ctrl && k == 'p') {
        ime_commit();
        E.preview = !E.preview;
        return;
    }
    if (E.preview && ctrl && k > 0 && k < 128 && strchr("sonqfj ", (int)k)) {
        E.preview = false;
        layout_update("", 0, 0, 0);
    }
    if (E.preview) {
        if (k == KEYS_ESC || k == KEYS_ENTER)
            E.preview = false;
        else if (k == KEYS_UP || k == KEYS_DOWN)
            layout_scroll_by((k == KEYS_UP ? -1 : 1) * E.line_h[F_BODY]);
        else if (k == KEYS_PGUP || k == KEYS_PGDN || k == ' ')
            layout_scroll_by((k == KEYS_PGUP ? -1 : 1) * (layout_view_h() - E.line_h[F_BODY]));
        else if (k == KEYS_HOME || k == KEYS_END)
            layout_scroll_by(k == KEYS_HOME ? -E.scroll_y : E.content_h - E.scroll_y);
        return;
    }
    if (ime_key(k, ctrl, shift))
        return;
    if (E.mode == MODE_PROMPT)
        prompt_key(k, ctrl);
    else
        edit_key(k, ctrl, shift);
}

/* ---- 左の柱 ---- */

static void format_count(size_t n, char *out, size_t size)
{
    char digits[32];
    int len = snprintf(digits, sizeof digits, "%u", (unsigned)n);
    size_t o = 0;
    for (int i = 0; i < len && o + 2 < size; i++) {
        if (i > 0 && (len - i) % 3 == 0)
            out[o++] = ',';
        out[o++] = digits[i];
    }
    out[o] = '\0';
}

static void update_side(void)
{
    char buf[400];
    snprintf(buf, sizeof buf, "%s%s", E.path[0] ? base_name(E.path) : "Untitled",
             text_modified(&E.doc) ? "  *" : "");
    lv_label_set_text(lbl_name, buf);

    size_t line = 1, lines = 1;
    for (size_t i = 0; i < E.doc.len; i++) {
        if (E.doc.data[i] == '\n') {
            lines++;
            if (i < E.cursor)
                line++;
        }
    }
    char count[32];
    format_count(text_count_chars(&E.doc), count, sizeof count);
    snprintf(buf, sizeof buf, "%s chars     line %u / %u", count, (unsigned)line, (unsigned)lines);
    lv_label_set_text(lbl_info, buf);

    if (japanese_font)
        lv_label_set_text(lbl_ime, E.ime_on ? "\xE3\x81\x82" : "A");    /* あ */
    else
        lv_label_set_text(lbl_ime, E.ime_on ? "KANA" : "ABC");
    lv_obj_set_style_bg_color(lv_obj_get_parent(lbl_ime), E.ime_on ? COLOR_ACCENT : COLOR_BUTTON, 0);

    const char *normal[] = { E.preview ? "Edit" : "Preview", "Find", "Undo", "Redo" };
    const char *convert[] = { "< Prev", "Next >", "Shorter", "Longer" };
    for (int i = 0; i < 4; i++) {
        bool conv = E.ime == IME_CONV;
        lv_label_set_text(tools[i], conv ? convert[i] : normal[i]);
        lv_obj_t *btn = lv_obj_get_parent(tools[i]);
        bool active = conv || (E.mode == MODE_EDIT && (!E.preview || !i));
        if (active) lv_obj_remove_state(btn, LV_STATE_DISABLED);
        else lv_obj_add_state(btn, LV_STATE_DISABLED);
        lv_obj_set_style_opa(btn, active ? LV_OPA_COVER : LV_OPA_40, 0);
    }
    if (E.ime == IME_CONV) {
        snprintf(buf, sizeof buf, "Segment %d / %d", E.kkc.focus + 1, E.kkc.nseg);
        lv_label_set_text(lbl_msg, buf);
    } else
        lv_label_set_text(lbl_msg, E.preview ? "Preview   /   Esc to edit" : E.message);
    lv_obj_set_style_text_color(lbl_msg, E.message_error ? COLOR_ERROR : COLOR_ACCENT, 0);
}

static void refresh(bool show_cursor)
{
    char comp[COMPOSE_MAX];
    size_t focus_off, focus_len;
    size_t n = build_composing(comp, sizeof comp, &focus_off, &focus_len);
    if (E.ime != IME_CONV)
        focus_len = 0;
    layout_update(comp, n, focus_off, focus_len);
    if (show_cursor)
        layout_show_cursor();
    update_side();
}

static lv_obj_t *make_label(lv_obj_t *parent, const lv_font_t *font, lv_color_t color, const char *text, int x,
                            int y, int w)
{
    lv_obj_t *label = lv_label_create(parent);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, color, 0);
    lv_label_set_long_mode(label, LV_LABEL_LONG_MODE_DOTS);
    lv_obj_set_pos(label, x, y);
    lv_obj_set_width(label, w);
    lv_label_set_text(label, text);
    return label;
}

static void button_cb(lv_event_t *e)
{
    uint32_t key = (uint32_t)(uintptr_t)lv_event_get_user_data(e);
    if (E.ime == IME_CONV) {
        const uint32_t actions[] = {KEYS_LEFT, KEYS_RIGHT, KEYS_SHIFT | KEYS_LEFT, KEYS_SHIFT | KEYS_RIGHT};
        for (int i = 0; i < 4; i++)
            if (lv_event_get_target(e) == lv_obj_get_parent(tools[i]))
                key = actions[i];
    }
    editor_key(key);
}

static lv_obj_t *make_button(lv_obj_t *parent, const char *text, const lv_font_t *font, int x, int y, int w, int h,
                             uint32_t key)
{
    lv_obj_t *btn = lv_button_create(parent);
    lv_obj_set_pos(btn, x, y);
    lv_obj_set_size(btn, w, h);
    lv_obj_set_style_bg_color(btn, COLOR_BUTTON, 0);
    lv_obj_set_style_shadow_width(btn, 0, 0);
    lv_obj_set_style_radius(btn, 8, 0);
    lv_obj_add_event_cb(btn, button_cb, LV_EVENT_CLICKED, (void *)(uintptr_t)key);
    lv_obj_t *label = lv_label_create(btn);
    lv_obj_set_style_text_font(label, font, 0);
    lv_obj_set_style_text_color(label, lv_color_white(), 0);
    lv_label_set_text(label, text);
    lv_obj_center(label);
    return label;
}

static void create_side(lv_obj_t *parent)
{
    lv_obj_t *side = lv_obj_create(parent);
    lv_obj_remove_style_all(side);
    lv_obj_set_pos(side, 0, 0);
    lv_obj_set_size(side, SIDE_W, SCREEN_H);
    lv_obj_set_style_bg_color(side, COLOR_PANEL, 0);
    lv_obj_set_style_bg_opa(side, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(side, false);

    const int x = 18;
    const int w = SIDE_W - 2 * x;
    make_label(side, &lv_font_montserrat_28, lv_color_white(), "SKJAR Write", x, 14, w);
    lbl_name = make_label(side, E.font[F_UI], COLOR_TEXT, "", x, 58, w);
    lbl_info = make_label(side, &lv_font_montserrat_14, COLOR_DIM, "", x, 90, w);

    /* かな / 英数の切り替え（叩いても切り替わる） */
    lbl_ime = make_button(side, "A", japanese_font ? E.font[F_H2] : &lv_font_montserrat_20, x, 122, 84, 64,
                          KEYS_CTRL | ' ');
    make_label(side, &lv_font_montserrat_14, COLOR_DIM, "Ctrl + Space\nkana / ABC", x + 98, 136, w - 98);

    const int bw = (w - 10) / 2;
    make_button(side, "New", &lv_font_montserrat_20, x, 202, bw, 46, KEYS_CTRL | 'n');
    make_button(side, "Open", &lv_font_montserrat_20, x + bw + 10, 202, bw, 46, KEYS_CTRL | 'o');
    make_button(side, "Save", &lv_font_montserrat_20, x, 256, bw, 46, KEYS_CTRL | 's');
    make_button(side, "Quit", &lv_font_montserrat_20, x + bw + 10, 256, bw, 46, KEYS_CTRL | 'q');

    lbl_msg = make_label(side, E.font[F_UI], COLOR_ACCENT, "", x, 314, w);
    lv_label_set_long_mode(lbl_msg, LV_LABEL_LONG_MODE_WRAP);
    lv_obj_set_height(lbl_msg, 44);

    const char keys[] = "pfzy";
    for (int i = 0; i < 4; i++)
        tools[i] = make_button(side, "", &lv_font_montserrat_20, x + (i % 2) * (bw + 10),
                               356 + (i / 2) * 47, bw, 42, KEYS_CTRL | keys[i]);
    lbl_dict = make_label(side, &lv_font_montserrat_14, COLOR_DIM, "", x, 452, w);
}

/* ---- 外から ---- */

static void on_key(uint32_t key)
{
    editor_key(key);
}

void editor_key(uint32_t key)
{
    bool was_preview = E.preview;
    handle_key(key);
    if (!was_preview || !E.preview)
        refresh(true);
}

void editor_toggle_task(size_t pos)
{
    if (pos >= E.doc.len || E.ime != IME_NONE) return;
    text_break_undo(&E.doc);
    text_replace(&E.doc, pos, 1, E.doc.data[pos] == ' ' ? "x" : " ", 1, E.cursor, E.cursor);
    text_break_undo(&E.doc);
    refresh(false);
}

void editor_tap_text(size_t doc_pos, bool bias_left)
{
    E.preview = false;
    /* 入力中の文字は確定する。確定で入った分だけ、後ろの位置がずれる */
    size_t old_cursor = E.cursor;
    size_t old_len = E.doc.len;
    ime_commit();
    if (doc_pos > old_cursor)
        doc_pos += E.doc.len - old_len;
    set_cursor(doc_pos, false);
    E.bias_left = bias_left;
    E.want_x = -1;
    E.blink_on = true;
    refresh(false);
}

void editor_tap_file(int index)
{
    if (index < 0 || index >= E.file_count)
        return;
    E.file_sel = index;
    editor_key(KEYS_ENTER);
}

void editor_poll(void)
{
    keys_source_poll();
    if (E.message[0] && lv_tick_elaps(E.message_ms) > MESSAGE_MS) {
        E.message[0] = '\0';
        update_side();
    }
}

void editor_close(void)
{
    config_save();
    learn_save();
    kkc_free(&E.kkc);
    dict_free(E.dict);
    E.dict = NULL;
}

void editor_create(lv_obj_t *parent, const editor_options_t *opt, void (*quit)(void))
{
    memset(&E, 0, sizeof E);
    quit_cb = quit;
    E.ime_on = true;
    E.want_x = -1;
    text_init(&E.doc);
    if (opt->data_dir)
        snprintf(data_dir, sizeof data_dir, "%s", opt->data_dir);
    config_load();

    if (opt->docs_dir)
        snprintf(E.docs_dir, sizeof E.docs_dir, "%s", opt->docs_dir);
    else if (cfg_dir[0])
        snprintf(E.docs_dir, sizeof E.docs_dir, "%s", cfg_dir);
    else
        snprintf(E.docs_dir, sizeof E.docs_dir, "%s%sDocuments", file_home(), file_sep());

    const char *dict = opt->dict_path ? opt->dict_path : cfg_dict;
    kkc_init(&E.kkc, NULL);
    if (dict[0] || !kkc_open_anthy(&E.kkc)) {
        load_dict(dict);
        E.kkc.dict = E.dict;
    }
    if (!E.kkc.anthy && data_dir[0]) {
        char path[1024];
        config_path(path, sizeof path, "write-learn.txt");
        kkc_learn_load(&E.kkc, path);
    }

    lv_obj_set_style_bg_color(parent, COLOR_BG, 0);
    lv_obj_set_style_bg_opa(parent, LV_OPA_COVER, 0);
    lv_obj_set_scrollable(parent, false);

    int px = opt->font_px ? opt->font_px : cfg_size ? cfg_size : DEFAULT_PX;
    if (px < 16)
        px = 16;
    if (px > 48)
        px = 48;
    const char *font = opt->font_path ? opt->font_path : cfg_font[0] ? cfg_font : NULL;
    layout_init(parent, font, px);
    japanese_font = lv_font_get_glyph_width(E.font[F_UI], 0x3042, 0) > 0;
    create_side(parent);

    char dict_line[80];
    if (E.kkc.anthy) {
        snprintf(dict_line, sizeof dict_line, "IME: Anthy");
    } else if (E.dict) {
        char count[32];
        format_count(dict_count(E.dict), count, sizeof count);
        snprintf(dict_line, sizeof dict_line, "SKK: %s entries", count);
    } else {
        snprintf(dict_line, sizeof dict_line, "No dictionary: kana only");
    }
    lv_label_set_text(lbl_dict, dict_line);

    const char *start = opt->open_path ? opt->open_path : cfg_last[0] ? cfg_last : NULL;
    if (start && file_exists(start)) {
        load_file(start);
        E.message[0] = '\0';
    } else if (opt->open_path) {
        /* まだないファイル：その名前で新しく始める */
        snprintf(E.path, sizeof E.path, "%s", opt->open_path);
    }

    keys_source_open(lv_obj_get_display(parent), on_key);
    keys_source_set_editor(true);
    keys_source_enable(true);
    refresh(true);
}
