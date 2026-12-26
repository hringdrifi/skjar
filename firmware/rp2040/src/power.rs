//! 電源の判断（docs/design-decisions.md の 2.3〜2.5）。
//!
//! - **給電の判定：** 使っているポート（`PWR_ST`）の CC から電流宣言を読み、[`TICK`] ごとに見直す。
//!   同じ値が [`STABLE_TICKS`] 回続いたら採る。Port A から給電中に Port B に Rp が現れ、それが今より
//!   弱ければ、B の VBUS が来る前に（Type-C の電源は Rp を出してから 100〜200 ms 待って VBUS を出す）
//!   B の宣言に合わせて負荷を落とす（2.4 の「今より弱い電源を B につないだとき」）。ただし、CM0 が Port B を
//!   DRP にしている間（UART の `DRP,1`。USB メモリなどをつなぐため）はしない：機器がつながると TUSB320
//!   自身が Rp を出すので、充電器と見分けられない。そのときは `PWR_ST` の変化で、後から負荷を落とす。
//!   CM0 は DRP の間 `DRP,1` を 1 秒ごとに送り直す。[`DRP_TIMEOUT`] 届かなければ DRP でないとみなす。
//! - **電流宣言ごとの動作（2.4）：** 1.5 A 以上なら CM0 と LCD を入れる。Default なら CM0 を止める。
//!   バックライトの上限（`BLMAX`）とキーの RGB の上限も、宣言で決める（値は仮。実測後に決める）。
//! - **電源の順序（2.5）：** 入れるときは CM0 → RUN_PG が High → LCD。切るときは LCD → CM0。
//! - **給電が足りなくなったとき：** 動いている CM0 と LCD は、[`LOW_POWER_GRACE`] 続いてから止める。その間は、
//!   バックライト（`BLMAX` 0）とキーの RGB をすぐに絞る。3 A の充電器でも、B に切り替わってから約 0.6 秒
//!   Default と読めることがあった（2026-12-25、基板で）。給電元が変わっただけでは LCD の電源を切らない：
//!   切ると、CM0 が動いたままではパネルが初期化し直されず、画面が戻らない。
//! - **Port B の半挿し：** `PWR_ST` は B なのに B の CC に Rp がないときは、プラグが抜けかけ（挿しかけ）とみなす。
//!   USB-C は CC のピンが VBUS より先に離れる。TPS2121 は電圧だけを見るので、充電器が 5 V を止めるまで
//!   B を使い続ける。電気は同じ充電器から来ているので、CM0 と LCD を止めるまで [`HALF_PLUG_GRACE`] 待つ
//!   （光を絞るのは Default と同じ。止まっている CM0 は入れない）。
//! - **シャットダウン：** CM0 に頼むときは I²C の電源キー（`KEY_POWER`）。`CM0_HALT` が High になったら
//!   （または [`STOP_TIMEOUT`] たったら）CM0 の電源を切る。UI の Power off などで CM0 が自分で止まった
//!   ときも、`CM0_HALT` を見て電源を切る。ただし、カーネルが止まり始めた知らせ（i2c-hid の `SET_POWER`
//!   SLEEP）が、その起動の間に届いているときだけ信じる。終了していなくても
//!   `CM0_HALT`（GPIO10）が High になることがあり、信じると電源キーを押すまで止まったままになる
//!   （2026-12-25、基板で電源を入れて 1.5 秒後に起きた。原因は未確認）。信じなかったときは、下の「固まった CM0」で入れ直す。
//! - **切ってから入れるまで：** どの理由で切っても [`CYCLE_OFF`] はあける（CM0 の電源が落ち切るように）。
//! - **電源キー（Vial の USER5）：** CM0 が止まっているときに押すと起動する。動いているときは
//!   [`POWER_KEY_HOLD`] 押し続けるとシャットダウンを頼む（間違えて押しても止まらないように）。
//! - **固まった CM0 の電源の入れ直し（2.5）：** cm0_link が「UI がいなくて、カーネルも I²C を読みに
//!   来ない」と知らせてきたとき、または電源を入れて [`BOOT_TIMEOUT`] たっても UI もカーネルも
//!   一度も現れないとき。3 回まで（すぐ、1 分後、5 分後）。それでも戻らなければ、切ったままにして
//!   HID キーボードとしてだけ動く（電源キーで、もう一度起動できる）。
//! - **RP2040 の UF2（UART の `UF2`）：** RP2040 が起動し直す間は `CM0_PWROFF` が手放しになり、外のプルアップで
//!   CM0 の電源が切れる。そのため、先に CM0 にシャットダウンを頼み、止まってから（`CM0_HALT`、または
//!   [`STOP_TIMEOUT`]）UF2 の書き込みモードに入る。試作機は CM0 の電源を握っていないので、すぐ入る。
//!   同じ理由で、ウォッチドッグは使わない（使うなら、リセットで CM0 が切れない回路にする）。
//! - **USB ブート（2.4 の例外）：** 左上のキー（`）を押しながら USB を挿すと、`BOOT_EN` で nRPI_BOOT を引いて
//!   から CM0 だけを入れる（電流宣言が Default でも。LCD は入れない）。RP2040 を起動し直すまで続く。
//!
//! 試作機（Pico、XIAO RP2040）には電源まわりの信号がないので、board.rs が「Port A の 3 A、CM0 は
//! いつも動いている」と答え、ここは何も変えない。電源キーの長押しで `KEY_POWER` を送ることだけは、
//! 試作機でも効く（Pi が `poweroff` する）。

use core::cell::RefCell;

use embassy_futures::select::{Either3, select3};
use embassy_sync::blocking_mutex::Mutex;
use embassy_sync::blocking_mutex::raw::CriticalSectionRawMutex;
use embassy_sync::channel::Channel;
use embassy_time::{Duration, Instant, Timer};
use log::{info, warn};

use crate::board::{Board, Current, Port};
use crate::{cm0_link, hid_i2c};

/// CC を読み直す間隔。Port B に Rp が現れてから VBUS が来るまで（100 ms 以上）に負荷を落とせるように
const TICK: Duration = Duration::from_millis(15);
/// 判定を採るまでに、同じ値が続く回数（約 45 ms。抜き差しの瞬間の揺れを無視する）
const STABLE_TICKS: u8 = 3;
/// microSD の電源が安定するまで、初回の CM0 起動を待つ（docs/schematic/cm0.md の 5b 節）
const SD_POWER_WAIT: Duration = Duration::from_millis(500);
/// CM0 の電源を入れてから RUN_PG が High になるまでの上限
const START_TIMEOUT: Duration = Duration::from_secs(10);
/// シャットダウンを頼んでから、`CM0_HALT` を待つ上限
const STOP_TIMEOUT: Duration = Duration::from_secs(30);
/// 電源を入れてから、UI もカーネルも一度も現れなければ固まったとみなすまで
const BOOT_TIMEOUT: Duration = Duration::from_secs(120);
/// 給電が足りないと読めてから、動いている CM0 と LCD を止め始めるまで（給電元が変わった直後の揺れを待つ）
const LOW_POWER_GRACE: Duration = Duration::from_secs(2);
/// Port B が半挿し（B から給電中なのに Rp がない）のとき、止め始めるまで。値は仮
const HALF_PLUG_GRACE: Duration = Duration::from_secs(10);
/// 電源を切ってから、次に入れるまでに最低限あける時間
const CYCLE_OFF: Duration = Duration::from_secs(2);
/// 入れ直しの 1〜3 回目を、固まったと分かってからどれだけ待って行うか
const RETRY_DELAYS: [Duration; 3] = [Duration::from_secs(0), Duration::from_secs(60), Duration::from_secs(300)];
/// これだけ問題なく動いたら、入れ直しの回数を数え直す
const HEALTHY_RESET: Duration = Duration::from_secs(600);
/// 電源キーで CM0 を止めるときに押し続ける時間
const POWER_KEY_HOLD: Duration = Duration::from_secs(3);
/// 電源キーにする Vial の USER キーの番号（keymap.rs）
pub const POWER_USER_KEY: u8 = 5;

/// バックライトの上限（`BLMAX`）。1.5 A のときの値は仮（実測後に決める。docs/design-decisions.md の 2.4）
const BLMAX_1A5: u8 = 160;
/// キーの RGB の 1 色あたりの上限（0〜255）。値は仮（42 個が白で最大のとき、48 で約 0.5 A）
const RGB_MAX_3A: u8 = 48;
const RGB_MAX_1A5: u8 = 24;
const RGB_MAX_DEFAULT: u8 = 8;

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum OffReason {
    /// 給電が足りない（Default）
    LowPower,
    /// CM0 が自分で止まった（UI の Power off など）か、電源キーで止めた。電源キーを押すまで入れない
    User,
    /// 入れ直しても戻らなかった。電源キーを押すまで入れない
    GaveUp,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
enum Cm0 {
    Off(OffReason),
    /// 電源を入れて、RUN_PG を待っている
    Starting(Instant),
    /// 動いている（入れた時刻）
    On(Instant),
    /// シャットダウンを頼んで、`CM0_HALT` を待っている
    Stopping(Instant, OffReason),
    /// 入れ直しのため切っている（この時刻に入れる）
    Cycling(Instant),
}

enum Event {
    PowerKey(bool),
    Lcd(bool),
    Unresponsive,
    Uf2,
}

static EVENTS: Channel<CriticalSectionRawMutex, Event, 8> = Channel::new();

/// CM0 が Port B を DRP（USB ホストにもなる）にしていると最後に聞いた時刻（UART の `DRP,1`）。
/// CM0 は DRP の間 1 秒ごとに送り直すので、[`DRP_TIMEOUT`] 届かなければ DRP でないとみなす
/// （CM0 が `DRP,0` を送れずに落ちた・電源が切れたとき、TUSB320 は UFP で始まり直す）
static PORT_B_DRP: Mutex<CriticalSectionRawMutex, core::cell::Cell<Option<Instant>>> = Mutex::new(core::cell::Cell::new(None));

/// `DRP,1` がこれだけ届かなければ、Port B は DRP でないとみなす（CM0 は 1 秒ごとに送る）
const DRP_TIMEOUT: Duration = Duration::from_secs(3);

/// cm0_link や rgb.rs が読む、今の状態
#[derive(Clone, Copy)]
struct Status {
    port: Port,
    current: Current,
    /// Port A に何か（PC など）がつながっている（CC に Rp がある）
    port_a_attached: bool,
    /// UI か I²C で CM0 を最後に見た時刻（電源を入れてから現れたかを見る）
    cm0_seen: Option<Instant>,
    /// LCD を入れている（cm0_link が、画面のタッチキーを使えるかの判断に使う）
    lcd_on: bool,
}

// 試作機は判定しない（Port A の 3 A、PC がつながっている）。SKJÁR は判定するまで Default、何もつながっていない
static STATUS: Mutex<CriticalSectionRawMutex, RefCell<Status>> = Mutex::new(RefCell::new(Status {
    port: Port::A,
    current: if Board::CONTROLS_POWER { Current::Default } else { Current::A3 },
    port_a_attached: !Board::CONTROLS_POWER,
    cm0_seen: None,
    lcd_on: false,
}));

fn status() -> Status {
    STATUS.lock(|s| *s.borrow())
}

fn send(e: Event) {
    if EVENTS.try_send(e).is_err() {
        warn!("power: event queue full");
    }
}

// ---- 外から呼ぶもの ----

/// 電源キー（Vial の USER5）を押した・離した（cm0_link）
pub fn power_key(pressed: bool) {
    send(Event::PowerKey(pressed));
}

/// UI からの、RP2040 を UF2 の書き込みモードにする依頼（UART の `UF2`）。CM0 を止めてから入る
pub fn uf2_request() {
    send(Event::Uf2);
}

/// UI からの LCD の入れ切りの依頼（UART の `LCD`）
pub fn lcd_request(on: bool) {
    send(Event::Lcd(on));
}

/// CM0 が Port B を DRP にしている・戻した（UART の `DRP`。DRP の間は 1 秒ごとに `DRP,1` が届く）
pub fn port_b_drp(on: bool) {
    let was = port_b_is_drp();
    PORT_B_DRP.lock(|d| d.set(if on { Some(Instant::now()) } else { None }));
    if was != on {
        info!("power: Port B DRP {}", if on { "on" } else { "off" });
    }
}

/// Port B が DRP か（`DRP,1` が [`DRP_TIMEOUT`] 以内に届いている）
fn port_b_is_drp() -> bool {
    PORT_B_DRP.lock(|d| d.get()).is_some_and(|t| t.elapsed() < DRP_TIMEOUT)
}

/// UI がいなくて、カーネルも I²C を読みに来ない（cm0_link の見直しから）
pub fn cm0_unresponsive() {
    send(Event::Unresponsive);
}

/// UI か カーネルが現れた（`HELLO` / `ALIVE`、I²C の読み出し）
pub fn cm0_seen() {
    STATUS.lock(|s| s.borrow_mut().cm0_seen = Some(Instant::now()));
}

/// 使っているポートと電流宣言（UART の `PWR`）
pub fn pwr() -> (Port, Current) {
    let s = status();
    (s.port, s.current)
}

/// バックライトの上限（UART の `BLMAX`）
pub fn blmax() -> u8 {
    match status().current {
        Current::A3 => 255,
        Current::A1_5 => BLMAX_1A5,
        // LCD は切っている
        _ => 0,
    }
}

/// キーの RGB の 1 色あたりの上限（rgb.rs）
pub fn rgb_max() -> u8 {
    match status().current {
        Current::A3 => RGB_MAX_3A,
        Current::A1_5 => RGB_MAX_1A5,
        _ => RGB_MAX_DEFAULT,
    }
}

/// LCD を入れているか（試作機では、UI が `LCD,0` で消していないか）
pub fn lcd_on() -> bool {
    status().lcd_on
}

/// Port A に PC などがつながっているか（usb_hid.rs が D+ のプルアップを出すか決める）
pub fn port_a_attached() -> bool {
    status().port_a_attached
}

/// Port A のつながりが `attached` になるまで待つ
pub async fn wait_port_a(attached: bool) {
    while port_a_attached() != attached {
        Timer::after(TICK).await;
    }
}

// ---- 判断 ----

/// CC の判定を、同じ値が続いたときだけ採る
struct Debounce {
    shown: Current,
    last: Current,
    count: u8,
}

impl Debounce {
    const fn new(initial: Current) -> Self {
        Self { shown: initial, last: initial, count: 0 }
    }

    fn feed(&mut self, raw: Current) -> Current {
        if raw == self.last {
            self.count = self.count.saturating_add(1);
        } else {
            self.last = raw;
            self.count = 1;
        }
        if self.count >= STABLE_TICKS {
            self.shown = raw;
        }
        self.shown
    }
}

struct Power {
    board: Board,
    boot_mode: bool,
    sd_ready_at: Instant,
    cm0: Cm0,
    /// 最後に CM0 の電源を切った時刻
    off_at: Option<Instant>,
    /// 本物でない `CM0_HALT` を、この起動の間にログに出したか
    false_halt_logged: bool,
    lcd_on: bool,
    lcd_wanted: bool,
    /// CM0 が動いている間に、給電が足りなくなった時刻
    low_since: Option<Instant>,
    /// Port B が半挿し（B から給電中なのに、B の CC に Rp がない）
    half_plugged: bool,
    /// 入れ直した回数と、次に入れ直せる時刻
    retries: usize,
    power_key_down: Option<Instant>,
    /// UF2 の書き込みモードに入る待ち（CM0 が止まったら入る）
    uf2_pending: bool,
    cc_a: Debounce,
    cc_b: Debounce,
}

impl Power {
    fn set_lcd(&mut self, on: bool) {
        if self.lcd_on != on {
            info!("power: LCD {}", if on { "on" } else { "off" });
            self.board.set_lcd(on);
            self.lcd_on = on;
            STATUS.lock(|s| s.borrow_mut().lcd_on = on);
            // 画面のタッチキーが使えるかで、キーボードモードの配列が変わる
            crate::cm0_link::screen_changed();
        }
    }

    fn cm0_on(&mut self, now: Instant) {
        // 給電判定は続け、起動可能になったら step で再判定する
        if Board::CONTROLS_POWER && now < self.sd_ready_at {
            return;
        }
        // 切ったばかりなら、CYCLE_OFF たってから入れる
        if let Some(at) = self.off_at.map(|t| t + CYCLE_OFF)
            && now < at
        {
            self.cm0 = Cm0::Cycling(at);
            return;
        }
        info!("power: CM0 on");
        self.false_halt_logged = false;
        self.low_since = None;
        cm0_link::cm0_power_on();
        self.board.set_cm0(true);
        STATUS.lock(|s| s.borrow_mut().cm0_seen = None);
        // 起動の画面が見えるように。前に UI が `LCD,0` で消したままでも、入れ直す
        self.lcd_wanted = true;
        self.cm0 = Cm0::Starting(now);
    }

    fn cm0_off(&mut self, reason: OffReason) {
        info!("power: CM0 off ({:?})", reason);
        self.set_lcd(false);
        self.board.set_cm0(false);
        self.off_at = Some(Instant::now());
        self.cm0 = Cm0::Off(reason);
    }

    fn request_stop(&mut self, now: Instant, reason: OffReason) {
        info!("power: asking CM0 to shut down ({:?})", reason);
        self.set_lcd(false);
        hid_i2c::press_power_key();
        self.cm0 = Cm0::Stopping(now, reason);
    }

    /// 固まった：決まった回数まで、決まった間をおいて電源を入れ直す
    fn unresponsive(&mut self, now: Instant) {
        if !matches!(self.cm0, Cm0::On(_) | Cm0::Starting(_)) {
            return;
        }
        if self.retries >= RETRY_DELAYS.len() {
            warn!("power: CM0 still does not respond after {} power cycles, leaving it off", self.retries);
            self.cm0_off(OffReason::GaveUp);
            return;
        }
        let delay = RETRY_DELAYS[self.retries];
        self.retries += 1;
        warn!("power: CM0 does not respond, power cycle {} in {} s", self.retries, delay.as_secs());
        self.set_lcd(false);
        self.board.set_cm0(false);
        self.cm0 = Cm0::Cycling(now + if delay > CYCLE_OFF { delay } else { CYCLE_OFF });
    }

    fn on_event(&mut self, e: Event, now: Instant) {
        match e {
            Event::PowerKey(true) => match self.cm0 {
                Cm0::Off(_) => {
                    info!("power: power key, starting CM0");
                    self.retries = 0;
                    if status().current >= Current::A1_5 || self.boot_mode {
                        self.cm0_on(now);
                    } else {
                        warn!("power: not enough power for CM0 ({})", status().current.name());
                    }
                }
                _ => self.power_key_down = Some(now),
            },
            Event::PowerKey(false) => self.power_key_down = None,
            Event::Lcd(on) => self.lcd_wanted = on,
            Event::Unresponsive => self.unresponsive(now),
            Event::Uf2 => {
                info!("power: UF2 requested");
                self.uf2_pending = true;
                match self.cm0 {
                    // 動いている・起動中：シャットダウンを頼み、止まるのを待つ（step）
                    Cm0::On(_) | Cm0::Starting(_) if Board::CONTROLS_POWER => self.request_stop(now, OffReason::User),
                    // 入れ直しの待ちは、切ったままにする
                    Cm0::Cycling(_) => self.cm0_off(OffReason::User),
                    _ => {}
                }
            }
        }
    }

    /// 給電の判定
    async fn sense(&mut self) {
        let port = self.board.source();
        let a = self.board.current(Port::A).await;
        let a = self.cc_a.feed(a);
        let b = self.board.current(Port::B).await;
        let b = self.cc_b.feed(b);
        let mut current = match port {
            Port::A => a,
            Port::B => b,
        };
        let half_plugged = port == Port::B && b == Current::None;
        if half_plugged != self.half_plugged {
            info!("power: Port B {}", if half_plugged { "has VBUS but no Rp (half plugged?)" } else { "no longer half plugged" });
            // 半挿しで待った時間は、そのあとの給電元の判定に持ち越さない
            if !half_plugged {
                self.low_since = None;
            }
            self.half_plugged = half_plugged;
        }
        // 挿さっているのに Rp がない（USB-A → C の変換ケーブルは、VBUS と同時に Rp が出る）ときは Default
        if current == Current::None {
            current = Current::Default;
        }
        // A から給電中に、今より弱い電源が B に挿さった：B に切り替わる前に負荷を落とす
        // （Port B が DRP の間は、つないだ機器と見分けられないのでしない）
        let drp = port_b_is_drp();
        if port == Port::A && !drp && b != Current::None && b < current {
            current = b;
        }
        let (changed, reduced) = STATUS.lock(|s| {
            let mut s = s.borrow_mut();
            let changed = s.port != port || s.current != current;
            let reduced = current < s.current;
            s.port = port;
            s.current = current;
            s.port_a_attached = a != Current::None;
            (changed, reduced)
        });
        if reduced {
            crate::rgb::limit_reduced();
        }
        if changed {
            info!("power: {:?} {}", port, current.name());
            cm0_link::power_changed();
        }
    }

    fn step(&mut self, now: Instant) {
        // UF2：CM0 が止まったら（試作機はすぐ）書き込みモードで起動し直す
        if self.uf2_pending && (!Board::CONTROLS_POWER || matches!(self.cm0, Cm0::Off(_))) {
            info!("power: rebooting into the UF2 bootloader");
            embassy_rp::rom_data::reset_to_usb_boot(0, 0);
        }

        let current = status().current;
        let enough = current >= Current::A1_5 || self.boot_mode;
        let grace = if self.half_plugged { HALF_PLUG_GRACE } else { LOW_POWER_GRACE };

        match self.cm0 {
            Cm0::Off(OffReason::LowPower) if enough => self.cm0_on(now),
            Cm0::Off(_) => {}
            Cm0::Starting(since) => {
                if !enough && !self.half_plugged {
                    self.cm0_off(OffReason::LowPower);
                } else if self.board.cm0_running() {
                    info!("power: CM0 running");
                    self.cm0 = Cm0::On(now);
                } else if now - since >= START_TIMEOUT {
                    warn!("power: CM0 did not start (RUN_PG stays low)");
                    self.unresponsive(now);
                }
            }
            Cm0::On(since) => {
                if enough {
                    if let Some(t) = self.low_since.take() {
                        info!("power: enough again after {} ms", (now - t).as_millis());
                    }
                } else if self.low_since.is_none() {
                    info!("power: not enough, waiting {} ms before stopping CM0", grace.as_millis());
                    self.low_since = Some(now);
                }
                // 電源を入れてから、UI が現れたか、カーネルが I²C を読みに来たか
                let seen = status().cm0_seen.is_some() || hid_i2c::last_read().is_some_and(|t| t >= since);
                let halted = self.board.cm0_halted();
                let shut_down = halted && hid_i2c::slept_since(since);
                if halted && !shut_down && !self.false_halt_logged {
                    self.false_halt_logged = true;
                    warn!("power: CM0_HALT is high {} ms after power on, but the kernel did not shut down, ignored", (now - since).as_millis());
                }
                if shut_down {
                    // CM0 が自分で止まった（UI の Power off、電源キーでの poweroff など）
                    self.cm0_off(if enough { OffReason::User } else { OffReason::LowPower });
                } else if self.low_since.is_some_and(|t| now - t >= grace) {
                    self.request_stop(now, OffReason::LowPower);
                } else if self.power_key_down.is_some_and(|t| now - t >= POWER_KEY_HOLD) {
                    self.power_key_down = None;
                    self.request_stop(now, OffReason::User);
                } else if !seen && !self.boot_mode && now - since >= BOOT_TIMEOUT {
                    // USB ブート（rpiboot）では Linux が立たないので、書き込みの途中で切らない
                    warn!("power: neither the UI nor the kernel showed up since power on");
                    self.unresponsive(now);
                } else if self.retries > 0 && now - since >= HEALTHY_RESET {
                    self.retries = 0;
                }
            }
            Cm0::Stopping(since, reason) => {
                if self.board.cm0_halted() || !self.board.cm0_running() || now - since >= STOP_TIMEOUT {
                    self.cm0_off(reason);
                }
            }
            Cm0::Cycling(at) => {
                if now >= at {
                    self.cm0_on(now);
                }
            }
        }

        // LCD：CM0 が動いていて、給電が足りて、UI も望んでいるとき。点いている LCD は、給電が足りなくなっても
        // 待つ間（grace）は切らない（そのあと CM0 を止めるときに、request_stop が切る）
        let lcd = matches!(self.cm0, Cm0::On(_))
            && self.board.cm0_running()
            && (current >= Current::A1_5 || self.lcd_on)
            && !self.boot_mode
            && self.lcd_wanted;
        self.set_lcd(lcd);
    }
}

/// 左上のキー（`）を押しながら挿したら `boot_mode`（USB ブート）。main.rs が起動時に調べて渡す
pub async fn run(board: Board, boot_mode: bool) -> ! {
    let mut p = Power {
        board,
        boot_mode,
        sd_ready_at: Instant::now() + SD_POWER_WAIT,
        // 外の抵抗で、CM0 は OFF から始まる（試作機の CM0 はいつも動いている）
        cm0: Cm0::Off(OffReason::LowPower),
        off_at: None,
        false_halt_logged: false,
        lcd_on: false,
        lcd_wanted: true,
        low_since: None,
        half_plugged: false,
        retries: 0,
        power_key_down: None,
        uf2_pending: false,
        cc_a: Debounce::new(Current::None),
        cc_b: Debounce::new(Current::None),
    };
    if !Board::CONTROLS_POWER {
        // 試作機：CM0 はもう動いている
        p.cm0 = Cm0::On(Instant::now());
        STATUS.lock(|s| s.borrow_mut().cm0_seen = Some(Instant::now()));
    }
    if boot_mode {
        info!("power: USB boot requested (top-left key held), CM0 starts in rpiboot mode");
        p.board.set_boot(true);
    }
    // 判定が落ち着くまで読んでから始める
    for _ in 0..STABLE_TICKS {
        p.sense().await;
        Timer::after(TICK).await;
    }
    loop {
        let event = {
            let Power { board, .. } = &mut p;
            select3(Timer::after(TICK), EVENTS.receive(), board.wait_source_change()).await
        };
        let now = Instant::now();
        match event {
            Either3::First(()) => {}
            Either3::Second(e) => p.on_event(e, now),
            Either3::Third(()) => {
                // 給電元が変わった：すぐ判定し直す（下の sense）
                info!("power: source changed to {:?}", p.board.source());
            }
        }
        p.sense().await;
        p.step(Instant::now());
    }
}
