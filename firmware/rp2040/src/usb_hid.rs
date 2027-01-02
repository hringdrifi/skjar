//! PC への USB（Port A）：キーボード、マウス・メディアキー、ログ用の仮想シリアル。
//!
//! RMK の `UsbTransport` は使わない。あれは RMK のレポートのチャンネルを自分で読んで PC に送るが、
//! SKJÁR はそのチャンネルを横取りして、タッチキーと合わせ、モードで PC と CM0 に送り分ける
//! （[`crate::reports`]）。そこで USB の口はここで組み、送るものは [`push`] で受け取る。
//! HID のディスクリプタは RMK のもの（`KeyboardReport`、`CompositeReport`）をそのまま使うので、
//! PC からは RMK のキーボードと同じに見える。
//!
//! - インターフェース 0：キーボード（ブート対応。修飾キー、予約、キー 6 個の 8 バイト。PC から LED の状態を受ける）
//! - インターフェース 1：マウス（レポート ID 2）、Consumer（3）、System Control（4）
//! - インターフェース 2：Vial（raw HID。使用ページ 0xFF60、32 バイト）。処理は main.rs が RMK の `VialService` で行う
//! - インターフェース 3・4：ログ用の仮想シリアル（CDC-ACM）
//! - インターフェース 5・6：Deck の行を中継する仮想シリアル（deck.rs）。前からある番号を変えないよう、最後に足す
//!
//! リモートウェイクアップ：PC がスリープしている間に物理キーを押すと、PC を起こす（[`wake_pc`]。呼ぶのは
//! cm0_link.rs）。PC が許したとき（SET_FEATURE の DEVICE_REMOTE_WAKEUP）だけ。起こすのに使ったキーは PC に
//! 送らない（スリープ中は、キーは CM0 に出ている。cm0_link.rs の送り先の決まり）。

use core::sync::atomic::{AtomicBool, AtomicU8, Ordering};

use embassy_futures::join::{join, join4};
use embassy_futures::select::select;
use embassy_rp::peripherals::USB;
use embassy_rp::usb::Driver;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::channel::Channel;
use embassy_sync::signal::Signal;
use embassy_time::{Duration, Instant, with_timeout};
use embassy_usb::class::cdc_acm::{CdcAcmClass, State as CdcAcmState};
use embassy_usb::class::hid::{
    Config as HidConfig, HidBootProtocol, HidReader, HidReaderWriter, HidSubclass, HidWriter, ReportId,
    RequestHandler, State as HidState,
};
use embassy_usb::control::OutResponse;
use log::{info, warn};
use rmk::hid::{CompositeReport, KeyboardReport, ViaReport};
use static_cell::StaticCell;
use usbd_hid::descriptor::SerializedDescriptor;

use crate::{cm0_link, deck, power};

/// PC に送るレポート
#[derive(Clone, Copy)]
pub enum UsbReport {
    Keyboard { modifier: u8, keys: [u8; 6] },
    Morse(u8),
    Consumer(u16),
    Mouse { buttons: u8, x: i8, y: i8, wheel: i8, pan: i8 },
}

static OUT: Channel<CriticalSectionRawMutex, UsbReport, 16> = Channel::new();

/// PC が読みに来ない（つながっていない、止まっている）ときに、送るのを待ちすぎない
const WRITE_TIMEOUT: Duration = Duration::from_millis(100);

/// PC に送る（待たない）。いっぱいなら捨てる
pub fn push(report: UsbReport) {
    if OUT.try_send(report).is_err() {
        warn!("usb_hid: queue full, dropping a report");
    }
}

/// Vial の口（受ける側と送る側）。USB を組んだときに、ここから main.rs に渡す
pub type VialReader = HidReader<'static, Driver<'static, USB>, 32>;
pub type VialWriter = HidWriter<'static, Driver<'static, USB>, 32>;
pub static VIAL_IO: Signal<CriticalSectionRawMutex, (VialReader, VialWriter)> = Signal::new();

/// PC がリモートウェイクアップを許している（スリープの前に PC が SET_FEATURE で許す。リセットで消える）
static WAKEUP_ALLOWED: AtomicBool = AtomicBool::new(false);
/// USB がスリープしている
static SUSPENDED: AtomicBool = AtomicBool::new(false);
/// 最後に起こしに行った時刻（続けて押されても、[`WAKEUP_INTERVAL`] に 1 回だけ）
static LAST_WAKEUP: embassy_sync::blocking_mutex::Mutex<CriticalSectionRawMutex, core::cell::Cell<Option<Instant>>> =
    embassy_sync::blocking_mutex::Mutex::new(core::cell::Cell::new(None));
/// 起こしに行ってから、次に行けるまで（PC が起きるのには 1 秒ほどかかる）
const WAKEUP_INTERVAL: Duration = Duration::from_millis(1000);

/// スリープしている PC を起こす（USB のリジューム信号を出す）。スリープしていない、PC が許していない、
/// 少し前に起こしに行ったばかりなら何もしない。起こしに行ったら true
pub fn wake_pc() -> bool {
    if !SUSPENDED.load(Ordering::Relaxed) || !WAKEUP_ALLOWED.load(Ordering::Relaxed) {
        return false;
    }
    let now = Instant::now();
    // RP2040 の SIE_CTRL の RESUME（書き込みだけのビット）を立てると、ハードがリジューム信号（K）を出す。
    // embassy-rp 0.10 の `remote_wakeup` は Unsupported を返すので、直に書く（TinyUSB の dcd_remote_wakeup と同じ）。
    // PC が答えてバスが戻ると、embassy-usb が Resume を受けて suspended(false) を呼ぶ。
    // 書き換えは割り込みを止めた中で（LAST_WAKEUP の lock の中）
    let go = LAST_WAKEUP.lock(|t| {
        let go = t.get().is_none_or(|last| now - last >= WAKEUP_INTERVAL);
        if go {
            t.set(Some(now));
            embassy_rp::pac::USB.sie_ctrl().modify(|w| w.set_resume(true));
        }
        go
    });
    if !go {
        return false;
    }
    info!("usb_hid: remote wakeup");
    true
}

/// CompositeReport のレポート ID（RMK の `CompositeReportType` と同じ）
const ID_MOUSE: u8 = 0x02;
const ID_MEDIA: u8 = 0x03;

pub async fn run(driver: Driver<'static, USB>) {
    static CONFIG_DESC: StaticCell<[u8; 512]> = StaticCell::new();
    static BOS_DESC: StaticCell<[u8; 64]> = StaticCell::new();
    static MSOS_DESC: StaticCell<[u8; 64]> = StaticCell::new();
    static CONTROL_BUF: StaticCell<[u8; 128]> = StaticCell::new();
    static HANDLER: StaticCell<UsbStateHandler> = StaticCell::new();
    static KEYBOARD_STATE: StaticCell<HidState> = StaticCell::new();
    static OTHER_STATE: StaticCell<HidState> = StaticCell::new();
    static VIAL_STATE: StaticCell<HidState> = StaticCell::new();
    static LED_HANDLER: StaticCell<LedHandler> = StaticCell::new();
    static LED_CONTROL_HANDLER: StaticCell<LedHandler> = StaticCell::new();
    static CDC_STATE: StaticCell<CdcAcmState> = StaticCell::new();
    static DECK_STATE: StaticCell<CdcAcmState> = StaticCell::new();

    // pid.codes の試験用の番号（HID over I²C の 1209:0001 と同じ）。製品にするときは取り直す
    let mut config = embassy_usb::Config::new(0x1209, 0x0001);
    config.manufacturer = Some("SKJAR");
    config.product = Some("SKJAR");
    // Vial のアプリは、シリアル番号に「vial:f64c2b3c」を含む機器だけを探す（RMK と同じ）
    config.serial_number = Some("vial:f64c2b3c:skjar");
    config.max_power = 100;
    // キーで PC を起こせると知らせる（構成ディスクリプタの bmAttributes の Remote Wakeup）
    config.supports_remote_wakeup = true;
    config.max_packet_size_0 = 64;
    // HID と CDC を 1 つの機器にまとめる（Windows で必要）
    config.device_class = 0xEF;
    config.device_sub_class = 0x02;
    config.device_protocol = 0x01;
    config.composite_with_iads = true;

    let mut builder = embassy_usb::Builder::new(
        driver,
        config,
        CONFIG_DESC.init([0; 512]),
        BOS_DESC.init([0; 64]),
        MSOS_DESC.init([0; 64]),
        CONTROL_BUF.init([0; 128]),
    );
    builder.handler(HANDLER.init(UsbStateHandler));

    // キーボード。Linux の usbhid がブート対応のキーボードとして扱うよう、Boot / Keyboard にする
    let keyboard = HidReaderWriter::<_, 1, 8>::new(
        &mut builder,
        KEYBOARD_STATE.init(HidState::new()),
        HidConfig {
            report_descriptor: KeyboardReport::desc(),
            // LED の状態は、割り込みの OUT（下の reader）でも、制御の転送（SET_REPORT）でも来る
            request_handler: Some(LED_CONTROL_HANDLER.init(LedHandler)),
            poll_ms: 1,
            max_packet_size: 8,
            hid_subclass: HidSubclass::Boot,
            hid_boot_protocol: HidBootProtocol::Keyboard,
        },
    );
    let mut other = HidWriter::<_, 9>::new(
        &mut builder,
        OTHER_STATE.init(HidState::new()),
        HidConfig {
            report_descriptor: CompositeReport::desc(),
            request_handler: None,
            poll_ms: 1,
            max_packet_size: 16,
            hid_subclass: HidSubclass::No,
            hid_boot_protocol: HidBootProtocol::None,
        },
    );
    // Vial（raw HID）。PC から 32 バイトの要求が来て、32 バイトの答えを返す
    let vial = HidReaderWriter::<_, 32, 32>::new(
        &mut builder,
        VIAL_STATE.init(HidState::new()),
        HidConfig {
            report_descriptor: ViaReport::desc(),
            request_handler: None,
            poll_ms: 1,
            max_packet_size: 32,
            hid_subclass: HidSubclass::No,
            hid_boot_protocol: HidBootProtocol::None,
        },
    );
    VIAL_IO.signal(vial.split());
    let log_class = CdcAcmClass::new(&mut builder, CDC_STATE.init(CdcAcmState::new()), 64);
    let deck_class = CdcAcmClass::new(&mut builder, DECK_STATE.init(CdcAcmState::new()), 64);
    let mut usb = builder.build();

    let log = embassy_usb_logger::with_class!(1024, log::LevelFilter::Debug, log_class);
    let (reader, mut keyboard_writer) = keyboard.split();
    // PC からの LED の状態（Caps Lock など）。キーの RGB の表示に使う（rgb.rs）
    let leds = reader.run(false, LED_HANDLER.init(LedHandler));

    let writer = async {
        loop {
            let report = OUT.receive().await;
            let result = match report {
                UsbReport::Keyboard { modifier, keys } => {
                    let mut buf = [0u8; 8];
                    buf[0] = modifier;
                    buf[2..8].copy_from_slice(&keys);
                    with_timeout(WRITE_TIMEOUT, keyboard_writer.write(&buf)).await
                }
                // 押下と解放を一つのキュー項目にして、満杯でも解放だけが欠けないようにする。
                UsbReport::Morse(usage) => {
                    if cm0_link::output_to_pc() {
                        continue;
                    }
                    let buf = [0, 0, usage, 0, 0, 0, 0, 0];
                    let _ = with_timeout(WRITE_TIMEOUT, keyboard_writer.write(&buf)).await;
                    with_timeout(WRITE_TIMEOUT, keyboard_writer.write(&[0; 8])).await
                }
                UsbReport::Consumer(usage) => {
                    let u = usage.to_le_bytes();
                    with_timeout(WRITE_TIMEOUT, other.write(&[ID_MEDIA, u[0], u[1]])).await
                }
                UsbReport::Mouse { buttons, x, y, wheel, pan } => {
                    let buf = [ID_MOUSE, buttons, x as u8, y as u8, wheel as u8, pan as u8];
                    with_timeout(WRITE_TIMEOUT, other.write(&buf)).await
                }
            };
            match result {
                Ok(Ok(())) => {}
                Ok(Err(e)) => warn!("usb_hid: write failed: {:?}", e),
                Err(_) => warn!("usb_hid: the PC is not reading, dropped a report"),
            }
        }
    };

    // Port A に何もつながっていない間は、D+ のプルアップを出さない（RP2040 は自分の電源で動くデバイス
    // なので。docs/design-decisions.md の 2.3）。つながっているかは CC で見る（power.rs）。試作機はいつもつながっている
    let device = async {
        loop {
            power::wait_port_a(true).await;
            info!("usb_hid: something on Port A, USB on");
            select(usb.run(), power::wait_port_a(false)).await;
            info!("usb_hid: nothing on Port A, USB off");
            usb.disable().await;
        }
    };

    join(join4(device, log, leds, writer), deck::run(deck_class)).await;
}

/// PC が送ってくる LED の状態（出力レポート）
struct LedHandler;

/// PC から最後に受け取ったキーボードの LED（bit0 Num、bit1 Caps、bit2 Scroll …）
static PC_LEDS: AtomicU8 = AtomicU8::new(0);

/// PC から最後に受け取ったキーボードの LED（キーの RGB の Caps Lock の表示。rgb.rs）
pub fn leds() -> u8 {
    PC_LEDS.load(Ordering::Relaxed)
}

impl RequestHandler for LedHandler {
    fn set_report(&mut self, _id: ReportId, data: &[u8]) -> OutResponse {
        if let Some(&leds) = data.first() {
            info!("usb_hid: LEDs = 0b{:05b}", leds);
            PC_LEDS.store(leds, Ordering::Relaxed);
        }
        OutResponse::Accepted
    }
}

/// USB の状態の変化を cm0_link に伝える（PC に認識されたか、スリープしたか、抜かれたか）
struct UsbStateHandler;

impl embassy_usb::Handler for UsbStateHandler {
    fn enabled(&mut self, enabled: bool) {
        if !enabled {
            // USB を止めた（Port A から抜いた）。embassy-usb は remote_wakeup_enabled(false) を呼ばない
            SUSPENDED.store(false, Ordering::Relaxed);
            WAKEUP_ALLOWED.store(false, Ordering::Relaxed);
            cm0_link::set_usb_configured(false);
        }
    }
    // リセットや認識のときは、スリープからも覚めている。embassy-usb はこのとき suspended(false) を
    // 呼ばないので、つなぐ前（USB の信号がない間）に来た suspended(true) が残り、PC につながって
    // いても「スリープ中」のままになっていた（XIAO RP2040 で、2026-11-12）
    fn reset(&mut self) {
        SUSPENDED.store(false, Ordering::Relaxed);
        WAKEUP_ALLOWED.store(false, Ordering::Relaxed);
        cm0_link::set_usb_suspended(false);
        cm0_link::set_usb_configured(false);
    }
    fn configured(&mut self, configured: bool) {
        SUSPENDED.store(false, Ordering::Relaxed);
        cm0_link::set_usb_suspended(false);
        cm0_link::set_usb_configured(configured);
    }
    fn suspended(&mut self, suspended: bool) {
        SUSPENDED.store(suspended, Ordering::Relaxed);
        cm0_link::set_usb_suspended(suspended);
    }
    fn remote_wakeup_enabled(&mut self, enabled: bool) {
        info!("usb_hid: remote wakeup {}", if enabled { "allowed" } else { "not allowed" });
        WAKEUP_ALLOWED.store(enabled, Ordering::Relaxed);
    }
}
