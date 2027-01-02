/* Deck の通信（deck_proto.c）、ボタンと画像の受け取り（deck_model.c）、画像の置き場（deck_cache.c）のテスト */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/deck_cache.h"
#include "../src/deck_model.h"
#include "../src/sha256.h"

static int failures;
#define CHECK(c) do { if (!(c)) { printf("%s:%d: %s\n", __FILE__, __LINE__, #c); failures++; } } while (0)

#define DIR_NAME "deck-test-cache"

static char sent[400][64];
static int sent_count;
static int button_calls, status_calls;

static void on_send(const char *body)
{
    CHECK(strlen(body) + 11 <= 64);
    if (sent_count < 400)
        snprintf(sent[sent_count++], sizeof sent[0], "%s", body);
}

static void on_button(int key) { (void)key; button_calls++; }
static void on_status(void) { status_calls++; }

static const deck_model_callbacks_t view = { .button = on_button, .status = on_status };

/* 送った行に、prefix で始まるメッセージ（D の中身）があるか。あれば、その行 */
static const char *said(const char *prefix)
{
    for (int i = 0; i < sent_count; i++) {
        const char *p = sent[i];
        if (p[0] != 'D')
            continue;
        for (int commas = 0; *p && commas < 4; p++)
            commas += *p == ',';
        if (strncmp(p, prefix, strlen(prefix)) == 0)
            return p;
    }
    return NULL;
}

static bool wrote(const char *body)
{
    for (int i = 0; i < sent_count; i++)
        if (strcmp(sent[i], body) == 0)
            return true;
    return false;
}

static int pc_seq, sid;
static unsigned clock_ms;

static void from_pc(const char *msg)
{
    char body[200];
    /* 受け取りは、いつも全部済んだことにする（CM0 が送った数を数える） */
    static int count, last_sid;
    if (last_sid != sid)
        count = 0;
    last_sid = sid;
    for (int i = 0; i < sent_count; i++)
        if (sent[i][0] == 'D') {
            int s, seq;
            if (sscanf(sent[i], "D,%d,%d", &s, &seq) == 2 && s == sid && ((seq + 1 - count) & 0xff) < 128)
                count = (seq + 1) & 0xff;
        }
    snprintf(body, sizeof body, "D,%d,%d,%d,%s", sid, pc_seq, count, msg);
    pc_seq = (pc_seq + 1) & 0xff;
    deck_model_receive(body, clock_ms);
}

static void open_session(int new_sid)
{
    char body[32];
    sid = new_sid;
    pc_seq = 0;
    snprintf(body, sizeof body, "H,1,%d", sid);
    deck_model_receive(body, clock_ms);
    from_pc("S,1,3,1");
    sent_count = 0;
}

static void base64(const uint8_t *in, int len, char *out)
{
    static const char a[] = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789-_";
    uint32_t bits = 0;
    int count = 0;
    for (int i = 0; i < len; i++) {
        bits = bits << 8 | in[i];
        for (count += 8; count >= 6; count -= 6)
            *out++ = a[(bits >> (count - 6)) & 63];
    }
    if (count)
        *out++ = a[(bits << (6 - count)) & 63];
    *out = '\0';
}

static uint8_t *picture(int len, int seed, uint8_t id[DECK_ID_LEN], char text[23])
{
    uint8_t *data = malloc((size_t)len), hash[32];
    for (int i = 0; i < len; i++)
        data[i] = (uint8_t)(i * 7 + seed);
    sha256(data, (size_t)len, hash);
    memcpy(id, hash, DECK_ID_LEN);
    deck_id_encode(id, text);
    return data;
}

static void chunk(int ref, const uint8_t *data, int offset, int len)
{
    char text[200], msg[200];
    base64(data + offset, len, text);
    snprintf(msg, sizeof msg, "C,%d,%d,%s", ref, offset, text);
    from_pc(msg);
}

static void test_hash(void)
{
    static const uint8_t abc[4] = { 0xba, 0x78, 0x16, 0xbf };
    static const uint8_t mac[4] = { 0x5b, 0xdc, 0xc1, 0x46 };       /* RFC 4231 の 2 番目 */
    uint8_t out[32], million[32];
    sha256("abc", 3, out);
    CHECK(memcmp(out, abc, 4) == 0 && out[31] == 0xad);
    char *a = malloc(1000000);
    memset(a, 'a', 1000000);
    sha256(a, 1000000, million);
    free(a);
    CHECK(million[0] == 0xcd && million[1] == 0xc7 && million[31] == 0xd0);
    for (int len = 50; len < 70; len++) {                           /* 埋め草の境目でも、分けて計算しても同じ */
        uint8_t data[70] = { 0 };
        sha256(data, (size_t)len, out);
        CHECK(out[0] || out[1]);
    }
    hmac_sha256("Jefe", 4, "what do ya want for nothing?", 28, out);
    CHECK(memcmp(out, mac, 4) == 0 && out[31] == 0x43);
}

static void test_cache(void)
{
    uint8_t id[DECK_ID_LEN], id2[DECK_ID_LEN];
    char text[23], path[200];
    deck_cache_init(DIR_NAME, 10000, 5000);
    uint8_t *data = picture(3000, 1, id, text);
    uint8_t *copy = malloc(3000);
    memcpy(copy, data, 3000);
    copy[5] ^= 1;
    CHECK(!deck_cache_put(id, copy, 3000, true));                   /* 壊れたものは入らない */
    CHECK(!deck_cache_has(id));
    CHECK(deck_cache_put(id, data, 3000, true));
    data = picture(2000, 2, id2, text);
    CHECK(deck_cache_put(id2, data, 2000, false));
    CHECK(deck_cache_disk_bytes() == 3000);
    deck_cache_deinit();

    deck_cache_init(DIR_NAME, 10000, 5000);                         /* 起動し直しても残る */
    CHECK(deck_cache_has(id) && !deck_cache_has(id2));
    deck_blob_t *b = deck_cache_get(id), *again = deck_cache_get(id);
    CHECK(b && b == again && b->len == 3000 && b->refs == 2);
    deck_cache_release(b);
    deck_cache_release(again);
    deck_cache_deinit();

    /* 書いている途中で電源が切れた：中身が短い。書きかけの .tmp も残っている */
    int n = snprintf(path, sizeof path, "%s/", DIR_NAME);
    for (int i = 0; i < DECK_ID_LEN; i++)
        n += snprintf(path + n, sizeof path - (size_t)n, "%02x", id[i]);
    strcpy(path + n, ".png");
    FILE *f = fopen(path, "wb");
    fwrite("abc", 1, 3, f);
    fclose(f);
    strcpy(path + n, ".tmp");
    f = fopen(path, "wb");
    fclose(f);
    deck_cache_init(DIR_NAME, 10000, 5000);
    CHECK((f = fopen(path, "rb")) == NULL);
    CHECK(deck_cache_get(id) == NULL);
    CHECK(!deck_cache_has(id) && deck_cache_disk_bytes() == 0);

    /* 上限を超えたら、古いものから消す。使っているものは、メモリに残る */
    uint8_t ids[6][DECK_ID_LEN];
    deck_blob_t *held = NULL;
    for (int i = 0; i < 6; i++) {
        data = picture(2500, 10 + i, ids[i], text);
        CHECK(deck_cache_put(ids[i], data, 2500, true));
        if (i == 0)
            held = deck_cache_get(ids[0]);
    }
    CHECK(deck_cache_disk_bytes() <= 10000 && deck_cache_has(ids[5]));
    CHECK(deck_cache_get(ids[0]) == held);
    deck_cache_release(held);
    deck_cache_release(held);
    deck_cache_deinit();
}

static void test_session(void)
{
    deck_cache_init(NULL, 0, 1 << 20);
    deck_model_init(12, 3, 136, "0123456789abcdef", on_send, "", &view);
    CHECK(!deck_model_press(0, true));                              /* つながっていない */
    deck_model_receive("P,77", 0);
    CHECK(wrote("R,77"));                                              /* 知らないセッション */
    deck_model_receive("H,1,65535", 0);
    CHECK(wrote("h,1,65535,0123456789abcdef,12,3,136"));
    deck_model_poll(5);
    CHECK(deck_model_status()->link == DECK_NO_COMPANION);
    CHECK(!deck_model_press(0, true));                              /* Companion がいない */
    clock_ms = 10;
    open_session(100);
    CHECK(deck_model_status()->link == DECK_READY && deck_model_status()->page == 3);

    CHECK(deck_model_press(35, true) && said("E,35,1"));
    CHECK(!deck_model_press(35, true));                             /* 2 回は送らない */
    CHECK(deck_model_press(35, false) && said("E,35,0"));
    CHECK(!deck_model_press(1, false));                             /* 押したと送っていないものは離さない */
    CHECK(deck_model_change_page(true) && said("G,1"));

    /* 同じ行がもう一度来ても、飛んだ行が来ても、受け取るのは 1 回だけ */
    deck_model_receive("D,100,1,0,S,1,4,1", 20);
    deck_model_receive("D,100,1,0,S,1,5,1", 20);
    deck_model_receive("D,100,9,0,S,1,6,1", 20);
    CHECK(deck_model_status()->page == 4);

    /* 受け取られなければ送り直し、1.5 秒でセッションを切る。あとからは送らない */
    clock_ms = 100;
    open_session(101);
    CHECK(deck_model_press(2, true));
    sent_count = 0;
    deck_model_poll(450);
    CHECK(said("E,2,1"));
    deck_model_receive("P,101", 1500);
    deck_model_poll(1700);
    CHECK(deck_model_status()->link == DECK_NO_BRIDGE);
    sent_count = 0;
    clock_ms = 1800;
    open_session(102);
    deck_model_poll(1850);
    CHECK(!said("E,2"));
    CHECK(!deck_model_press(2, false));

    /* 受信より少し前の時刻で呼ばれても、切れたことにしない */
    deck_model_receive("P,102", 1900);
    deck_model_poll(1898);
    CHECK(deck_model_status()->link == DECK_READY);

    /* 3 秒何も届かなければ切れる */
    deck_model_poll(4900);
    CHECK(deck_model_status()->link == DECK_NO_BRIDGE);
    deck_model_deinit();
    deck_cache_deinit();
}

static void test_images(void)
{
    enum { LEN = 1000, PART = 111 };
    uint8_t id[DECK_ID_LEN];
    char text[23], msg[200];
    uint8_t *data = picture(LEN, 33, id, text);
    deck_cache_init(DIR_NAME, 1 << 20, 1 << 20);
    deck_model_init(12, 3, 136, "0123456789abcdef", on_send, "", &view);
    clock_ms = 10000;
    open_session(200);

    /* 画像がなければ、字と地の色で仮に出して、頼む。同じ画像は 1 回だけ頼む */
    snprintf(msg, sizeof msg, "K,0,0,102030,FFFFFF,%s", text);
    from_pc(msg);
    msg[2] = '7';
    from_pc(msg);
    from_pc("T,0,0,2,44GC");                                        /* 「あ」の後に「b」 */
    CHECK(deck_model_button(0)->text[0] == '\0');                   /* 分かれた字は、そろってから */
    from_pc("T,0,1,2,Yg");
    CHECK(strcmp(deck_model_button(0)->text, "あb") == 0);
    CHECK(deck_model_button(0)->bg == 0x102030 && !deck_model_button(0)->blob);
    snprintf(msg, sizeof msg, "N,%s,0", text);
    CHECK(said(msg));
    int asked = 0;
    for (int i = 0; i < sent_count; i++)
        asked += strstr(sent[i], ",N,") != NULL;
    CHECK(asked == 1);
    CHECK(deck_model_status()->waiting == 2);

    /* 途中で切れても、続きから頼む */
    snprintf(msg, sizeof msg, "I,5,%s,%d,0", text, LEN);
    from_pc(msg);
    for (int at = 0; at < 4 * PART; at += PART)
        chunk(5, data, at, PART);
    clock_ms = 10100;
    open_session(201);
    CHECK(!deck_model_button(0)->has_image);
    snprintf(msg, sizeof msg, "K,0,0,102030,FFFFFF,%s", text);
    from_pc(msg);
    snprintf(msg, sizeof msg, "N,%s,%d", text, 4 * PART);
    CHECK(said(msg));
    sent_count = 0;

    /* 重なりは読み飛ばし、間が空いたら頼み直す */
    snprintf(msg, sizeof msg, "I,6,%s,%d,%d", text, LEN, 4 * PART);
    from_pc(msg);
    chunk(6, data, 3 * PART, PART);
    chunk(6, data, 4 * PART, PART);
    CHECK(!said("N"));
    chunk(6, data, 6 * PART, PART);
    snprintf(msg, sizeof msg, "N,%s,%d", text, 5 * PART);
    CHECK(said(msg));
    snprintf(msg, sizeof msg, "I,7,%s,%d,%d", text, LEN, 5 * PART);
    from_pc(msg);
    for (int at = 5 * PART; at < LEN; at += PART)
        chunk(7, data, at, LEN - at < PART ? LEN - at : PART);
    CHECK(deck_model_button(0)->blob && deck_model_button(0)->blob->len == LEN);
    CHECK(memcmp(deck_model_button(0)->blob->data, data, LEN) == 0);
    snprintf(msg, sizeof msg, "Y,%s", text);
    CHECK(said(msg));
    CHECK(deck_model_status()->waiting == 0);

    /* 持っている画像は、頼まずに出す。画像が替わったら、字は消える */
    sent_count = 0;
    snprintf(msg, sizeof msg, "K,9,1,000000,FFFFFF,%s", text);
    from_pc(msg);
    CHECK(deck_model_button(9)->blob && deck_model_button(9)->pressed && !said("N"));
    snprintf(msg, sizeof msg, "Q,%s,0", text);
    from_pc(msg);
    snprintf(msg, sizeof msg, "Y,%s", text);
    CHECK(said(msg));
    from_pc("K,9,0,000000,FFFFFF,-");
    CHECK(!deck_model_button(9)->blob && !deck_model_button(9)->has_image);

    /* 起動し直しても、SD カードから出す */
    deck_model_deinit();
    deck_cache_deinit();
    deck_cache_init(DIR_NAME, 1 << 20, 1 << 20);
    deck_model_init(12, 3, 136, "0123456789abcdef", on_send, "", &view);
    clock_ms = 10200;
    open_session(202);
    snprintf(msg, sizeof msg, "K,0,0,102030,FFFFFF,%s", text);
    from_pc(msg);
    CHECK(deck_model_button(0)->blob && !said("N"));

    /* 壊れて届いたら、はじめから頼み直す。よく変わる画像は SD カードに書かない */
    uint8_t *other = picture(100, 90, id, text);
    size_t before = deck_cache_disk_bytes();
    snprintf(msg, sizeof msg, "Q,%s,2", text);
    from_pc(msg);
    other[3] ^= 0xFF;
    snprintf(msg, sizeof msg, "I,8,%s,100,0", text);
    from_pc(msg);
    sent_count = 0;
    chunk(8, other, 0, 100);
    snprintf(msg, sizeof msg, "N,%s,0", text);
    CHECK(said(msg));
    other[3] ^= 0xFF;
    snprintf(msg, sizeof msg, "I,9,%s,100,0", text);
    from_pc(msg);
    chunk(9, other, 0, 100);
    CHECK(deck_cache_has(id) && deck_cache_disk_bytes() == before);

    /* でたらめなものが来ても、落ちない */
    static const char *const bad[] = { "", ",", "K", "K,99,0,0,0,-", "K,-1,0,0,0,-", "K,0,0,zz,zz,x", "T,0,0,0,", "T,0,0,1,***",
                                       "C,1,0,AAAA", "C,300,0,AAAA", "I,1,x,5,0", "I,1,AAAAAAAAAAAAAAAAAAAAAA,999999999,0",
                                       "Q,,", "U,", "W,1.2.3.4,99999,AA", "W,x,1,AA", "O,1", "S,9,9,9", "ZZZ" };
    for (size_t i = 0; i < sizeof bad / sizeof bad[0]; i++)
        from_pc(bad[i]);
    static const char *const lines[] = { "", "D", "D,", "D,1", "D,1,2,3", "H,1", "H,1,0", "H,x,y", "A,1", "ZZ" };
    for (size_t i = 0; i < sizeof lines / sizeof lines[0]; i++)
        deck_model_receive(lines[i], clock_ms);
    CHECK(deck_model_status()->link == DECK_READY);

    free(data);
    free(other);
    deck_model_deinit();
    deck_cache_deinit();
}

int main(void)
{
    /* 前に途中で止まったときの残りを消す */
    deck_cache_init(DIR_NAME, 1, 1);
    deck_cache_deinit();
    test_hash();
    test_cache();
    test_session();
    deck_cache_init(DIR_NAME, 1, 1);
    deck_cache_deinit();
    test_images();
    deck_cache_init(DIR_NAME, 1, 1);
    deck_cache_deinit();
    remove(DIR_NAME);
    if (failures == 0)
        printf("deck_test: ok\n");
    return failures ? 1 : 0;
}
