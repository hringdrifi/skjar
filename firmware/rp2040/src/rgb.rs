//! キーの RGB（SK6812MINI-E × 42。docs/design-decisions.md の 6.1）。
//!
//! いまは CM0 の UI の指示どおりに光らせるだけ（隠し機能の動画、ポモドーロの区切りの点滅）。CM0 から UART で
//! コマが届くと光らせる：`LEDC` は色（42 キー × R、G、B 各 0〜15。14 キーずつ 3 行に分かれて届く）、
//! `LEDF` は白（42 キー × 明るさ 0〜15）。届かなくなって [`IDLE_OFF`] たったら消して、LED の電源
//! （`RGB_EN`）を切る。
//!
//! - データ線：GPIO17（`RGB_DATA`。PIO0 の SM0 と DMA_CH0 で出す。試作機は GPIO14）。基板では SN74AHCT1G125 で 5 V にする
//! - 電源：GPIO16（`RGB_EN`。High で ON。試作機は GPIO15）。電源を切っている間、データ線は Low のまま（PIO は送り終わると Low）
//! - 明るさの上限：全点灯で約 1.5 A になるので、1 色あたりの上限を電流宣言ごとに決める（power.rs の
//!   [`crate::power::rgb_max`]。docs/design-decisions.md の 2.4。値は仮で、実測後に決める）

use embassy_futures::select::{Either3, select3};
use embassy_rp::gpio::Output;
use embassy_rp::peripherals::PIO0;
use embassy_rp::pio_programs::ws2812::{Grb, PioWs2812};
use core::cell::RefCell;

use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::signal::Signal;
use embassy_time::{Duration, Instant, Timer};
use log::info;
use smart_leds::RGB8;

pub const LEDS: usize = 42;

/// 電源を入れてから光らせるまで待つ時間（ゲートのコンデンサでゆっくり ON にしているため）
const POWER_UP: Duration = Duration::from_millis(20);
/// コマが届かなくなって、これだけたったら消す
const IDLE_OFF: Duration = Duration::from_millis(300);

/// 数珠つなぎの順（DIN 側から n 番目の LED）に、どのキー（マトリクスの 行 × 6 ＋ 列）があるか。
/// 基板（hardware/pcb/skjar.kicad_pcb）の LED のつながりと、各 LED の 4.93 mm 下のスイッチから求めた
const LED_ORDER: [u8; LEDS] = [
    0, 1, 2, 3, 4, 5, 11, 10, 9, 8, 7, 6, 19, 20, 21, 22, 23, 17, 16, 15, 14, 13, 12, 24, 25, 26, 27, 28, 29,
    35, 34, 33, 32, 31, 18, 30, 39, 41, 40, 38, 37, 36,
];

/// 1 コマ（マトリクスの順、R、G、B 各 0〜15）
type Frame = [[u8; 3]; LEDS];

/// いま光らせている色。`LEDC` は一部のキーだけを書き換えるので、覚えておく
static CURRENT: Mutex<CriticalSectionRawMutex, RefCell<Frame>> = Mutex::new(RefCell::new([[0; 3]; LEDS]));
/// 光らせるコマ（届くたびに知らせる）
static FRAME: Signal<CriticalSectionRawMutex, Frame> = Signal::new();
static LIMIT_REDUCED: Signal<CriticalSectionRawMutex, ()> = Signal::new();

/// 給電能力が下がったら、次のコマを待たずに点灯中の表示を暗くする
pub fn limit_reduced() {
    LIMIT_REDUCED.signal(());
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

/// 0〜15 を、見た目の明るさがそろうように 2 乗して 0〜`max` にする
fn level_to_pwm(level: u8, max: u8) -> u8 {
    let l = level.min(15) as u32;
    (l * l * max as u32 / (15 * 15)) as u8
}

pub async fn run(mut leds: PioWs2812<'static, PIO0, 0, LEDS, Grb>, mut power: Output<'static>) -> ! {
    let off = [RGB8::default(); LEDS];
    loop {
        let mut frame = FRAME.wait().await;
        info!("rgb: on");
        power.set_high();
        Timer::after(POWER_UP).await;
        let mut off_at = Instant::now() + IDLE_OFF;
        loop {
            // ここまでの上限変更は直後の読み取りに含まれる
            LIMIT_REDUCED.reset();
            let max = crate::power::rgb_max();
            let mut colors = [RGB8::default(); LEDS];
            for (chain, &key) in LED_ORDER.iter().enumerate() {
                let [r, g, b] = frame[key as usize];
                colors[chain] = RGB8::new(level_to_pwm(r, max), level_to_pwm(g, max), level_to_pwm(b, max));
            }
            leds.write(&colors).await;
            match select3(FRAME.wait(), Timer::at(off_at), LIMIT_REDUCED.wait()).await {
                Either3::First(next) => {
                    frame = next;
                    off_at = Instant::now() + IDLE_OFF;
                }
                Either3::Second(()) => break,
                // 上限変更による再送では、自動消灯の期限を延ばさない
                Either3::Third(()) => {}
            }
        }
        leds.write(&off).await;
        power.set_low();
        // 次に一部のキーだけ届いても、前の色が残って光らないように
        CURRENT.lock(|c| *c.borrow_mut() = [[0; 3]; LEDS]);
        info!("rgb: off");
    }
}
