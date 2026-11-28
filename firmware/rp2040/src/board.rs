//! 本番の基板にしかない電源まわりの信号（docs/pin-assignment.md の 3 章）。
//!
//! SKJÁR（feature `skjar`）では本物のピンを使う。Pico と XIAO RP2040 にはこれらの信号がない
//! （ピンが外に出ていない、または別の用途に使っている）ので、決まった値を返す代わりの実装にする：
//! 給電は Port A の 3 A、CM0 はいつも動いている（RP2040 からは入れ切りできない）。そのため、
//! 試作機では電源まわりの判断（power.rs）が何も変えず、これまでどおりに動く。
//!
//! | 信号 | GPIO | 向き |
//! |---|---|---|
//! | `LCD_EN` | 18 | 出力。High で LCD の電源が ON（負荷スイッチの EN はプルダウン） |
//! | `PWR_ST` | 19 | 入力。High で Port B から、Low で Port A から給電（プルアップは power シート） |
//! | `CM0_PWROFF` | 20 | 出力。High で CM0 が OFF（GLOBAL_EN を引く MOSFET のゲート。外でプルアップ） |
//! | `CM0_RUN_PG` | 21 | 入力。CM0 が動いていると High。プルなし |
//! | `CM0_HALT` | 22 | 入力。CM0 のシャットダウンが済むと High（`gpio-poweroff`）。内部プルダウン |
//! | `BOOT_EN` | 23 | 出力。High で CM0 の nRPI_BOOT を Low に引く（USB ブート） |
//! | `CC1_A` / `CC2_A` / `CC1_B` / `CC2_B` | 26〜29 | ADC0〜3。各ポートの CC（Rd 5.1 kΩ） |

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum Port {
    A,
    B,
}

/// USB-C の電流宣言（CC の電圧で判定する。docs/design-decisions.md の 2.3）
#[derive(Clone, Copy, PartialEq, Eq, PartialOrd, Ord, Debug)]
pub enum Current {
    /// 何もつながっていない（Rp がない）
    None,
    Default,
    A1_5,
    A3,
}

impl Current {
    pub fn name(self) -> &'static str {
        match self {
            Current::None | Current::Default => "DEF",
            Current::A1_5 => "1.5A",
            Current::A3 => "3A",
        }
    }

    /// CC の電圧（mV。CC1 と CC2 の高い方）から判定する。境目は USB Type-C の規格の値
    /// （vRd-Connect 0.2 V、vRd-1.5 0.66 V、vRd-3.0 1.23 V）
    #[allow(dead_code)]
    pub fn from_mv(mv: u32) -> Current {
        match mv {
            0..200 => Current::None,
            200..660 => Current::Default,
            660..1230 => Current::A1_5,
            _ => Current::A3,
        }
    }
}

#[cfg(feature = "skjar")]
mod imp {
    use embassy_rp::adc::{Adc, Async, Channel};
    use embassy_rp::gpio::{Input, Level, Output, Pull};
    use embassy_rp::peripherals::{ADC, PIN_18, PIN_19, PIN_20, PIN_21, PIN_22, PIN_23, PIN_26, PIN_27, PIN_28, PIN_29};
    use embassy_rp::Peri;

    use super::{Current, Port};

    pub struct Pins {
        pub adc: Peri<'static, ADC>,
        pub lcd_en: Peri<'static, PIN_18>,
        pub pwr_st: Peri<'static, PIN_19>,
        pub cm0_pwroff: Peri<'static, PIN_20>,
        pub run_pg: Peri<'static, PIN_21>,
        pub halt: Peri<'static, PIN_22>,
        pub boot_en: Peri<'static, PIN_23>,
        pub cc1_a: Peri<'static, PIN_26>,
        pub cc2_a: Peri<'static, PIN_27>,
        pub cc1_b: Peri<'static, PIN_28>,
        pub cc2_b: Peri<'static, PIN_29>,
    }

    pub struct Board {
        adc: Adc<'static, Async>,
        cc: [Channel<'static>; 4],
        lcd_en: Output<'static>,
        pwr_st: Input<'static>,
        cm0_pwroff: Output<'static>,
        run_pg: Input<'static>,
        halt: Input<'static>,
        boot_en: Output<'static>,
    }

    impl Board {
        pub fn new(p: Pins, irq: crate::Irqs) -> Self {
            Self {
                adc: Adc::new(p.adc, irq, Default::default()),
                // CC は Rd（5.1 kΩ）で GND に落ちているので、内部のプルは使わない
                cc: [
                    Channel::new_pin(p.cc1_a, Pull::None),
                    Channel::new_pin(p.cc2_a, Pull::None),
                    Channel::new_pin(p.cc1_b, Pull::None),
                    Channel::new_pin(p.cc2_b, Pull::None),
                ],
                // 初期状態は外の抵抗と同じ：LCD は OFF、CM0 は OFF、USB ブートの要求なし
                lcd_en: Output::new(p.lcd_en, Level::Low),
                pwr_st: Input::new(p.pwr_st, Pull::None),
                cm0_pwroff: Output::new(p.cm0_pwroff, Level::High),
                // CM0 から来る線：CM0 が OFF のときに電圧をかけないよう、プルを使わない（CM0_HALT だけは
                // CM0 が OFF の間に浮かないよう内部プルダウン。CM0_RUN_PG が High の間だけ見る）
                run_pg: Input::new(p.run_pg, Pull::None),
                halt: Input::new(p.halt, Pull::Down),
                boot_en: Output::new(p.boot_en, Level::Low),
            }
        }

        /// 使っているポート（TPS2121 の ST）
        pub fn source(&self) -> Port {
            if self.pwr_st.is_high() { Port::B } else { Port::A }
        }

        /// 給電元が変わるのを待つ（`PWR_ST` の割り込み）
        pub async fn wait_source_change(&mut self) {
            self.pwr_st.wait_for_any_edge().await
        }

        /// ポートの電流宣言（CC1 と CC2 の高い方で判定）
        pub async fn current(&mut self, port: Port) -> Current {
            let (a, b) = match port {
                Port::A => (0, 1),
                Port::B => (2, 3),
            };
            let mut mv = 0;
            for i in [a, b] {
                if let Ok(raw) = self.adc.read(&mut self.cc[i]).await {
                    // 12 ビット、基準は 3.3 V
                    mv = mv.max(raw as u32 * 3300 / 4096);
                }
            }
            Current::from_mv(mv)
        }

        pub fn set_cm0(&mut self, on: bool) {
            self.cm0_pwroff.set_level(if on { Level::Low } else { Level::High });
        }

        pub fn set_lcd(&mut self, on: bool) {
            self.lcd_en.set_level(if on { Level::High } else { Level::Low });
        }

        pub fn set_boot(&mut self, on: bool) {
            self.boot_en.set_level(if on { Level::High } else { Level::Low });
        }

        /// CM0 が動いている（RUN_PG が High）
        pub fn cm0_running(&self) -> bool {
            self.run_pg.is_high()
        }

        /// CM0 のシャットダウンが済んだ（動いている間に CM0_HALT が High になった）
        pub fn cm0_halted(&self) -> bool {
            self.run_pg.is_high() && self.halt.is_high()
        }

        /// RP2040 から CM0 と LCD の電源を入れ切りできる（試作機ではできない）
        pub const CONTROLS_POWER: bool = true;
    }
}

#[cfg(not(feature = "skjar"))]
mod imp {
    use embassy_time::Timer;
    use log::info;

    use super::{Current, Port};

    /// 試作機には電源まわりの信号がない：Port A の 3 A で給電され、CM0（Pi）はいつも動いている
    pub struct Board;

    impl Board {
        pub fn new() -> Self {
            Board
        }

        pub fn source(&self) -> Port {
            Port::A
        }

        pub async fn wait_source_change(&mut self) {
            core::future::pending::<()>().await
        }

        pub async fn current(&mut self, port: Port) -> Current {
            // ADC を読むのと同じくらい待って、毎回すぐ返らないようにする
            Timer::after_micros(10).await;
            match port {
                Port::A => Current::A3,
                Port::B => Current::None,
            }
        }

        pub fn set_cm0(&mut self, on: bool) {
            info!("board: CM0 power {} (not wired on this board)", if on { "on" } else { "off" });
        }

        pub fn set_lcd(&mut self, on: bool) {
            info!("board: LCD {} (not wired on this board)", if on { "on" } else { "off" });
        }

        pub fn set_boot(&mut self, on: bool) {
            info!("board: BOOT_EN {} (not wired on this board)", on as u8);
        }

        pub fn cm0_running(&self) -> bool {
            true
        }

        pub fn cm0_halted(&self) -> bool {
            false
        }

        pub const CONTROLS_POWER: bool = false;
    }
}

pub use imp::*;
