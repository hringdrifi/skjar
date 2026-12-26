//! キーの RGB の光り方のうち、rmk-palettefx にないもの（rgb.rs が描く。選び方は vialrgb.rs）。
//!
//! - **虹色：** 流れる虹、山形の虹、広がる虹、渦の虹、虹の波紋（打鍵に反応）
//! - **打鍵に反応：** 波紋、十字、ヒートマップ
//! - **ひとりでに動く：** 呼吸、デジタルレイン、オーロラ
//!
//! 計算は整数だけ（RP2040 に FPU はない）。位置は `LED_POS` と同じ 0〜255 で、隣のキーまで約 23、縦は 0〜約 70。
//! 基板に依存するものは使わない（PC でも同じ計算を動かして絵を確かめられる）。

use rmk_palettefx::color::{Hsv, Rgb, hsv_to_rgb};
use rmk_palettefx::effects::Lcg;
use rmk_palettefx::math::{atan2_8, qadd8, scale8, sin8, sqrt16};
use rmk_palettefx::palette::{Palette, hsv16, interp_color};

/// 覚えておく打鍵の数（波紋と十字）
const HITS: usize = 8;
/// デジタルレインの列の数（横の 12 キー分）
const COLUMNS: usize = 12;
/// 打鍵に反応する光り方で、何も押していないときのキーの明るさ（0〜255）
const BASE_VAL: u8 = 20;

/// 波紋の輪の、外側の縁と内側の尾の長さ
const RING_LEAD: i32 = 18;
const RING_TAIL: i32 = 52;
/// 十字の光の尾の長さ
const BEAM_TAIL: i32 = 96;
/// デジタルレインの、頭の手前のぼかしと尾の長さ
const RAIN_LEAD: i32 = 12;
const RAIN_TAIL: i32 = 64;

/// ヒートマップ：黒 → 赤 → 琥珀 → 白
pub const HEAT: Palette = [
    hsv16(0, 255, 0),
    hsv16(0, 255, 34),
    hsv16(0, 255, 85),
    hsv16(0, 255, 136),
    hsv16(2, 255, 187),
    hsv16(6, 255, 221),
    hsv16(10, 255, 255),
    hsv16(14, 255, 255),
    hsv16(18, 255, 255),
    hsv16(22, 255, 255),
    hsv16(26, 255, 255),
    hsv16(30, 238, 255),
    hsv16(32, 204, 255),
    hsv16(34, 153, 255),
    hsv16(36, 102, 255),
    hsv16(38, 51, 255),
];

/// オーロラ：緑 → 青緑 → 青 → 紫
pub const AURORA: Palette = [
    hsv16(85, 255, 68),
    hsv16(88, 255, 119),
    hsv16(92, 255, 170),
    hsv16(98, 255, 221),
    hsv16(106, 255, 255),
    hsv16(116, 238, 221),
    hsv16(128, 255, 187),
    hsv16(140, 255, 153),
    hsv16(152, 255, 153),
    hsv16(165, 255, 170),
    hsv16(178, 238, 204),
    hsv16(188, 221, 238),
    hsv16(196, 221, 255),
    hsv16(204, 238, 221),
    hsv16(210, 255, 170),
    hsv16(216, 255, 119),
];

#[derive(Clone, Copy, PartialEq, Eq)]
pub enum Kind {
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

/// 1 コマの条件。`palette` は色相を回したあとのもの（虹色と呼吸は使わない）
pub struct Params<'a> {
    pub palette: &'a Palette,
    pub speed: u8,
    pub hue: u8,
    pub sat: u8,
    pub val: u8,
    pub now_ms: u32,
}

/// 押したキーから広がる光
#[derive(Clone, Copy, Default)]
struct Hit {
    x: u8,
    y: u8,
    /// 虹の波紋の、輪の中心の色相
    hue: u8,
    /// 広がった距離（1/16 単位）
    radius: u32,
    active: bool,
}

/// デジタルレインの 1 列
#[derive(Clone, Copy, Default)]
struct Drop {
    /// 頭の縦の位置（1/256 単位。負なら、まだ上で待っている）
    y: i32,
    /// 速さのばらつき（192〜319。256 で等倍）
    pace: i32,
}

pub struct Pattern<const N: usize> {
    kind: Kind,
    last_ms: Option<u32>,
    /// 速さを掛けて積んだ時間（Speed を変えても、模様が飛ばない）
    phase: u32,
    hits: [Hit; HITS],
    next_hit: usize,
    next_hue: u8,
    heat: [u16; N],
    drops: [Drop; COLUMNS],
    rng: Lcg,
}

/// 2 点の距離（0〜255）
fn distance(dx: i32, dy: i32) -> i32 {
    sqrt16((dx * dx + dy * dy).min(u16::MAX as i32) as u16) as i32
}

/// 頭から `behind` だけ後ろの明るさ（負なら頭より先）。頭で 255、先は `lead`、後ろは `tail` で 0 になる
fn comet(behind: i32, lead: i32, tail: i32) -> u8 {
    let v = if behind < 0 { 255 + behind * 255 / lead } else { 255 - behind * 255 / tail };
    let v = v.clamp(0, 255) as u8;
    // 見た目の明るさがなめらかに減るように 2 乗する
    scale8(v, v)
}

fn add(a: Rgb, b: Rgb) -> Rgb {
    Rgb::new(qadd8(a.r, b.r), qadd8(a.g, b.g), qadd8(a.b, b.b))
}

impl<const N: usize> Pattern<N> {
    pub fn new(kind: Kind, seed: u16) -> Self {
        let mut rng = Lcg::new(seed);
        let mut drops = [Drop::default(); COLUMNS];
        for d in drops.iter_mut() {
            *d = new_drop(&mut rng);
        }
        Self {
            kind,
            last_ms: None,
            phase: 0,
            hits: [Hit::default(); HITS],
            next_hit: 0,
            next_hue: 0,
            heat: [0; N],
            drops,
            rng,
        }
    }

    /// キー `key` が押された
    pub fn record_hit(&mut self, positions: &[(u8, u8); N], key: usize) {
        let Some(&(x, y)) = positions.get(key) else { return };
        self.hits[self.next_hit] = Hit { x, y, hue: self.next_hue, radius: 0, active: true };
        self.next_hit = (self.next_hit + 1) % HITS;
        self.next_hue = self.next_hue.wrapping_add(41);

        if self.kind == Kind::Heatmap {
            for (heat, &(kx, ky)) in self.heat.iter_mut().zip(positions) {
                let d = distance(kx as i32 - x as i32, ky as i32 - y as i32);
                // 押したキーに 9000、隣のキー（約 23）に 2000 ほど、2 つ隣には足さない
                let gain = if d == 0 { 9000 } else { (40 - d).max(0) as u16 * 120 };
                *heat = heat.saturating_add(gain);
            }
        }
    }

    /// 1 コマ描く
    pub fn render(&mut self, positions: &[(u8, u8); N], p: &Params, out: &mut [Rgb; N]) {
        let dt = self.last_ms.map_or(0, |t| p.now_ms.wrapping_sub(t));
        self.last_ms = Some(p.now_ms);
        self.advance(dt, p.speed);

        let cx = 128i32;
        let cy = positions.iter().map(|k| k.1).max().unwrap_or(0) as i32 / 2;
        // Speed が真ん中（128）で、約 4 秒で 1 周する
        let turn = (self.phase >> 11) as u8;
        for (i, (o, &(kx, ky))) in out.iter_mut().zip(positions).enumerate() {
            let (x, y) = (kx as i32, ky as i32);
            let rainbow = |hue: i32| hsv_to_rgb(Hsv::new(hue as u8, p.sat, p.val));
            *o = match self.kind {
                Kind::Breathing => {
                    let wave = sin8(turn.wrapping_sub(64));
                    let level = scale8(wave, wave).max(6);
                    hsv_to_rgb(Hsv::new(p.hue, p.sat, scale8(p.val, level)))
                }
                Kind::RainbowFlow => rainbow(x - turn as i32),
                Kind::RainbowChevron => rainbow(x + 2 * (y - cy).abs() - turn as i32),
                Kind::RainbowOutIn => rainbow(distance(x - cx, y - cy) * 3 / 2 - turn as i32),
                Kind::RainbowSpiral => {
                    let angle = atan2_8((y - cy) as i16, (x - cx) as i16) as i32;
                    rainbow(angle + distance(x - cx, y - cy) - turn as i32)
                }
                Kind::RainbowSplash => self.rainbow_splash(x, y, p),
                Kind::Splash | Kind::Cross => {
                    let level = self.hits.iter().filter(|h| h.active).fold(BASE_VAL, |sum, h| {
                        let (dx, dy) = ((x - h.x as i32).abs(), (y - h.y as i32).abs());
                        qadd8(sum, if self.kind == Kind::Cross { beam(h, dx, dy) } else { ring(h, distance(dx, dy)) })
                    });
                    lit(p, level)
                }
                Kind::Heatmap => hsv_to_rgb(interp_color(p.palette, (self.heat[i] >> 8) as u8, p.sat, p.val)),
                Kind::DigitalRain => self.rain(x, y, p),
                Kind::Aurora => {
                    let a = sin8((x as u8).wrapping_add((self.phase >> 12) as u8));
                    let b = sin8(((x / 2 + 2 * y) as u8).wrapping_sub((self.phase >> 11) as u8));
                    let mut hsv = interp_color(p.palette, ((a as u16 + b as u16) / 2) as u8, p.sat, p.val);
                    // 光の幕が横にゆっくり動く
                    let curtain = sin8(((x * 3 / 2) as u8).wrapping_sub((self.phase >> 13) as u8));
                    hsv.v = scale8(hsv.v, 96 + scale8(curtain, 159));
                    hsv_to_rgb(hsv)
                }
            };
        }
    }

    fn advance(&mut self, dt: u32, speed: u8) {
        let speed = speed as u32;
        self.phase = self.phase.wrapping_add(dt.wrapping_mul(8 + speed));

        // 波紋と十字：Speed が真ん中で、端から端まで約 0.6 秒
        for h in self.hits.iter_mut().filter(|h| h.active) {
            h.radius = h.radius.saturating_add(dt.saturating_mul(2 + speed / 24));
            h.active = h.radius < (255 + BEAM_TAIL as u32) * 16;
        }

        match self.kind {
            // 冷める時定数は、Speed が真ん中で約 8 秒
            Kind::Heatmap => {
                let step = dt.min(1000);
                let rate = 24 + speed * 7 / 8;
                for heat in self.heat.iter_mut() {
                    let loss = ((*heat as u32 * step) >> 10) * rate / 1024 + step;
                    *heat = heat.saturating_sub(loss.min(u16::MAX as u32) as u16);
                }
            }
            Kind::DigitalRain => {
                let step = dt.min(100) as i32 * (4 + speed as i32 / 8);
                for d in self.drops.iter_mut() {
                    d.y += step * d.pace / 256;
                    // 尾まで下の段を抜けたら、上に戻す
                    if d.y > (80 + RAIN_TAIL) * 256 {
                        *d = new_drop(&mut self.rng);
                    }
                }
            }
            _ => {}
        }
    }

    fn rainbow_splash(&self, x: i32, y: i32, p: &Params) -> Rgb {
        let turn = (self.phase >> 13) as i32;
        let base = hsv_to_rgb(Hsv::new((x + turn) as u8, p.sat, scale8(p.val, BASE_VAL)));
        self.hits.iter().filter(|h| h.active).fold(base, |sum, h| {
            let d = distance(x - h.x as i32, y - h.y as i32);
            let level = ring(h, d);
            if level == 0 {
                return sum;
            }
            add(sum, hsv_to_rgb(Hsv::new((h.hue as i32 + d) as u8, p.sat, scale8(p.val, level))))
        })
    }

    fn rain(&self, x: i32, y: i32, p: &Params) -> Rgb {
        let column = ((x * (COLUMNS as i32 - 1) + 127) / 255) as usize;
        let behind = self.drops[column].y / 256 - y;
        let level = comet(behind, RAIN_LEAD, RAIN_TAIL);
        // 頭だけ白っぽくする
        let sat = if behind.abs() < RAIN_LEAD { scale8(p.sat, 110) } else { p.sat };
        hsv_to_rgb(Hsv::new(p.hue, sat, scale8(p.val, level)))
    }
}

/// パレットの色を、明るさ `level` で（0 で消える）
fn lit(p: &Params, level: u8) -> Rgb {
    let mut hsv = interp_color(p.palette, level, p.sat, p.val);
    // パレットの暗い側の明るさに頼らず、level どおりに減らす
    hsv.v = scale8(p.val, level);
    hsv_to_rgb(hsv)
}

/// 遠くへ行くほど弱くする
fn fade(level: u8, radius: i32) -> u8 {
    scale8(level, (255 - radius * 2 / 3).clamp(0, 255) as u8)
}

/// 波紋の輪：打ったキーから `d` 離れたところの明るさ
fn ring(h: &Hit, d: i32) -> u8 {
    let radius = (h.radius / 16) as i32;
    fade(comet(radius - d, RING_LEAD, RING_TAIL), radius)
}

/// 十字の光：打ったキーから横に `dx`、縦に `dy` 離れたところの明るさ
fn beam(h: &Hit, dx: i32, dy: i32) -> u8 {
    // 段ごとにキーが横にずれているので、縦の光は少し外れたキーも弱く光らせる
    let (along, off) = if dy < 8 { (dx, dy) } else { (dy, dx) };
    if off >= 18 {
        return 0;
    }
    let radius = (h.radius / 16) as i32;
    scale8(fade(comet(radius - along, RING_LEAD, BEAM_TAIL), radius), (255 - off * 10) as u8)
}

fn new_drop(rng: &mut Lcg) -> Drop {
    Drop {
        // 上で待つ長さをばらつかせて、列がそろわないようにする
        y: -(rng.next_u8() as i32 + RAIN_LEAD) * 256 / 2 - RAIN_LEAD * 256,
        pace: 192 + (rng.next_u8() / 2) as i32,
    }
}

/// 端数を 4 コマに分けて出し、中間の明るさを作る（電流の上限が低いと、1 色が 8〜48 段しかないため）。
/// `v`（0〜255）を 0〜`max` にし、`sub`（0〜3）コマ目に出す値を返す。`offset` は LED ごとにずらして、
/// 全体が一緒にちらつかないようにする。`max` は超えない
pub fn dither(v: u8, max: u8, sub: u8, offset: u8) -> u8 {
    const ORDER: [u32; 4] = [0, 2, 1, 3];
    let quarters = (v as u32 * max as u32 * 4 + 127) / 255;
    let extra = ORDER[(sub.wrapping_add(offset) & 3) as usize] < quarters % 4;
    (quarters / 4) as u8 + extra as u8
}
