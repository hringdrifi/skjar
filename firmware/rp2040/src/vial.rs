//! Vial（PC のアプリでキーマップを変える）。
//!
//! USB の口（raw HID、32 バイト）は usb_hid.rs が組み、ここで RMK の `VialService` につなぐ。RMK の
//! `run_rmk` は USB を自分で組むので使えない（SKJÁR は USB を自分で組んでいる。usb_hid.rs の先頭）。
//! 変えたキーマップは RMK がフラッシュ（最後の 2 セクタ）に残す（main.rs の `Storage`）。
//!
//! Vial に見せるキーの並びは vial.json（build.rs が圧縮して埋め込む）。物理キーとタッチキーを載せ、
//! モードを切り替える 11 行目（keymap.rs）は載せない（Vial で消されると、モードが切り替わらなくなる）。

use embassy_usb::class::hid::ReadError;
use embassy_usb::driver::EndpointError;
use embedded_io_async::{ErrorKind, ErrorType, Read, Write};
use log::info;
use rmk::config::{DeviceConfig, RmkConfig, StorageConfig, VialConfig};
use rmk::host::HostService;
use rmk::keymap::KeyMap;

use crate::cm0_link;
use crate::keymap::{COL, TOUCH_KEYS, TOUCH_ROW0};
use crate::usb_hid::{VIAL_IO, VialReader, VialWriter};

/// VIA の命令：キーを 1 つ変える（層、行、列、キー）と、まとめて変える（位置、大きさ、キー…）
const VIA_SET_KEYCODE: u8 = 0x05;
const VIA_SET_BUFFER: u8 = 0x13;

/// Vial のアプリがキーボードを見分ける番号（8 バイト。2026-11-17 に乱数で決めた。変えると、
/// アプリが別のキーボードとして扱う）
const VIAL_KEYBOARD_ID: [u8; 8] = [0x0c, 0x5e, 0x1f, 0x7a, 0xec, 0x73, 0xd4, 0x54];
/// vial.json を圧縮したもの（build.rs）
static VIAL_KEYBOARD_DEF: &[u8] = include_bytes!(concat!(env!("OUT_DIR"), "/vial_def.bin"));
/// Vial の鍵を開けるキー（行、列）：Esc と Bksp（上の段の両端）を同時に押す
const UNLOCK_KEYS: &[(u8, u8)] = &[(0, 0), (1, 0)];

pub fn rmk_config() -> RmkConfig<'static> {
    RmkConfig {
        device_config: DeviceConfig::default(),
        vial_config: VialConfig::new(&VIAL_KEYBOARD_ID, VIAL_KEYBOARD_DEF, UNLOCK_KEYS),
        storage_config: StorageConfig::default(),
    }
}

/// Vial の要求を受けて答え続ける（USB が組まれるのを待ってから）
pub async fn run<'a>(keymap: &'a KeyMap<'a>, config: &RmkConfig<'static>) -> ! {
    let service = HostService::new(keymap, config);
    let (reader, writer) = VIAL_IO.wait().await;
    let mut rx = Rx(reader);
    let mut tx = Tx(writer);
    loop {
        // PC が抜かれるなどで読み書きに失敗すると戻ってくるので、また待つ
        service.run_session(&mut rx, &mut tx).await;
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

struct Rx(VialReader);
struct Tx(VialWriter);

impl ErrorType for Rx {
    type Error = IoError;
}
impl ErrorType for Tx {
    type Error = IoError;
}

impl Read for Rx {
    async fn read(&mut self, buf: &mut [u8]) -> Result<usize, IoError> {
        // 32 バイトの報告を 1 つ受ける。USB がつながっていない間は、つながるまで待つ
        loop {
            match self.0.read(buf).await {
                Ok(n) => {
                    watch_touch_keys(&buf[..n]);
                    return Ok(n);
                }
                Err(ReadError::Disabled) => self.0.ready().await,
                Err(_) => return Err(IoError),
            }
        }
    }
}

impl Write for Tx {
    async fn write(&mut self, buf: &[u8]) -> Result<usize, IoError> {
        match self.0.write(buf).await {
            Ok(()) => Ok(buf.len()),
            Err(EndpointError::Disabled) | Err(EndpointError::BufferOverflow) => Err(IoError),
        }
    }

    async fn flush(&mut self) -> Result<(), IoError> {
        Ok(())
    }
}
