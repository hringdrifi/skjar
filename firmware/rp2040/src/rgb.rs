//! キーの RGB（SK6812MINI-E × 42。docs/design-decisions.md の 6.1）。
//!
//! 重ねる順（上が勝つ）：
//! 1. **CM0 のコマ**：UART で届いたコマ（隠し機能の動画、ポモドーロの区切りの点滅、Loop）。`LEDC` は色（42 キー ×
//!    R、G、B 各 0〜15。14 キーずつ 3 行に分かれて届く）、`LEDF` は白（42 キー × 明るさ 0〜15）。届かなくなって
//!    [`CM0_HOLD`] たったら、下の普段の光り方に戻る
//! 2. **表示**：Caps Lock が点いている間は Caps Lock のキーを、スペースの長押しなどで上のレイヤーにいる間は、
//!    そのレイヤーで割り当てのあるキーだけを光らせる（割り当ては cm0_link がキーマップから求める）
//! 3. **普段の光り方**：rmk-palettefx（Pascal Getreuer さんの QMK PaletteFx の移植）の光り方と、Amber の
//!    パレット。光り方・速さ・色は Vial のアプリの Lighting タブ（VialRGB）で変える（vialrgb.rs。初期値は
//!    Reactive の琥珀色）。押したキーは [`key_pressed`] で渡す（Reactive が使う）
//!
//! 消すとき：キーを [`IDLE_TIMEOUT`] 押さない、PC に打っていて PC がスリープした（`USB` が 0）、電流宣言で上限が
//! 0 になった、VialRGB で Disable にした（2 と 3 を消す）。CM0 のコマはそれでも出す。消したら LED の電源
//! （`RGB_EN`）も切る（消灯でも 42 個で約 40 mA 流れる）。キーを押すか、Vial で光り方を変えれば戻る。
//!
//! - データ線：GPIO17（`RGB_DATA`。PIO0 の SM0 と DMA_CH0 で出す。試作機は GPIO14）。基板では SN74AHCT1G125 で 5 V にする
//! - 電源：GPIO16（`RGB_EN`。High で ON。試作機は GPIO15）。電源を切っている間、データ線は Low のまま（PIO は送り終わると Low）
//! - 明るさの上限：全点灯で約 1.5 A になるので、1 色あたりの上限を電流宣言ごとに決める（power.rs の
//!   [`crate::power::rgb_max`]。docs/design-decisions.md の 2.4。値は仮で、実測後に決める）。コマを描くたびに読むので、
//!   上限が下がれば次のコマ（[`FRAME_PERIOD`] 以内）から暗くなる
//! - キーの位置：vial.json のキーの並びから build.rs が作る（`LED_POS`、0〜255）

use core::cell::{Cell, RefCell};

use embassy_futures::select::{Either4, select4};
use embassy_rp::gpio::Output;
use embassy_rp::peripherals::PIO0;
use embassy_rp::pio_programs::ws2812::{Grb, PioWs2812};
use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::channel::Channel;
use embassy_sync::signal::Signal;
use embassy_time::{Duration, Instant, Timer};
use log::{info, warn};
use rmk_palettefx::EffectState;
use rmk_palettefx::color::{Hsv, hsv_to_rgb};
use rmk_palettefx::effects::FrameParams;
use rmk_palettefx::layout::SliceLayout;
use rmk_palettefx::palette::{self, Palette, interp_color};
use smart_leds::RGB8;

use crate::vialrgb::{self, AMBER_HUE, Look, Settings};
use crate::{cm0_link, hid_i2c, usb_hid};

include!(concat!(env!("OUT_DIR"), "/led_layout.rs"));

pub const LEDS: usize = 42;
/// マトリクスの列の数（キーの番号 ＝ 行 × 6 ＋ 列）
const COLS: usize = 6;

/// 電源を入れてから光らせるまで待つ時間（ゲートのコンデンサでゆっくり ON にしているため）
const POWER_UP: Duration = Duration::from_millis(20);
/// CM0 のコマが届かなくなって、普段の光り方に戻るまで
const CM0_HOLD: Duration = Duration::from_millis(300);
/// 光っている間、コマを描き直す間隔（約 60 コマ / 秒）
const FRAME_PERIOD: Duration = Duration::from_millis(16);
/// キーをこれだけ押さなければ、普段の光り方を消す（画面を消すまでの初期値 15 分より短く）
const IDLE_TIMEOUT: Duration = Duration::from_secs(10 * 60);

// ---- 普段の光り方（光り方・速さ・色は vialrgb.rs の設定） ----

/// UI の Term の琥珀色（アクセントの色）に合わせる。VialRGB の Hue で色相を回す
const PALETTE: &Palette = &palette::AMBER;
/// Reactive が覚えておく、押したキーの数
const HITS: usize = 8;
/// レイヤーの表示で、割り当てのあるキーの明るさ（0〜255。Caps Lock は 255）
const LAYER_VAL: u8 = 160;

/// 1 コマ（マトリクスの順、R、G、B 各 0〜15）
type Frame = [[u8; 3]; LEDS];

/// いま CM0 から届いている色。`LEDC` は一部のキーだけを書き換えるので、覚えておく
static CURRENT: Mutex<CriticalSectionRawMutex, RefCell<Frame>> = Mutex::new(RefCell::new([[0; 3]; LEDS]));
/// CM0 のコマが届いた（届くたびに知らせる）
static FRAME: Signal<CriticalSectionRawMutex, Frame> = Signal::new();
static LIMIT_REDUCED: Signal<CriticalSectionRawMutex, ()> = Signal::new();
/// 押されたキー（マトリクスの 行 × 6 ＋ 列）
static KEY_HITS: Channel<CriticalSectionRawMutex, u8, 8> = Channel::new();

/// 表示（cm0_link がキーマップから求める）。ビットはキーの番号（行 × 6 ＋ 列）
#[derive(Clone, Copy, Default)]
struct Indicators {
    /// 上のレイヤーにいる（既定のレイヤーでない）
    upper_layer: bool,
    /// 今のレイヤーで割り当てのあるキー
    layer_keys: u64,
    /// 今のレイヤーで Caps Lock のキー（透過なら既定のレイヤーのもの）
    caps_keys: u64,
}

static INDICATORS: Mutex<CriticalSectionRawMutex, Cell<Indicators>> = Mutex::new(Cell::new(Indicators {
    upper_layer: false,
    layer_keys: 0,
    caps_keys: 0,
}));

/// 給電能力が下がったら、次のコマを待たずに点灯中の表示を暗くする
pub fn limit_reduced() {
    LIMIT_REDUCED.signal(());
}

/// 物理キーが押された（cm0_link の ActionEvent から。タッチキーは渡さない）
pub fn key_pressed(row: u8, col: u8) {
    let key = row as usize * COLS + col as usize;
    if col as usize >= COLS || key >= LEDS {
        return;
    }
    if KEY_HITS.try_send(key as u8).is_err() {
        warn!("rgb: key queue full");
    }
}

/// 表示を変える（cm0_link。レイヤーが変わったとき、Vial でキーマップを変えたとき）
pub fn set_indicators(upper_layer: bool, layer_keys: u64, caps_keys: u64) {
    INDICATORS.lock(|i| {
        i.set(Indicators {
            upper_layer,
            layer_keys,
            caps_keys,
        })
    });
}

/// 1 コマを白で光らせる（`LEDF`。cm0_link から呼ぶ）
pub fn show_frame(levels: [u8; LEDS]) {
    let frame = CURRENT.lock(|c| {
        let mut c = c.borrow_mut();
        for (k, &l) in c.iter_mut().zip(&levels) {
            *k = [l; 3];
        }
        *c
    });
    FRAME.signal(frame);
}

/// `first` 番目のキーから、`colors` の数だけ色を書き換えて光らせる（`LEDC`。cm0_link から呼ぶ）。
/// 範囲を越えていたら何もしないで false
pub fn show_colors(first: usize, colors: &[[u8; 3]]) -> bool {
    if first + colors.len() > LEDS {
        return false;
    }
    let frame = CURRENT.lock(|c| {
        let mut c = c.borrow_mut();
        c[first..first + colors.len()].copy_from_slice(colors);
        *c
    });
    FRAME.signal(frame);
    true
}

/// 数珠つなぎの順（DIN 側から n 番目の LED）に、どのキー（マトリクスの 行 × 6 ＋ 列）があるか。
/// 基板（hardware/pcb/skjar.kicad_pcb）の LED のつながりと、各 LED の 4.93 mm 下のスイッチから求めた
const LED_ORDER: [u8; LEDS] = [
    0, 1, 2, 3, 4, 5, 11, 10, 9, 8, 7, 6, 19, 20, 21, 22, 23, 17, 16, 15, 14, 13, 12, 24, 25, 26, 27, 28, 29,
    35, 34, 33, 32, 31, 18, 30, 39, 41, 40, 38, 37, 36,
];

/// 0〜15 を、見た目の明るさがそろうように 2 乗して 0〜`max` にする
fn level_to_pwm(level: u8, max: u8) -> u8 {
    let l = level.min(15) as u32;
    (l * l * max as u32 / (15 * 15)) as u8
}

/// 0〜255 を 0〜`max` にする
fn scale(v: u8, max: u8) -> u8 {
    (v as u32 * max as u32 / 255) as u8
}

/// Caps Lock が点いているか（今キーを送っている先が知らせてきた LED）
fn caps_lock_on() -> bool {
    let leds = if cm0_link::output_to_pc() { usb_hid::leds() } else { hid_i2c::leds() };
    leds & 0x02 != 0
}

/// 普段の光り方と表示を出してよいか（消す決まりはモジュールの先頭）
fn base_wanted(look: Look, last_key: Option<Instant>, max: u8) -> bool {
    let pc_asleep = cm0_link::output_to_pc() && !cm0_link::pc_connected();
    look != Look::Off && max > 0 && !pc_asleep && last_key.is_some_and(|t| t.elapsed() < IDLE_TIMEOUT)
}

/// 光り方の状態を作る（Solid と Off は rmk-palettefx を使わないので、何でもよい）
fn new_effect(look: Look) -> EffectState<HITS> {
    match look {
        Look::Gradient => EffectState::Gradient,
        Look::Flow => EffectState::flow(),
        Look::Vortex => EffectState::vortex(),
        Look::Ripple => EffectState::ripple(Instant::now().as_ticks()),
        Look::Sparkle => EffectState::sparkle(),
        Look::Reactive | Look::Solid | Look::Off => EffectState::reactive(),
    }
}

/// パレットの色相を、Hue が [`AMBER_HUE`] から離れた分だけ回す
fn tinted_palette(hue: u8) -> Palette {
    let shift = hue.wrapping_sub(AMBER_HUE);
    let mut p = *PALETTE;
    for stop in p.iter_mut() {
        *stop = (*stop & 0xff00) | (*stop as u8).wrapping_add(shift) as u16;
    }
    p
}

/// 普段の光り方と表示を、マトリクスの順で描く
fn draw_base(s: &Settings, effect: &mut EffectState<HITS>, layout: &SliceLayout, out: &mut [RGB8; LEDS]) {
    let palette = tinted_palette(s.hue);
    let mut hsv = [Hsv::default(); LEDS];
    if s.look() == Look::Solid {
        hsv.fill(Hsv::new(s.hue, s.sat, s.val));
    } else {
        let params = FrameParams {
            palette: &palette,
            speed: s.speed,
            sat: s.sat,
            val: s.val,
            timer_ms: Instant::now().as_millis() as u32,
        };
        effect.tick(layout, params, &mut hsv);
    }

    let ind = INDICATORS.lock(|i| i.get());
    let caps = caps_lock_on();
    // 表示はパレットの一番明るい色にする（光り方と同じ色の仲間で、目立つ）
    let layer_val = scale(LAYER_VAL, s.val);
    for (key, h) in hsv.iter_mut().enumerate() {
        let bit = 1u64 << key;
        if caps && ind.caps_keys & bit != 0 {
            *h = interp_color(&palette, 255, s.sat, s.val);
        } else if ind.upper_layer {
            *h = if ind.layer_keys & bit != 0 { interp_color(&palette, 255, s.sat, layer_val) } else { Hsv::default() };
        }
    }
    for (o, h) in out.iter_mut().zip(hsv) {
        let c = hsv_to_rgb(h);
        *o = RGB8::new(c.r, c.g, c.b);
    }
}

enum Wake {
    Frame(Frame),
    Key(u8),
    /// Vial で光り方を変えた
    Settings,
    Tick,
}

pub async fn run(mut leds: PioWs2812<'static, PIO0, 0, LEDS, Grb>, mut power: Output<'static>) -> ! {
    let layout = SliceLayout::new(&LED_POS);
    let mut settings = vialrgb::settings();
    let mut effect = new_effect(settings.look());
    // 起動直後は、キーを押すまで普段の光り方を出さない
    let mut last_key: Option<Instant> = None;
    let mut cm0: Option<(Frame, Instant)> = None;
    let mut lit = false;
    let off = [RGB8::default(); LEDS];

    loop {
        let max = crate::power::rgb_max();
        let now_settings = vialrgb::settings();
        if now_settings.look() != settings.look() {
            effect = new_effect(now_settings.look());
        }
        settings = now_settings;
        if matches!(cm0, Some((_, until)) if Instant::now() >= until) {
            cm0 = None;
            // 次に一部のキーだけ届いても、前の色が残って光らないように
            CURRENT.lock(|c| *c.borrow_mut() = [[0; 3]; LEDS]);
        }
        let base = base_wanted(settings.look(), last_key, max);
        let want = cm0.is_some() || base;

        if want && !lit {
            info!("rgb: on");
            power.set_high();
            Timer::after(POWER_UP).await;
            lit = true;
        } else if !want && lit {
            leds.write(&off).await;
            power.set_low();
            lit = false;
            info!("rgb: off");
        }

        if lit {
            // マトリクスの順で 1 コマ作り、数珠つなぎの順に並べ直す
            let mut keys = [RGB8::default(); LEDS];
            if let Some((frame, _)) = &cm0 {
                for (k, &[r, g, b]) in keys.iter_mut().zip(frame) {
                    *k = RGB8::new(level_to_pwm(r, max), level_to_pwm(g, max), level_to_pwm(b, max));
                }
            } else {
                draw_base(&settings, &mut effect, &layout, &mut keys);
                for k in keys.iter_mut() {
                    *k = RGB8::new(scale(k.r, max), scale(k.g, max), scale(k.b, max));
                }
            }
            let mut chain = [RGB8::default(); LEDS];
            for (c, &key) in chain.iter_mut().zip(&LED_ORDER) {
                *c = keys[key as usize];
            }
            leds.write(&chain).await;
        }

        // 光っている間はコマの間隔で描き直す。消えている間は、CM0 のコマかキーか設定の変更を待つ
        let wake = if lit {
            match select4(FRAME.wait(), KEY_HITS.receive(), vialrgb::CHANGED.wait(), Timer::after(FRAME_PERIOD)).await
            {
                Either4::First(f) => Wake::Frame(f),
                Either4::Second(k) => Wake::Key(k),
                Either4::Third(()) => Wake::Settings,
                Either4::Fourth(()) => Wake::Tick,
            }
        } else {
            match select4(FRAME.wait(), KEY_HITS.receive(), vialrgb::CHANGED.wait(), LIMIT_REDUCED.wait()).await {
                Either4::First(f) => Wake::Frame(f),
                Either4::Second(k) => Wake::Key(k),
                Either4::Third(()) => Wake::Settings,
                Either4::Fourth(()) => Wake::Tick,
            }
        };
        LIMIT_REDUCED.reset();
        match wake {
            // 上限の変更による描き直しでは、CM0 のコマの期限を延ばさない（Tick と同じ扱い）
            Wake::Frame(f) => cm0 = Some((f, Instant::now() + CM0_HOLD)),
            Wake::Key(k) => {
                let now = Instant::now();
                last_key = Some(now);
                let (x, y) = LED_POS[k as usize];
                effect.record_hit(x, y, now.as_millis() as u32);
            }
            // 変えた光り方がすぐ見えるように、キーを押したのと同じに扱う
            Wake::Settings => last_key = Some(Instant::now()),
            Wake::Tick => {}
        }
    }
}
