#include "romaji.h"

#include <string.h>

#include "text.h"

typedef struct {
    const char *romaji;
    const char *kana;
} rule_t;

static const rule_t rules[] = {
    {"a", "あ"}, {"i", "い"}, {"u", "う"}, {"e", "え"}, {"o", "お"},
    {"ka", "か"}, {"ki", "き"}, {"ku", "く"}, {"ke", "け"}, {"ko", "こ"},
    {"sa", "さ"}, {"si", "し"}, {"su", "す"}, {"se", "せ"}, {"so", "そ"},
    {"ta", "た"}, {"ti", "ち"}, {"tu", "つ"}, {"te", "て"}, {"to", "と"},
    {"na", "な"}, {"ni", "に"}, {"nu", "ぬ"}, {"ne", "ね"}, {"no", "の"},
    {"ha", "は"}, {"hi", "ひ"}, {"hu", "ふ"}, {"he", "へ"}, {"ho", "ほ"},
    {"ma", "ま"}, {"mi", "み"}, {"mu", "む"}, {"me", "め"}, {"mo", "も"},
    {"ya", "や"}, {"yu", "ゆ"}, {"yo", "よ"},
    {"ra", "ら"}, {"ri", "り"}, {"ru", "る"}, {"re", "れ"}, {"ro", "ろ"},
    {"wa", "わ"}, {"wi", "うぃ"}, {"we", "うぇ"}, {"wo", "を"}, {"nn", "ん"},
    {"ga", "が"}, {"gi", "ぎ"}, {"gu", "ぐ"}, {"ge", "げ"}, {"go", "ご"},
    {"za", "ざ"}, {"zi", "じ"}, {"zu", "ず"}, {"ze", "ぜ"}, {"zo", "ぞ"},
    {"da", "だ"}, {"di", "ぢ"}, {"du", "づ"}, {"de", "で"}, {"do", "ど"},
    {"ba", "ば"}, {"bi", "び"}, {"bu", "ぶ"}, {"be", "べ"}, {"bo", "ぼ"},
    {"pa", "ぱ"}, {"pi", "ぴ"}, {"pu", "ぷ"}, {"pe", "ぺ"}, {"po", "ぽ"},
    {"shi", "し"}, {"chi", "ち"}, {"tsu", "つ"}, {"fu", "ふ"}, {"ji", "じ"},
    {"kya", "きゃ"}, {"kyi", "きぃ"}, {"kyu", "きゅ"}, {"kye", "きぇ"}, {"kyo", "きょ"},
    {"gya", "ぎゃ"}, {"gyi", "ぎぃ"}, {"gyu", "ぎゅ"}, {"gye", "ぎぇ"}, {"gyo", "ぎょ"},
    {"sya", "しゃ"}, {"syi", "しぃ"}, {"syu", "しゅ"}, {"sye", "しぇ"}, {"syo", "しょ"},
    {"sha", "しゃ"}, {"shu", "しゅ"}, {"she", "しぇ"}, {"sho", "しょ"},
    {"zya", "じゃ"}, {"zyi", "じぃ"}, {"zyu", "じゅ"}, {"zye", "じぇ"}, {"zyo", "じょ"},
    {"ja", "じゃ"}, {"ju", "じゅ"}, {"je", "じぇ"}, {"jo", "じょ"},
    {"jya", "じゃ"}, {"jyi", "じぃ"}, {"jyu", "じゅ"}, {"jye", "じぇ"}, {"jyo", "じょ"},
    {"tya", "ちゃ"}, {"tyi", "ちぃ"}, {"tyu", "ちゅ"}, {"tye", "ちぇ"}, {"tyo", "ちょ"},
    {"cha", "ちゃ"}, {"chu", "ちゅ"}, {"che", "ちぇ"}, {"cho", "ちょ"},
    {"cya", "ちゃ"}, {"cyi", "ちぃ"}, {"cyu", "ちゅ"}, {"cye", "ちぇ"}, {"cyo", "ちょ"},
    {"dya", "ぢゃ"}, {"dyi", "ぢぃ"}, {"dyu", "ぢゅ"}, {"dye", "ぢぇ"}, {"dyo", "ぢょ"},
    {"nya", "にゃ"}, {"nyi", "にぃ"}, {"nyu", "にゅ"}, {"nye", "にぇ"}, {"nyo", "にょ"},
    {"hya", "ひゃ"}, {"hyi", "ひぃ"}, {"hyu", "ひゅ"}, {"hye", "ひぇ"}, {"hyo", "ひょ"},
    {"bya", "びゃ"}, {"byi", "びぃ"}, {"byu", "びゅ"}, {"bye", "びぇ"}, {"byo", "びょ"},
    {"pya", "ぴゃ"}, {"pyi", "ぴぃ"}, {"pyu", "ぴゅ"}, {"pye", "ぴぇ"}, {"pyo", "ぴょ"},
    {"mya", "みゃ"}, {"myi", "みぃ"}, {"myu", "みゅ"}, {"mye", "みぇ"}, {"myo", "みょ"},
    {"rya", "りゃ"}, {"ryi", "りぃ"}, {"ryu", "りゅ"}, {"rye", "りぇ"}, {"ryo", "りょ"},
    {"fa", "ふぁ"}, {"fi", "ふぃ"}, {"fe", "ふぇ"}, {"fo", "ふぉ"}, {"fyu", "ふゅ"},
    {"va", "ゔぁ"}, {"vi", "ゔぃ"}, {"vu", "ゔ"}, {"ve", "ゔぇ"}, {"vo", "ゔぉ"},
    {"tsa", "つぁ"}, {"tsi", "つぃ"}, {"tse", "つぇ"}, {"tso", "つぉ"},
    {"thi", "てぃ"}, {"thu", "てゅ"}, {"dhi", "でぃ"}, {"dhu", "でゅ"},
    {"twu", "とぅ"}, {"dwu", "どぅ"}, {"wha", "うぁ"}, {"whi", "うぃ"}, {"whe", "うぇ"}, {"who", "うぉ"},
    {"kwa", "くぁ"}, {"gwa", "ぐぁ"}, {"ye", "いぇ"},
    {"xa", "ぁ"}, {"xi", "ぃ"}, {"xu", "ぅ"}, {"xe", "ぇ"}, {"xo", "ぉ"},
    {"la", "ぁ"}, {"li", "ぃ"}, {"lu", "ぅ"}, {"le", "ぇ"}, {"lo", "ぉ"},
    {"xya", "ゃ"}, {"xyu", "ゅ"}, {"xyo", "ょ"}, {"lya", "ゃ"}, {"lyu", "ゅ"}, {"lyo", "ょ"},
    {"xtu", "っ"}, {"xtsu", "っ"}, {"ltu", "っ"}, {"ltsu", "っ"}, {"xwa", "ゎ"}, {"lwa", "ゎ"},
    {"xn", "ん"},
};

/* 記号：かなと一緒に使うものだけ全角にする。Markdown の記号（# * _ ` > など）はそのまま */
static const rule_t symbols[] = {
    {",", "、"}, {".", "。"}, {"[", "「"}, {"]", "」"}, {"-", "ー"}, {"~", "〜"},
    {"?", "？"}, {"!", "！"}, {"(", "（"}, {")", "）"}, {"/", "・"}, {":", "："}, {";", "；"},
    {"{", "『"}, {"}", "』"},
};

#define RULE_COUNT (sizeof rules / sizeof rules[0])
#define SYMBOL_COUNT (sizeof symbols / sizeof symbols[0])

void romaji_reset(romaji_t *r)
{
    r->pending[0] = '\0';
}

static size_t put(char *out, size_t out_size, size_t n, const char *s)
{
    size_t len = strlen(s);
    if (n + len + 1 > out_size)
        return n;
    memcpy(out + n, s, len);
    out[n + len] = '\0';
    return n + len;
}

/* 2：ちょうど合う（*kana に入れる）、1：もっと長い綴りの途中、0：どれでもない */
static int match(const char *p, const char **kana)
{
    size_t n = strlen(p);
    int result = 0;
    for (size_t i = 0; i < RULE_COUNT; i++) {
        if (strcmp(rules[i].romaji, p) == 0) {
            *kana = rules[i].kana;
            return 2;
        }
        if (strncmp(rules[i].romaji, p, n) == 0)
            result = 1;
    }
    return result;
}

static void shift(romaji_t *r)
{
    memmove(r->pending, r->pending + 1, strlen(r->pending));
}

static size_t resolve(romaji_t *r, char *out, size_t out_size, size_t n)
{
    while (r->pending[0]) {
        const char *kana = NULL;
        int m = match(r->pending, &kana);
        if (m == 2) {
            n = put(out, out_size, n, kana);
            r->pending[0] = '\0';
            break;
        }
        if (m == 1)
            break;
        char first = r->pending[0];
        if (first == 'n' && r->pending[1]) {
            n = put(out, out_size, n, "ん");
        } else if (r->pending[1] == first && strchr("aiueon", first) == NULL) {
            n = put(out, out_size, n, "っ");
        } else {
            char raw[2] = { first, '\0' };
            n = put(out, out_size, n, raw);
        }
        shift(r);
    }
    return n;
}

size_t romaji_flush(romaji_t *r, char *out, size_t out_size)
{
    size_t n = 0;
    if (out_size)
        out[0] = '\0';
    if (strcmp(r->pending, "n") == 0)
        n = put(out, out_size, n, "ん");
    else
        n = put(out, out_size, n, r->pending);
    r->pending[0] = '\0';
    return n;
}

size_t romaji_feed(romaji_t *r, char c, char *out, size_t out_size)
{
    size_t n = 0;
    if (out_size)
        out[0] = '\0';
    if (c >= 'a' && c <= 'z') {
        size_t len = strlen(r->pending);
        if (len + 1 >= sizeof r->pending) {
            n = romaji_flush(r, out, out_size);
            len = 0;
        }
        r->pending[len] = c;
        r->pending[len + 1] = '\0';
        return resolve(r, out, out_size, n);
    }
    /* n' は「ん」（次が母音のときに区切る） */
    if (c == '\'' && strcmp(r->pending, "n") == 0)
        return romaji_flush(r, out, out_size);
    n = romaji_flush(r, out, out_size);
    char raw[2] = { c, '\0' };
    for (size_t i = 0; i < SYMBOL_COUNT; i++) {
        if (symbols[i].romaji[0] == c)
            return put(out, out_size, n, symbols[i].kana);
    }
    return put(out, out_size, n, raw);
}

bool romaji_backspace(romaji_t *r)
{
    size_t len = strlen(r->pending);
    if (len == 0)
        return false;
    r->pending[len - 1] = '\0';
    return true;
}

size_t kana_to_katakana(const char *in, size_t len, char *out, size_t out_size)
{
    size_t n = 0;
    size_t i = 0;
    while (i < len) {
        unsigned cp;
        int used = utf8_decode(in + i, len - i, &cp);
        if (used <= 0)
            break;
        i += (size_t)used;
        if (cp >= 0x3041 && cp <= 0x3096)
            cp += 0x60;
        char buf[4];
        int w = utf8_encode(cp, buf);
        if (n + (size_t)w + 1 > out_size)
            break;
        memcpy(out + n, buf, (size_t)w);
        n += (size_t)w;
    }
    if (out_size)
        out[n] = '\0';
    return n;
}

bool kana_is_hiragana(const char *s, size_t len)
{
    if (len == 0)
        return false;
    size_t i = 0;
    while (i < len) {
        unsigned cp;
        int used = utf8_decode(s + i, len - i, &cp);
        if (used <= 0)
            return false;
        if (!((cp >= 0x3041 && cp <= 0x3096) || cp == 0x30FC))
            return false;
        i += (size_t)used;
    }
    return true;
}
