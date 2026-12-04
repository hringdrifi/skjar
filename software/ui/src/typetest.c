#include "typetest.h"

#include <string.h>

#define COUNT(a) (sizeof(a) / sizeof((a)[0]))

/* よく使う英単語（短いものを中心に）。40% の配列の練習なので、記号や数字、大文字は入れない */
static const char *const words[] = {
    "the", "be", "of", "and", "a", "to", "in", "he", "have", "it", "that", "for", "they", "with", "as", "not",
    "on", "she", "at", "by", "this", "we", "you", "do", "but", "from", "or", "which", "one", "would", "all",
    "will", "there", "say", "who", "make", "when", "can", "more", "if", "no", "man", "out", "other", "so",
    "what", "time", "up", "go", "about", "than", "into", "could", "state", "only", "new", "year", "some",
    "take", "come", "these", "know", "see", "use", "get", "like", "then", "first", "any", "work", "now",
    "may", "such", "give", "over", "think", "most", "even", "find", "day", "also", "after", "way", "many",
    "must", "look", "before", "great", "back", "through", "long", "where", "much", "should", "well",
    "people", "down", "own", "just", "because", "good", "each", "those", "feel", "seem", "how", "high",
    "too", "place", "little", "world", "very", "still", "nation", "hand", "old", "life", "tell", "write",
    "become", "here", "show", "house", "both", "between", "need", "mean", "call", "develop", "under",
    "last", "right", "move", "thing", "general", "school", "never", "same", "another", "begin", "while",
    "number", "part", "turn", "real", "leave", "might", "want", "point", "form", "off", "child", "few",
    "small", "since", "against", "ask", "late", "home", "interest", "large", "person", "end", "open",
    "public", "follow", "during", "present", "without", "again", "hold", "govern", "around", "possible",
    "head", "consider", "word", "program", "problem", "however", "lead", "system", "set", "order", "eye",
    "plan", "run", "keep", "face", "fact", "group", "play", "stand", "increase", "early", "course",
    "change", "help", "line", "light", "water", "paper", "night", "sound", "story", "letter", "learn",
    "music", "river", "plant", "close", "second", "enough", "quick", "voice", "listen", "travel",
};

static uint32_t next_random(uint32_t *state)
{
    /* xorshift32 */
    uint32_t x = *state;
    x ^= x << 13;
    x ^= x >> 17;
    x ^= x << 5;
    *state = x;
    return x;
}

void typetest_reset(typetest_t *t, int duration_s, uint32_t seed)
{
    memset(t, 0, sizeof *t);
    t->duration_ms = duration_s * 1000;
    uint32_t rng = seed ? seed : 0x9E3779B9u;   /* xorshift は 0 から動かない */
    int last = -1;
    for (;;) {
        int w = (int)(next_random(&rng) % COUNT(words));
        if (w == last)
            continue;       /* 同じ単語を続けない */
        int n = (int)strlen(words[w]);
        if (t->len + n + 1 >= TYPETEST_TEXT_MAX)
            break;
        if (t->len > 0)
            t->text[t->len++] = ' ';
        memcpy(t->text + t->len, words[w], (size_t)n);
        t->len += n;
        last = w;
    }
    t->text[t->len] = '\0';
}

static void finish(typetest_t *t, uint32_t end_ms)
{
    t->finished = true;
    t->end_ms = end_ms;
}

void typetest_tick(typetest_t *t, uint32_t now_ms)
{
    if (t->started && !t->finished && now_ms - t->start_ms >= (uint32_t)t->duration_ms)
        finish(t, t->start_ms + (uint32_t)t->duration_ms);
}

void typetest_char(typetest_t *t, char c, uint32_t now_ms)
{
    if (c < 0x20 || c > 0x7E)
        return;
    typetest_tick(t, now_ms);   /* 時間のあとに届いた 1 打は数えない */
    if (t->finished || t->pos >= t->len)
        return;
    if (!t->started) {
        t->started = true;
        t->start_ms = now_ms;
    }
    bool ok = c == t->text[t->pos];
    t->mark[t->pos++] = ok ? TYPETEST_CORRECT : TYPETEST_WRONG;
    t->keystrokes++;
    if (!ok)
        t->wrong_keystrokes++;
    if (t->pos >= t->len)
        finish(t, now_ms);
}

void typetest_backspace(typetest_t *t)
{
    if (t->finished || t->pos == 0)
        return;
    t->mark[--t->pos] = TYPETEST_UNTYPED;
}

int typetest_time_left_ms(const typetest_t *t, uint32_t now_ms)
{
    if (t->finished)
        return 0;
    if (!t->started)
        return t->duration_ms;
    uint32_t elapsed = now_ms - t->start_ms;
    return elapsed >= (uint32_t)t->duration_ms ? 0 : t->duration_ms - (int)elapsed;
}

static int per_minute(int chars, int elapsed_ms)
{
    if (elapsed_ms <= 0)
        return 0;
    /* 文字 ÷ 5 ÷ 分。四捨五入 */
    return (int)(((int64_t)chars * 12000 + elapsed_ms / 2) / elapsed_ms);
}

void typetest_result(const typetest_t *t, uint32_t now_ms, typetest_result_t *out)
{
    memset(out, 0, sizeof *out);
    for (int i = 0; i < t->pos; i++) {
        if (t->mark[i] == TYPETEST_CORRECT)
            out->correct++;
        else
            out->wrong++;
    }
    if (t->started)
        out->elapsed_ms = (int)((t->finished ? t->end_ms : now_ms) - t->start_ms);
    out->wpm = per_minute(out->correct, out->elapsed_ms);
    out->raw_wpm = per_minute(out->correct + out->wrong, out->elapsed_ms);
    out->accuracy = t->keystrokes > 0
                        ? ((t->keystrokes - t->wrong_keystrokes) * 100 + t->keystrokes / 2) / t->keystrokes
                        : 100;
}
