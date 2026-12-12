#include "kkc.h"
#ifdef WRITE_ANTHY
#include "anthy_backend.h"
#else
bool kkc_open_anthy_profile(kkc_t *k, const char *profile)
{
    (void)k;
    (void)profile;
    return false;
}
#endif

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "files.h"
#include "romaji.h"
#include "text.h"

#define SEG_MAX_CHARS   12      /* 1 つの語として辞書を引く長さの上限（文字） */
#define OKURI_MAX_CHARS 6
#define LEARN_MAX       3000

/* ひらがなで書くことが多い語（最初の候補をひらがなにする）。1 文字のかなは、どれもそう扱う */
static const char *const function_words[] = {
    "から", "まで", "より", "など", "だけ", "しか", "ほど", "くらい", "ぐらい", "ばかり", "こそ", "さえ",
    "でも", "では", "には", "とは", "のは", "ので", "のに", "けど", "けれど", "だが", "しかし", "そして",
    "また", "まだ", "もう", "とても", "これ", "それ", "あれ", "どれ", "この", "その", "あの", "どの",
    "ここ", "そこ", "あそこ", "どこ", "こと", "もの", "ため", "よう", "ように", "ような", "そう", "こう",
    "どう", "ある", "あり", "あった", "あって", "あります", "ありました", "いる", "いた", "いて", "います",
    "いました", "する", "した", "して", "しない", "します", "しました", "しません", "です", "でした",
    "でしょう", "だった", "ます", "ました", "ません", "ましょう", "ない", "なかった", "なる", "なった",
    "なって", "なります", "いう", "という", "といった", "ください", "いい", "よい", "できる", "できた",
    "できます", "でき", "ながら", "について", "として", "において", "による", "によって", "における",
    "かも", "かもしれない", "たち", "さん", "ほう", "わけ", "はず", "つもり", "まま", "なら", "たら", "れば",
};

/* 送りがなの 2 文字目から後ろとして認める形（1 文字目は、辞書の見出しの子音と合うかで確かめる） */
static const char *const okuri_tails[] = {
    "", "る", "た", "て", "だ", "で", "たら", "たり", "だら", "だり", "ても", "でも", "ては",
    "ている", "ていた", "ています", "ていない", "でいる", "でいた", "でいます", "でいない",
    "ない", "なかった", "ます", "ました", "ません", "ましょう", "ましたら", "れる", "られる", "れば",
    "せる", "させる", "たい", "たく", "ば", "う", "よう", "く", "くて", "かった", "ければ", "くない",
    "い", "さ", "そう", "ず", "に", "ながら",
    "った", "って", "ったら", "ったり", "っている", "っていた", "っています", "っても",
    "んだ", "んで", "んでいる", "んでいた", "んでいます", "んでも",
    "いた", "いて", "いだ", "いで", "いている", "いていた", "いています", "いても",
    "ります", "りました", "りません", "らない", "らなかった", "れた", "れて", "れない",
    "きます", "きました", "します", "しました", "ちます", "ちました", "います", "いました",
    "みます", "みました", "びます", "びました", "ぎます", "ぎました", "にます", "にました",
};

typedef struct {
    char *v[KKC_MAX_CAND];
    int n;
} list_t;

static char *dup_bytes(const char *s, size_t len)
{
    char *p = malloc(len + 1);
    if (p) {
        memcpy(p, s, len);
        p[len] = '\0';
    }
    return p;
}

static void list_add(list_t *l, const char *s, size_t len)
{
    if (len == 0 || l->n >= KKC_MAX_CAND)
        return;
    for (int i = 0; i < l->n; i++) {
        if (strlen(l->v[i]) == len && memcmp(l->v[i], s, len) == 0)
            return;
    }
    char *p = dup_bytes(s, len);
    if (p)
        l->v[l->n++] = p;
}

static bool in_table(const char *const *table, size_t count, const char *s, size_t len)
{
    for (size_t i = 0; i < count; i++) {
        if (strlen(table[i]) == len && memcmp(table[i], s, len) == 0)
            return true;
    }
    return false;
}

/* 文字の境目（バイトの位置）を b に入れて、文字の数を返す。b[数] は len */
static int char_bounds(const char *s, int len, int *b, int max)
{
    int n = 0;
    int i = 0;
    while (i < len && n < max - 1) {
        unsigned cp;
        b[n++] = i;
        i += utf8_decode(s + i, (size_t)(len - i), &cp);
    }
    b[n] = len;
    return i < len ? -1 : n;    /* 入りきらなければ −1 */
}

static unsigned first_cp(const char *s, int len, int *used)
{
    unsigned cp = 0;
    *used = utf8_decode(s, (size_t)len, &cp);
    return cp;
}

static bool is_hiragana_cp(unsigned cp)
{
    return (cp >= 0x3041 && cp <= 0x3096) || cp == 0x30FC;
}

/* かな 1 文字を打つときの最初の子音（母音はその字）。SKK の送りがなの見出しに使う。なければ 0 */
static char kana_letter(unsigned cp)
{
    if (cp >= 0x3041 && cp <= 0x304A)
        return "aaiiuueeoo"[cp - 0x3041];
    if (cp >= 0x304B && cp <= 0x3054)
        return (cp & 1) ? 'k' : 'g';
    if (cp >= 0x3055 && cp <= 0x305E)
        return (cp & 1) ? 's' : 'z';
    if (cp >= 0x305F && cp <= 0x3069) {
        if (cp == 0x3063)
            return 0;   /* っ */
        if (cp < 0x3063)
            return (cp & 1) ? 't' : 'd';
        return (cp & 1) ? 'd' : 't';
    }
    if (cp >= 0x306A && cp <= 0x306E)
        return 'n';
    if (cp >= 0x306F && cp <= 0x307D)
        return "hbp"[(cp - 0x306F) % 3];
    if (cp >= 0x307E && cp <= 0x3082)
        return 'm';
    if (cp >= 0x3083 && cp <= 0x3088)
        return 'y';
    if (cp >= 0x3089 && cp <= 0x308D)
        return 'r';
    if (cp >= 0x308E && cp <= 0x3092)
        return 'w';
    if (cp == 0x3093)
        return 'n';
    return 0;
}

/* 送りがなの最初の 1〜2 文字から、辞書の見出しに付く子音の候補を並べる（音便も見る） */
static void okuri_letters(unsigned first, unsigned second, bool stem_is_i, char *out)
{
    int n = 0;
    bool ta = second == 0x305F || second == 0x3066;     /* た て */
    bool da = second == 0x3060 || second == 0x3067;     /* だ で */
    if (first == 0x3063) {              /* っ：買った（う）、刈った（る）、勝った（つ）、行った（く） */
        out[n++] = 't';
        out[n++] = 'r';
        out[n++] = 'u';
        if (stem_is_i)
            out[n++] = 'k';
    } else if (first == 0x3093 && da) { /* ん：読んだ（む）、飛んだ（ぶ）、死んだ（ぬ） */
        out[n++] = 'm';
        out[n++] = 'b';
        out[n++] = 'n';
    } else if (first == 0x3044) {       /* い：書いた（く）、泳いだ（ぐ）。買い、高い はそのまま i */
        out[n++] = 'i';
        if (ta)
            out[n++] = 'k';
        if (da)
            out[n++] = 'g';
    } else {
        char c = kana_letter(first);
        if (c)
            out[n++] = c;
        if (first == 0x3058)            /* じ：z と j */
            out[n++] = 'j';
        if (first == 0x3061)            /* ち：t と c */
            out[n++] = 'c';
        if (first == 0x3075)            /* ふ：h と f */
            out[n++] = 'f';
    }
    out[n] = '\0';
}

/* 送りがなのある語として辞書を引く。out が NULL なら、あるかどうかだけを見る */
static bool ari_scan(const kkc_t *k, const char *r, int len, list_t *out)
{
    int b[SEG_MAX_CHARS + 2];
    if (!k->dict)
        return false;
    int nch = char_bounds(r, len, b, SEG_MAX_CHARS + 2);
    if (nch < 2)
        return false;
    bool hit = false;
    /* 語幹が長い切り方から */
    for (int split = nch - 1; split >= 1; split--) {
        if (nch - split > OKURI_MAX_CHARS)
            break;
        const char *okuri = r + b[split];
        int okuri_len = len - b[split];
        int used, used2;
        unsigned first = first_cp(okuri, okuri_len, &used);
        unsigned second = okuri_len > used ? first_cp(okuri + used, okuri_len - used, &used2) : 0;
        if (!in_table(okuri_tails, sizeof okuri_tails / sizeof okuri_tails[0], okuri + used,
                      (size_t)(okuri_len - used)))
            continue;
        char letters[8];
        bool stem_is_i = b[split] == 3 && memcmp(r, "い", 3) == 0;
        okuri_letters(first, second, stem_is_i, letters);
        for (const char *c = letters; *c; c++) {
            char key[SEG_MAX_CHARS * 4 + 2];
            memcpy(key, r, (size_t)b[split]);
            key[b[split]] = *c;
            size_t cands_len = 0;
            const char *cands = dict_lookup(k->dict, key, (size_t)b[split] + 1, &cands_len);
            if (!cands)
                continue;
            if (!out)
                return true;
            hit = true;
            size_t pos = 0;
            char word[256];
            while (dict_next_candidate(cands, cands_len, &pos, word, sizeof word - (size_t)okuri_len - 1)) {
                size_t w = strlen(word);
                memcpy(word + w, okuri, (size_t)okuri_len);
                list_add(out, word, w + (size_t)okuri_len);
            }
        }
    }
    return hit;
}

static bool nasi_scan(const kkc_t *k, const char *r, int len, list_t *out)
{
    size_t cands_len = 0;
    const char *cands = k->dict ? dict_lookup(k->dict, r, (size_t)len, &cands_len) : NULL;
    if (!cands)
        return false;
    if (out) {
        size_t pos = 0;
        char word[256];
        while (dict_next_candidate(cands, cands_len, &pos, word, sizeof word))
            list_add(out, word, strlen(word));
    }
    return true;
}

static bool learned_scan(const kkc_t *k, const char *r, int len, list_t *out)
{
    bool hit = false;
    for (int i = k->learn_count - 1; i >= 0; i--) {
        const kkc_learn_t *e = &k->learn[i];
        if (strlen(e->reading) == (size_t)len && memcmp(e->reading, r, (size_t)len) == 0) {
            if (!out)
                return true;
            hit = true;
            list_add(out, e->word, strlen(e->word));
        }
    }
    return hit;
}

static bool is_function_word(const char *r, int len)
{
    return in_table(function_words, sizeof function_words / sizeof function_words[0], r, (size_t)len);
}

/* 1 つの語として切ってよいか（文節に分けるときに使う） */
static bool has_entry(const kkc_t *k, const char *r, int len)
{
    return is_function_word(r, len) || learned_scan(k, r, len, NULL) || nasi_scan(k, r, len, NULL) ||
           ari_scan(k, r, len, NULL);
}

/* う段で終わる読み（動詞の終止形らしい）は、送りがなのある語を先に出す */
static bool ends_like_verb(const char *r, int len)
{
    static const char *const ends[] = { "う", "く", "ぐ", "す", "つ", "ぬ", "ぶ", "む", "る" };
    if (len < 6)
        return false;
    return in_table(ends, sizeof ends / sizeof ends[0], r + len - 3, 3);
}

static void candidates(const kkc_t *k, const char *r, int len, list_t *out)
{
    out->n = 0;
    if (!kana_is_hiragana(r, (size_t)len)) {
        list_add(out, r, (size_t)len);
        return;
    }
    learned_scan(k, r, len, out);
    int used;
    first_cp(r, len, &used);
    if (used == len || is_function_word(r, len))
        list_add(out, r, (size_t)len);
    if (ends_like_verb(r, len)) {
        ari_scan(k, r, len, out);
        nasi_scan(k, r, len, out);
    } else {
        nasi_scan(k, r, len, out);
        ari_scan(k, r, len, out);
    }
    list_add(out, r, (size_t)len);
    char kata[SEG_MAX_CHARS * 8 + KKC_READING_MAX];
    size_t n = kana_to_katakana(r, (size_t)len, kata, sizeof kata);
    list_add(out, kata, n);
}

bool kkc_open_anthy(kkc_t *k)
{
    return kkc_open_anthy_profile(k, "skjar-write");
}

void kkc_init(kkc_t *k, const dict_t *dict)
{
    memset(k, 0, sizeof *k);
    k->dict = dict;
}

static void seg_free(kkc_seg_t *s)
{
    for (int i = 0; i < s->count; i++)
        free(s->cand[i]);
    memset(s, 0, sizeof *s);
}

void kkc_clear(kkc_t *k)
{
    for (int i = 0; i < k->nseg; i++)
        seg_free(&k->seg[i]);
    k->nseg = 0;
    k->focus = 0;
    k->reading[0] = '\0';
    k->reading_len = 0;
}

void kkc_free(kkc_t *k)
{
    kkc_clear(k);
    for (int i = 0; i < k->learn_count; i++) {
        free(k->learn[i].reading);
        free(k->learn[i].word);
    }
    free(k->learn);
#ifdef WRITE_ANTHY
    backend_close(k);
#endif
    k->learn = NULL;
    k->learn_count = k->learn_cap = 0;
}

static void seg_fill(kkc_t *k, kkc_seg_t *s, int start, int len)
{
    list_t l;
    l.n = 0;
    candidates(k, k->reading + start, len, &l);
    s->start = start;
    s->len = len;
    s->count = l.n;
    s->sel = 0;
    memcpy(s->cand, l.v, sizeof(char *) * (size_t)l.n);
}

static bool is_particle(const char *s, int len)
{
    static const char *const particles[] = { "は", "が", "を", "に", "で", "と", "も", "へ", "の" };
    return in_table(particles, sizeof particles / sizeof particles[0], s, (size_t)len);
}

/* ひらがなの続き（p 文字目から run_end 文字目の前まで）を、文節の数が一番少なくなるように切る。
 * step[i] に、i 文字目から始まる文節の文字数を入れる。辞書にない 1 文字は、助詞でなければ 2 つ分に数える
 * （「いいて｜ん｜き」より「いい｜てんき」を選ぶように）。同じ数なら、前の文節が長いほう */
static void split_run(const kkc_t *k, const int *b, int p, int run_end, int *step)
{
    static int cost[KKC_READING_MAX + 1];
    cost[run_end] = 0;
    for (int i = run_end - 1; i >= p; i--) {
        const char *s = k->reading + b[i];
        cost[i] = (is_particle(s, b[i + 1] - b[i]) ? 1 : 2) + cost[i + 1];
        step[i] = 1;
        int max = run_end - i;
        if (max > SEG_MAX_CHARS)
            max = SEG_MAX_CHARS;
        for (int n = 2; n <= max; n++) {
            if (1 + cost[i + n] <= cost[i] && has_entry(k, s, b[i + n] - b[i])) {
                cost[i] = 1 + cost[i + n];
                step[i] = n;
            }
        }
    }
}

/* 読みの p 文字目から後ろを文節に分けて、seg[index] から入れる */
static void segment_from(kkc_t *k, int index, int p)
{
    static int b[KKC_READING_MAX + 1];
    static int step[KKC_READING_MAX + 1];
    int nch = char_bounds(k->reading, k->reading_len, b, KKC_READING_MAX + 1);
    bool no_words = !k->dict && k->learn_count == 0;
    k->nseg = index;
    while (p < nch && k->nseg < KKC_MAX_SEG) {
        int used;
        bool hira = is_hiragana_cp(first_cp(k->reading + b[p], b[p + 1] - b[p], &used));
        int run_end = p + 1;
        while (run_end < nch && is_hiragana_cp(first_cp(k->reading + b[run_end], b[run_end + 1] - b[run_end],
                                                        &used)) == hira)
            run_end++;
        if (!hira || no_words) {
            /* 記号や英数字は、ひとかたまりで、そのまま。辞書がなければ、かなの続きもひとかたまり */
            seg_fill(k, &k->seg[k->nseg++], b[p], b[run_end] - b[p]);
            p = run_end;
            continue;
        }
        split_run(k, b, p, run_end, step);
        while (p < run_end && k->nseg < KKC_MAX_SEG) {
            int n = step[p];
            /* 辞書にない 1 文字が続くところは、まとめて 1 つの文節にする（カタカナにしやすいように） */
            while (step[p] == 1 && p + n < run_end && step[p + n] == 1 &&
                   !is_particle(k->reading + b[p + n - 1], b[p + n] - b[p + n - 1]) &&
                   !is_particle(k->reading + b[p + n], b[p + n + 1] - b[p + n]))
                n++;
            if (k->nseg == KKC_MAX_SEG - 1)
                n = nch - p;            /* 文節が多すぎる：残りを 1 つにする */
            seg_fill(k, &k->seg[k->nseg++], b[p], b[p + n] - b[p]);
            p += n;
        }
    }
}

bool kkc_convert(kkc_t *k, const char *reading)
{
    kkc_clear(k);
    size_t len = strlen(reading);
    if (len == 0 || len >= KKC_READING_MAX)
        return false;
    memcpy(k->reading, reading, len + 1);
    k->reading_len = (int)len;
#ifdef WRITE_ANTHY
    if (k->anthy)
        return backend_convert(k);
#endif
    segment_from(k, 0, 0);
    k->focus = 0;
    return k->nseg > 0;
}

void kkc_focus(kkc_t *k, int delta)
{
    int f = k->focus + delta;
    if (f >= 0 && f < k->nseg)
        k->focus = f;
}

void kkc_select(kkc_t *k, int delta)
{
    if (k->nseg == 0)
        return;
    kkc_seg_t *s = &k->seg[k->focus];
    if (s->count == 0)
        return;
    s->sel = ((s->sel + delta) % s->count + s->count) % s->count;
}

void kkc_pick(kkc_t *k, int index)
{
    if (k->nseg == 0)
        return;
    kkc_seg_t *s = &k->seg[k->focus];
    if (index >= 0 && index < s->count)
        s->sel = index;
}

void kkc_resize(kkc_t *k, int delta)
{
    static int b[KKC_READING_MAX + 1];
    if (k->nseg == 0)
        return;
#ifdef WRITE_ANTHY
    if (k->anthy) {
        backend_resize(k, delta);
        return;
    }
#endif
    int nch = char_bounds(k->reading, k->reading_len, b, KKC_READING_MAX + 1);
    kkc_seg_t *s = &k->seg[k->focus];
    int first = 0;
    while (first < nch && b[first] < s->start)
        first++;
    int last = first;
    while (last < nch && b[last] < s->start + s->len)
        last++;
    int count = last - first + delta;
    if (count < 1 || first + count > nch)
        return;
    int start = s->start;
    for (int i = k->focus; i < k->nseg; i++)
        seg_free(&k->seg[i]);
    k->nseg = k->focus + 1;
    seg_fill(k, &k->seg[k->focus], start, b[first + count] - start);
    if (first + count < nch)
        segment_from(k, k->focus + 1, first + count);
}

size_t kkc_result(const kkc_t *k, char *out, size_t out_size)
{
    size_t n = 0;
    for (int i = 0; i < k->nseg; i++) {
        const kkc_seg_t *s = &k->seg[i];
        if (s->count == 0)
            continue;
        size_t len = strlen(s->cand[s->sel]);
        if (n + len + 1 > out_size)
            break;
        memcpy(out + n, s->cand[s->sel], len);
        n += len;
    }
    if (out_size)
        out[n] = '\0';
    return n;
}

static void learn(kkc_t *k, const char *reading, size_t reading_len, const char *word)
{
    for (int i = 0; i < k->learn_count; i++) {
        kkc_learn_t *e = &k->learn[i];
        if (strlen(e->reading) == reading_len && memcmp(e->reading, reading, reading_len) == 0 &&
            strcmp(e->word, word) == 0) {
            /* もうある：一番新しい位置へ */
            kkc_learn_t moved = *e;
            memmove(e, e + 1, sizeof *e * (size_t)(k->learn_count - i - 1));
            k->learn[k->learn_count - 1] = moved;
            k->learn_dirty = true;
            return;
        }
    }
    if (k->learn_count == LEARN_MAX) {
        free(k->learn[0].reading);
        free(k->learn[0].word);
        memmove(&k->learn[0], &k->learn[1], sizeof k->learn[0] * (size_t)(LEARN_MAX - 1));
        k->learn_count--;
    }
    if (k->learn_count == k->learn_cap) {
        int cap = k->learn_cap ? k->learn_cap * 2 : 64;
        kkc_learn_t *p = realloc(k->learn, sizeof *p * (size_t)cap);
        if (!p)
            return;
        k->learn = p;
        k->learn_cap = cap;
    }
    kkc_learn_t e = { dup_bytes(reading, reading_len), dup_bytes(word, strlen(word)) };
    if (!e.reading || !e.word) {
        free(e.reading);
        free(e.word);
        return;
    }
    k->learn[k->learn_count++] = e;
    k->learn_dirty = true;
}

void kkc_commit(kkc_t *k)
{
#ifdef WRITE_ANTHY
    if (k->anthy) {
        backend_commit(k);
        return;
    }
#endif
    for (int i = 0; i < k->nseg; i++) {
        kkc_seg_t *s = &k->seg[i];
        /* 最初の候補のままなら、覚えるものはない */
        if (s->count > 1 && s->sel != 0 && kana_is_hiragana(k->reading + s->start, (size_t)s->len))
            learn(k, k->reading + s->start, (size_t)s->len, s->cand[s->sel]);
    }
}

void kkc_learn_load(kkc_t *k, const char *path)
{
    FILE *f = file_open(path, "rb");
    if (!f)
        return;
    char line[600];
    while (fgets(line, sizeof line, f)) {
        line[strcspn(line, "\r\n")] = '\0';
        char *tab = strchr(line, '\t');
        if (!tab || tab == line || !tab[1])
            continue;
        *tab = '\0';
        learn(k, line, strlen(line), tab + 1);
    }
    fclose(f);
    k->learn_dirty = false;
}

bool kkc_learn_save(kkc_t *k, const char *path)
{
    if (!k->learn_dirty)
        return true;
    FILE *f = file_open(path, "wb");
    if (!f)
        return false;
    for (int i = 0; i < k->learn_count; i++)
        fprintf(f, "%s\t%s\n", k->learn[i].reading, k->learn[i].word);
    fclose(f);
    k->learn_dirty = false;
    return true;
}
