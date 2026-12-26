//! Vial（PC のアプリでキーマップを変える）。
//!
//! USB の口（raw HID、32 バイト）は usb_hid.rs が組み、ここで RMK の `VialService` につなぐ。RMK の
//! `run_rmk` は USB を自分で組むので使えない（SKJÁR は USB を自分で組んでいる。usb_hid.rs の先頭）。
//! 変えたキーマップは RMK がフラッシュ（[`STORAGE_ADDR`] から 8 セクタ）に残す（main.rs の `Storage`）。
//!
//! Vial に見せるキーの並びは vial.json（build.rs が圧縮して埋め込む）。物理キーとタッチキーを載せ、
//! モードを切り替える 11 行目（keymap.rs）は載せない（Vial で消されると、モードが切り替わらなくなる）。
//!
//! キーの RGB の照明の命令（VialRGB）は、RMK 0.9.0 が受けないので、RMK に渡す前に見分けて vialrgb.rs に回し、
//! RMK の答えを差し替える（[`Rx`] と [`Tx`]）。RMK の次の版（rmk-rs/rmk#1550）が出たら、標準の口
//! （`with_custom_handler`）に切り替えて、この横取りは消す。

use core::cell::Cell;

use embassy_rp::flash::ERASE_SIZE;
use embassy_usb::class::hid::ReadError;
use embassy_usb::driver::EndpointError;
use embedded_io_async::{ErrorKind, ErrorType, Read, Write};
use log::info;
use rmk::config::{DeviceConfig, RmkConfig, StorageConfig, VialConfig};
use rmk::host::HostService;
use rmk::keymap::KeyMap;

use crate::cm0_link;
use crate::vialrgb;
use crate::FLASH_SIZE;
use crate::keymap::{COL, NUM_LAYER, ROW, TOUCH_KEYS, TOUCH_ROW0};
use crate::usb_hid::{VIAL_IO, VialReader, VialWriter};

/// VIA の命令：キーを 1 つ変える（層、行、列、キー）と、まとめて変える（位置、大きさ、キー…）
const VIA_SET_KEYCODE: u8 = 0x05;
const VIA_SET_BUFFER: u8 = 0x13;
/// VIA の命令：プロトコルの版を尋ねる（横取りした要求の代わりに RMK に渡す。何も変えない）
const VIA_GET_PROTOCOL_VERSION: u8 = 0x01;
/// Vial の報告の大きさ
const REPORT_LEN: usize = 32;

/// Vial のアプリがキーボードを見分ける番号（8 バイト。2026-11-17 に乱数で決めた。変えると、
/// アプリが別のキーボードとして扱う）
const VIAL_KEYBOARD_ID: [u8; 8] = [0x0c, 0x5e, 0x1f, 0x7a, 0xec, 0x73, 0xd4, 0x54];
/// vial.json を圧縮したもの（build.rs）
static VIAL_KEYBOARD_DEF: &[u8] = include_bytes!(concat!(env!("OUT_DIR"), "/vial_def.bin"));
/// Vial の鍵を開けるキー（行、列）：上の段の両端（Tab と -）を同時に押す
const UNLOCK_KEYS: &[(u8, u8)] = &[(0, 0), (1, 0)];

/// キーマップを残すセクタの数。RMK は初めにすべてのキー（6 レイヤー × 12 行 × 6 列 = 432 個）を書き、1 つに
/// 約 16 バイト使う。1 セクタは書き直しのために空けておくので、RMK の初期値の 2 セクタ（使えるのは 4 KB）には
/// 入りきらず、Vial で変えたキーが 1 つも残らなかった（2026-12-25）
const STORAGE_SECTORS: usize = 8;
/// キーマップを残す場所：VialRGB の設定（vialrgb.rs）のすぐ手前（memory.x でプログラムから外してある）
const STORAGE_ADDR: usize = vialrgb::SETTINGS_ADDR as usize - STORAGE_SECTORS * ERASE_SIZE;
// レイヤーやキーを増やして入りきらなくなったら、ビルドで止める（1 キー 24 バイトと多めに見て、
// 空けておくセクタと、マクロなどのための 1 セクタを除く）
const _: () = assert!(NUM_LAYER * ROW * COL * 24 <= (STORAGE_SECTORS - 2) * ERASE_SIZE);
const _: () = assert!(STORAGE_ADDR + STORAGE_SECTORS * ERASE_SIZE <= FLASH_SIZE);

pub fn rmk_config() -> RmkConfig<'static> {
    RmkConfig {
        device_config: DeviceConfig::default(),
        vial_config: VialConfig::new(&VIAL_KEYBOARD_ID, VIAL_KEYBOARD_DEF, UNLOCK_KEYS),
        storage_config: StorageConfig {
            start_addr: STORAGE_ADDR,
            num_sectors: STORAGE_SECTORS as u8,
            ..StorageConfig::default()
        },
    }
}

/// Vial の要求を受けて答え続ける（USB が組まれるのを待ってから）
pub async fn run<'a>(keymap: &'a KeyMap<'a>, config: &RmkConfig<'static>) -> ! {
    let service = HostService::new(keymap, config);
    let (reader, writer) = VIAL_IO.wait().await;
    // 横取りした要求への答え（Rx が入れ、次に RMK が答えるときに Tx が差し替える）
    let reply = Cell::new(None);
    let mut rx = Rx(reader, &reply);
    let mut tx = Tx(writer, &reply);
    loop {
        // PC が抜かれるなどで読み書きに失敗すると戻ってくるので、また待つ
        service.run_session(&mut rx, &mut tx).await;
        reply.set(None);
        info!("vial: session ended");
    }
}

/// タッチキー（keymap.rs の 7〜10 行目）が変わる要求なら、画面に送り直してもらう
fn watch_touch_keys(req: &[u8]) {
    let touch_rows = TOUCH_ROW0..TOUCH_ROW0 + TOUCH_KEYS / COL;
    match req {
        [VIA_SET_KEYCODE, _layer, row, ..] if touch_rows.contains(&(*row as usize)) => cm0_link::touch_map_edited(),
        // まとめての変更（読み込んだキーマップを丸ごと書くとき）は、どこが変わったかを見ずに送り直す
        [VIA_SET_BUFFER, ..] => cm0_link::touch_map_edited(),
        _ => {}
    }
}

#[derive(Debug)]
pub struct IoError;

impl core::fmt::Display for IoError {
    fn fmt(&self, f: &mut core::fmt::Formatter<'_>) -> core::fmt::Result {
        f.write_str("vial: USB closed")
    }
}

impl core::error::Error for IoError {}

impl embedded_io_async::Error for IoError {
    fn kind(&self) -> ErrorKind {
        ErrorKind::ConnectionReset
    }
}

/// 照明の命令なら vialrgb.rs に答えを作らせて `reply` に入れ、RMK には害のない要求を渡す。
/// RMK の `run_session` は、1 つ読んで 1 つ答えるのを順に繰り返すので、次の答えがこの要求へのものになる
fn take_lighting(req: &mut [u8], reply: &Cell<Option<[u8; REPORT_LEN]>>) {
    if req.len() != REPORT_LEN {
        return;
    }
    let Some(cmd) = vialrgb::Command::from_via(req[0]) else {
        return;
    };
    let mut out = [0u8; REPORT_LEN];
    out.copy_from_slice(req);
    if vialrgb::handle(cmd, &req[1..], &mut out[1..]) {
        reply.set(Some(out));
        req[0] = VIA_GET_PROTOCOL_VERSION;
    }
}

struct Rx<'a>(VialReader, &'a Cell<Option<[u8; REPORT_LEN]>>);
struct Tx<'a>(VialWriter, &'a Cell<Option<[u8; REPORT_LEN]>>);

impl ErrorType for Rx<'_> {
    type Error = IoError;
}
impl ErrorType for Tx<'_> {
    type Error = IoError;
}

impl Read for Rx<'_> {
    async fn read(&mut self, buf: &mut [u8]) -> Result<usize, IoError> {
        // 32 バイトの報告を 1 つ受ける。USB がつながっていない間は、つながるまで待つ
        loop {
            match self.0.read(buf).await {
                Ok(n) => {
                    watch_touch_keys(&buf[..n]);
                    take_lighting(&mut buf[..n], self.1);
                    return Ok(n);
                }
                Err(ReadError::Disabled) => self.0.ready().await,
                Err(_) => return Err(IoError),
            }
        }
    }
}

impl Write for Tx<'_> {
    async fn write(&mut self, buf: &[u8]) -> Result<usize, IoError> {
        // 横取りした要求への答えがあれば、RMK の答えの代わりに送る
        let reply = self.1.take();
        let out = match &reply {
            Some(r) if buf.len() == REPORT_LEN => &r[..],
            _ => buf,
        };
        match self.0.write(out).await {
            Ok(()) => Ok(buf.len()),
            Err(EndpointError::Disabled) | Err(EndpointError::BufferOverflow) => Err(IoError),
        }
    }

    async fn flush(&mut self) -> Result<(), IoError> {
        Ok(())
    }
}
