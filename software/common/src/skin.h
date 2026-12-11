/*
 * スキン：System タブの Look で選ぶ見た目のうち、色と形を LVGL のテーマごと替えるもの。
 *   Steam ：スチームパンク風。真鍮と銅のボタン、焦げ茶の板、歯車の背景（background.c）
 *   Sport ：スポーツカーの内装風。黒地に白と赤。ピアノブラックのキー、選んでいるものは白（アルミ）、
 *           押すと動くボタンは赤、カーボン織りの背景、ヘッダーの下の縁に赤いライン 1 本
 *   Cyber ：サイバーパンクのコンソール風。黒に近い紺の地に、ネオンの水色の縁と字、押すと動くボタンは桃色の縁、
 *           選んでいるものは光る水色の縁。角はほとんど丸めない。桃色の床の格子と走査線の背景、ヘッダーの下に水色のライン
 *   Term  ：古い CRT 端末の画面風。黒に近い緑がかった地に、ミント色の蛍光体の細い枠と字、選んでいるものは
 *           ミント色の塗りつぶし、押すと動くボタンはアンバーの枠。角は丸めない。走査線の背景、ヘッダーの下に
 *           ミント色のライン。字はドットのフォント（fonts.h）
 * Plain と Glass は LVGL の既定のテーマ（暗い色）のままで、スキンは何も足さない。
 *
 * 仕組み：既定のテーマの上に重ねるテーマを 1 つ置き、部品が作られるたびに、種類ごとのスタイルを足す。
 * スキンでない間は、足したスタイルを部品ごとに効かないようにしておき（既定のテーマが見える）、見た目を
 * 替えたときに、作ってある部品をすべて切り替える。あとから作った部品（選ぶ画面など）も、いまの見た目になる。
 * （スタイルを空にして切る方法は使えない：LVGL は部品ごとに「どの項目が設定されているか」を覚えていて、
 * あとから足した項目（縁の太さ、グラデーション）が、ボタンの並びの中のボタンに効かない。そのため、
 * どのスキンも同じ項目を設定し、スキンの間では値だけを入れ替える。縁の太さも揃える。）
 * 部品に直に付けた色（lv_obj_set_style_...）はスキンより強いので、そういう所は見た目が変わったときに
 * 自分で塗り直す（ui.c の apply_look、widgets.c の widgets_set_look）。
 */
#ifndef SKJAR_SKIN_H
#define SKJAR_SKIN_H

#include "lvgl.h"
#include "settings.h"

/* スキンの色のうち、スキンの外（色を直に付けている所）でも使うもの */
typedef struct {
    uint32_t ground;        /* いちばん暗い地（画面、パッド、グラフ） */
    uint32_t text;          /* 地の字 */
    uint32_t panel;         /* 板（パネル） */
    uint32_t chip;          /* 札、溝 */
    uint32_t accent;        /* グラフの線、電光掲示板の字 */
    uint32_t badge;         /* News の札（字は黒） */
    /* 一覧のボタン（字が白のもの。Regulatory & licenses の項目）：普段と、選んでいるとき */
    uint32_t list_top, list_bottom, list_sel_top, list_sel_bottom, list_border;
    /* 字の色を変えずに「選んでいる」を見せる一覧（skjar-wifi の接続先）：選んでいる行の縁。地は chip */
    uint32_t focus;
    /* 押している間に重ねる色と濃さ。press_opa が 0 なら、ほかの見た目と同じく黒を重ねて暗くする。
     * 地が黒に近いスキン（Cyber、Term）は、暗くしても見分けられないので、明るい色を重ねて光らせる */
    uint32_t press;
    uint8_t press_opa;
    /* 見出し（時計、Media の曲名、Typing の WPM の数字）の字の差し色。0 なら地の字のまま */
    uint32_t heading;
} skin_colors_t;

/* look がスキン（Steam、Sport、Cyber、Term）ならその色、そうでなければ（Plain、Glass）NULL */
const skin_colors_t *skin_colors(look_t look);

/* 画面を作る前に呼ぶ（部品を作るときにスタイルを足すため） */
void skin_init(lv_display_t *disp);

/* 見た目を替える。作ってある部品も描き直す */
void skin_set(look_t look);

#endif /* SKJAR_SKIN_H */
