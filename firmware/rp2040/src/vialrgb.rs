//! VialRGB（Vial のアプリの Lighting タブで、キーの RGB の普段の光り方を変える）。
//!
//! Vial のアプリは、VIA の照明の命令（0x07 設定、0x08 読み出し、0x09 保存）の 2 バイト目に VialRGB の番号を
//! 入れて送ってくる（vial.json の `"lighting": "vialrgb"`）。RMK 0.9.0 はこの命令を受けないので、vial.rs が
//! RMK に渡す前に見分けて [`handle`] に回し、答えを差し替える。
//!
//! RMK の次の版（rmk-rs/rmk#1550 の `VialService::with_custom_handler`）が出たら、その標準の口に切り替える
//! （[`handle`] は #1550 の handler と同じ形にしてある。vial.rs の横取りを消して、ここを渡す）。
//!
//! 光り方（VialRGB の番号は Vial のアプリが名前を持つ決まった番号。光り方を、名前の近いものに当てる）。
//! 日本語の名前のものは SKJÁR で足した光り方（patterns.rs）、ほかは rmk-palettefx：
//!
//! | Vial の表示 | 番号 | 光り方 |
//! |---|---|---|
//! | Disable | 0 | 消す（Caps Lock とレイヤーの表示も。CM0 のコマは出す） |
//! | Solid Color | 2 | 全部のキーを選んだ色で |
//! | Gradient Left Right | 5 | Gradient |
//! | Breathing | 6 | 呼吸（選んだ色で） |
//! | Band Val | 8 | Flow |
//! | Band Spiral Val | 12 | Vortex |
//! | Cycle Left Right | 14 | 流れる虹 |
//! | Rainbow Moving Chevron | 16 | 山形の虹 |
//! | Cycle Out In | 17 | 広がる虹 |
//! | Cycle Spiral | 20 | 渦の虹 |
//! | Raindrops | 24 | Ripple |
//! | Hue Wave | 28 | オーロラ（緑〜紫） |
//! | Typing Heatmap | 29 | ヒートマップ（黒 → 赤 → 琥珀 → 白） |
//! | Digital Rain | 30 | デジタルレイン（選んだ色で） |
//! | Solid Reactive Simple | 31 | Reactive（初期値） |
//! | Solid Reactive Multicross | 36 | 十字（打ったキーから縦横に光が走る） |
//! | Multisplash | 40 | 虹の波紋（打ったキーから虹色の輪が広がる） |
//! | Solid Multisplash | 42 | 波紋（打ったキーから輪が広がる） |
//! | Pixel Rain | 43 | Sparkle |
//!
//! 色（Hue）はパレット（Amber）の色相を回す（初期値 [`AMBER_HUE`] で、元の琥珀色）。オーロラとヒートマップの色も
//! 同じだけ回り、虹色には効かない。Sat と Brightness は
//! パレットの彩度と明るさに掛ける。Speed はそのまま。電流の上限（power.rs）は、このあとで別にかかる。
//!
//! 変えた値は、アプリの Save を押すとフラッシュに残す（RMK の Storage のすぐ後ろの 1 セクタ。[`SETTINGS_ADDR`]）。
//! 押さなければ、次に電源を入れたとき元に戻る。

use core::cell::Cell;

use embassy_embedded_hal::flash::partition::Partition;
use embassy_rp::flash::{Async, ERASE_SIZE, Flash};
use embassy_rp::peripherals::FLASH;
use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::signal::Signal;
use embedded_storage_async::nor_flash::{NorFlash, ReadNorFlash};
use log::{info, warn};

use crate::FLASH_SIZE;

/// VialRGB のやり取りの版（Vial のアプリは 1 しか受けない）
const PROTOCOL_VERSION: u16 = 1;
/// Brightness の上限（アプリのつまみの右端）。電流の上限は別にかかるので、ここでは絞らない
const MAX_BRIGHTNESS: u8 = 255;

/// VialRGB の番号（`get` の 2 バイト目）
const GET_INFO: u8 = 0x40;
const GET_MODE: u8 = 0x41;
const GET_SUPPORTED: u8 = 0x42;
/// VialRGB の番号（`set` の 2 バイト目）
const SET_MODE: u8 = 0x41;

/// 普段の光り方（rgb.rs が描く）
#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Look {
    Off,
    Solid,
    Gradient,
    Flow,
    Vortex,
    Ripple,
    Reactive,
    Sparkle,
    Breathing,
    RainbowFlow,
    RainbowChevron,
    RainbowOutIn,
    RainbowSpiral,
    RainbowSplash,
    Splash,
    Cross,
    Heatmap,
    DigitalRain,
    Aurora,
}

/// 受ける VialRGB の番号と光り方（番号の小さい順。モジュールの先頭の表）
const MODES: [(u16, Look); 19] = [
    (0, Look::Off),
    (2, Look::Solid),
    (5, Look::Gradient),
    (6, Look::Breathing),
    (8, Look::Flow),
    (12, Look::Vortex),
    (14, Look::RainbowFlow),
    (16, Look::RainbowChevron),
    (17, Look::RainbowOutIn),
    (20, Look::RainbowSpiral),
    (24, Look::Ripple),
    (28, Look::Aurora),
    (29, Look::Heatmap),
    (30, Look::DigitalRain),
    (31, Look::Reactive),
    (36, Look::Cross),
    (40, Look::RainbowSplash),
    (42, Look::Splash),
    (43, Look::Sparkle),
];

/// Amber のパレットの琥珀色の色相（Hue をこの値にすると、パレットをそのまま使う）
pub const AMBER_HUE: u8 = 27;

/// 光り方の設定（VialRGB の mode、speed、HSV）
#[derive(Clone, Copy, PartialEq, Eq)]
pub struct Settings {
    pub mode: u16,
    pub speed: u8,
    pub hue: u8,
    pub sat: u8,
    pub val: u8,
}

impl Settings {
    pub fn look(&self) -> Look {
        look_of(self.mode).unwrap_or(Look::Reactive)
    }
}

/// 初期値：Reactive、Amber（UI の Term の琥珀色に合わせる。docs/design-decisions.md の 6.1）
const DEFAULT: Settings = Settings {
    mode: 31,
    speed: 128,
    hue: AMBER_HUE,
    sat: 255,
    val: 255,
};

static SETTINGS: Mutex<CriticalSectionRawMutex, Cell<Settings>> = Mutex::new(Cell::new(DEFAULT));
/// Vial のアプリで設定が変わった（rgb.rs が描き直す）
pub static CHANGED: Signal<CriticalSectionRawMutex, ()> = Signal::new();
/// Vial のアプリで Save が押された
static SAVE: Signal<CriticalSectionRawMutex, ()> = Signal::new();

pub fn settings() -> Settings {
    SETTINGS.lock(|s| s.get())
}

fn look_of(mode: u16) -> Option<Look> {
    MODES.iter().find(|(id, _)| *id == mode).map(|(_, l)| *l)
}

/// VIA の照明の命令（0x07 / 0x08 / 0x09）
#[derive(Clone, Copy)]
pub enum Command {
    Set,
    Get,
    Save,
}

impl Command {
    pub fn from_via(id: u8) -> Option<Self> {
        match id {
            0x07 => Some(Self::Set),
            0x08 => Some(Self::Get),
            0x09 => Some(Self::Save),
            _ => None,
        }
    }
}

/// VialRGB の命令を 1 つ受ける。`data` は要求の VIA の命令の番号より後（`data[0]` が VialRGB の番号）、
/// `out` は答えの同じところで、呼ぶ側が `data` を写してから渡す（知らない番号は、そのまま返す）。
/// 受けたら true
pub fn handle(cmd: Command, data: &[u8], out: &mut [u8]) -> bool {
    if data.is_empty() || out.len() < data.len() {
        return false;
    }
    match cmd {
        Command::Get => get(data, out),
        Command::Set => set(data),
        Command::Save => SAVE.signal(()),
    }
    true
}

fn get(data: &[u8], out: &mut [u8]) {
    let args = &mut out[1..];
    match data[0] {
        GET_INFO if args.len() >= 3 => {
            args[..2].copy_from_slice(&PROTOCOL_VERSION.to_le_bytes());
            args[2] = MAX_BRIGHTNESS;
        }
        GET_MODE if args.len() >= 6 => {
            let s = settings();
            args[..2].copy_from_slice(&s.mode.to_le_bytes());
            args[2..6].copy_from_slice(&[s.speed, s.hue, s.sat, s.val]);
        }
        // 番号が `gt` より大きいものを並べ、残りは 0xFF で埋める（アプリは 0xFFFF を見るまで尋ね続ける）
        GET_SUPPORTED if data.len() >= 3 => {
            let gt = u16::from_le_bytes([data[1], data[2]]);
            args.fill(0xFF);
            let ids = MODES.iter().map(|(id, _)| *id).filter(|&id| id > gt);
            for (slot, id) in args.chunks_exact_mut(2).zip(ids) {
                slot.copy_from_slice(&id.to_le_bytes());
            }
        }
        _ => {}
    }
}

fn set(data: &[u8]) {
    if data[0] != SET_MODE || data.len() < 7 {
        return;
    }
    let mode = u16::from_le_bytes([data[1], data[2]]);
    let new = SETTINGS.lock(|s| {
        let old = s.get();
        let new = Settings {
            // 知らない番号なら、光り方は変えない
            mode: if look_of(mode).is_some() { mode } else { old.mode },
            speed: data[3],
            hue: data[4],
            sat: data[5],
            val: data[6],
        };
        s.set(new);
        new
    });
    if look_of(mode).is_none() {
        warn!("vialrgb: unknown mode {}", mode);
    }
    info!("vialrgb: mode {} speed {} hsv {} {} {}", new.mode, new.speed, new.hue, new.sat, new.val);
    CHANGED.signal(());
}

// ---- フラッシュに残す ----

/// 設定を置くセクタ（最後から 3 つ目。RMK の Storage のすぐ後ろ。memory.x でプログラムから外してある）
pub const SETTINGS_ADDR: u32 = (FLASH_SIZE - 3 * ERASE_SIZE) as u32;
pub type SettingsFlash =
    Partition<'static, CriticalSectionRawMutex, Flash<'static, FLASH, Async, FLASH_SIZE>>;

/// 残す形：印 4 バイト、版、mode（2 バイト）、speed、H、S、V、予備 4 バイト、CRC-8
const MAGIC: [u8; 4] = *b"SKRG";
/// 版 1 では、14 が Flow、20 が Vortex だった（版 2 で虹色に渡した）
const RECORD_VERSION: u8 = 2;
const RECORD_LEN: usize = 16;

fn crc8(bytes: &[u8]) -> u8 {
    let mut crc = 0u8;
    for &b in bytes {
        crc ^= b;
        for _ in 0..8 {
            crc = if crc & 0x80 != 0 { (crc << 1) ^ 0x07 } else { crc << 1 };
        }
    }
    crc
}

fn encode(s: &Settings) -> [u8; RECORD_LEN] {
    let mut r = [0u8; RECORD_LEN];
    r[..4].copy_from_slice(&MAGIC);
    r[4] = RECORD_VERSION;
    r[5..7].copy_from_slice(&s.mode.to_le_bytes());
    r[7..11].copy_from_slice(&[s.speed, s.hue, s.sat, s.val]);
    r[RECORD_LEN - 1] = crc8(&r[..RECORD_LEN - 1]);
    r
}

fn decode(r: &[u8; RECORD_LEN]) -> Option<Settings> {
    if r[..4] != MAGIC || !(1..=RECORD_VERSION).contains(&r[4]) || crc8(&r[..RECORD_LEN - 1]) != r[RECORD_LEN - 1] {
        return None;
    }
    let mode = match (r[4], u16::from_le_bytes([r[5], r[6]])) {
        // 前の版で選んだ Flow と Vortex は、新しい番号に読み替える
        (1, 14) => 8,
        (1, 20) => 12,
        (_, mode) => mode,
    };
    look_of(mode)?;
    Some(Settings {
        mode,
        speed: r[7],
        hue: r[8],
        sat: r[9],
        val: r[10],
    })
}

/// 起動時に残した設定を読み、そのあとは Save を待って書く
pub async fn run_storage(mut flash: SettingsFlash) -> ! {
    let mut buf = [0u8; RECORD_LEN];
    let mut saved = match flash.read(0, &mut buf).await {
        Ok(()) => decode(&buf),
        Err(e) => {
            warn!("vialrgb: read failed {:?}", e);
            None
        }
    };
    match saved {
        // 起動時に読んだ値は、キーを押すまで光らせない（CHANGED は送らない）
        Some(s) => {
            SETTINGS.lock(|c| c.set(s));
            info!("vialrgb: loaded mode {}", s.mode);
        }
        None => info!("vialrgb: no saved settings, using defaults"),
    }

    loop {
        SAVE.wait().await;
        let s = settings();
        if saved == Some(s) {
            continue;
        }
        let record = encode(&s);
        let result = match flash.erase(0, ERASE_SIZE as u32).await {
            Ok(()) => flash.write(0, &record).await,
            Err(e) => Err(e),
        };
        match result {
            Ok(()) => {
                saved = Some(s);
                info!("vialrgb: saved");
            }
            Err(e) => warn!("vialrgb: save failed {:?}", e),
        }
    }
}
