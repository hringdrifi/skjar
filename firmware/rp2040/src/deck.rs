//! Deck（Stream Deck のような、タッチ UI のタブ。software/deck/）の行の中継：PC の 2 つ目の仮想シリアル ⇔ CM0 の UART。
//!
//! `$SK,DK,<中身>*<CRC>\n` の行をそのまま写すだけで、中身は見ない（中身は software/deck/protocol.md。
//! 届くことの保証も、画像の組み立ても、PC と CM0 がする）。
//!
//! - PC → CM0：1 行 [`DOWN_MAX`] バイトまで。待たせられる行は [`TO_CM0`] の 2 行だけで、いっぱいの間は USB を
//!   読まない（PC の側で待つ）。UART には、ほかに送るものがないときに 1 行ずつ出す（cm0_link.rs の `tx_loop`）
//! - CM0 → PC：1 行 [`UP_MAX`] バイトまで。PC がポートを開いていないか、読まないときは捨てる（届かなければ CM0 が送り直す）

use embassy_futures::join::join;
use embassy_rp::peripherals::USB;
use embassy_rp::usb::Driver;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::channel::Channel;
use embassy_time::{Duration, with_timeout};
use embassy_usb::class::cdc_acm::CdcAcmClass;
use rmk::heapless::Vec;

/// 1 行の長さ（改行まで）
const DOWN_MAX: usize = 192;
const UP_MAX: usize = 64;
/// USB の 1 パケット
const PACKET: usize = 64;
const PREFIX: &[u8] = b"$SK,DK,";
const WRITE_TIMEOUT: Duration = Duration::from_millis(100);

/// CM0 に送る行（cm0_link.rs の `tx_loop` が読む）
pub static TO_CM0: Channel<CriticalSectionRawMutex, Vec<u8, DOWN_MAX>, 2> = Channel::new();
static TO_PC: Channel<CriticalSectionRawMutex, Vec<u8, UP_MAX>, 8> = Channel::new();

/// CM0 から届いた DK の行（`$` から CRC まで）を PC に渡す。待たない
pub fn from_cm0(frame: &[u8]) {
    let mut line: Vec<u8, UP_MAX> = Vec::new();
    if line.extend_from_slice(frame).is_ok() && line.push(b'\n').is_ok() {
        let _ = TO_PC.try_send(line);
    }
}

pub async fn run(class: CdcAcmClass<'static, Driver<'static, USB>>) {
    let (mut tx, mut rx) = class.split();

    let down = async {
        let mut packet = [0u8; PACKET];
        loop {
            rx.wait_connection().await;
            let mut line: Vec<u8, DOWN_MAX> = Vec::new();
            let mut overflow = false;
            // Err は、USB が切れたとき
            while let Ok(n) = rx.read_packet(&mut packet).await {
                for &c in &packet[..n] {
                    overflow |= line.push(c).is_err();
                    if c != b'\n' {
                        continue;
                    }
                    if !overflow && line.starts_with(PREFIX) {
                        TO_CM0.send(line.clone()).await;
                    }
                    line.clear();
                    overflow = false;
                }
            }
        }
    };

    let up = async {
        loop {
            let line = TO_PC.receive().await;
            if !tx.dtr() {
                continue;
            }
            let _ = with_timeout(WRITE_TIMEOUT, async {
                tx.write_packet(&line).await?;
                // ちょうど 1 パケットの長さなら、空のパケットで終わりを知らせる
                if line.len() == PACKET { tx.write_packet(&[]).await } else { Ok(()) }
            })
            .await;
        }
    };

    join(down, up).await;
}
