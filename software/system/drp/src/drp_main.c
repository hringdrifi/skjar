/*
 * skjar-drp：サイバーデッキモードの間、Port B を DRP（USB ホストにもなる）にする（Linux のみ）。
 *
 * design-decisions.md の 1.1、schematic/power.md の 8 章、protocol.md の 1.3（`DRP`）。
 *
 *   skjar-drp [--i2c <dev>] [--serial <dev>] [run]   DRP にして、止められるまで続ける（systemd の skjar-drp.service）
 *   skjar-drp [--i2c <dev>] [--serial <dev>] off      UFP に戻して DRP,0 を送る（手で戻すとき）
 *   skjar-drp [--i2c <dev>] status                    TUSB320 のレジスタを読んで表示する
 *
 *   --i2c <dev>     TUSB320 のいる I²C（既定 /dev/i2c-1。I2C1 の 0x47）。none なら TUSB320 に触らない
 *                   （TUSB320 のない試作機で、RP2040 に DRP が届くかだけを試す）
 *   --serial <dev>  RP2040 との UART（既定 /dev/serial0）。- なら送る行を標準エラーに出すだけ
 *
 * run の順番：
 *   1. TUSB320 を確かめる（0x00〜0x07 が "TUSB320"）。いなければ、何もせずに終わる（Port B はデバイスのまま）
 *   2. RP2040 に DRP,1 を送ってから、TUSB320 を DRP（Try.SNK）にする。逆の順だと、その間に機器を挿されたとき、
 *      TUSB320 の出す Rp を RP2040 が Default の充電器と見誤り、負荷を落とす（firmware/rp2040/src/power.rs）
 *   3. 1 秒ごとに DRP,1 を送り直す（RP2040 は 3 秒届かなければ DRP をやめる。RP2040 だけが再起動したときも
 *      1 秒で戻る）。TUSB320 のモードが変わっていたら（リセットされた）DRP にし直す。つながったものが
 *      変わったらログに出し、INTERRUPT_STATUS を消す（INT は使わないが、Low のまま残さない）
 *   4. SIGTERM / SIGINT で、TUSB320 を UFP に戻し、CC が落ち着く（RP2040 は 15 ms ごとに 3 回同じ値で採る）のを
 *      待ってから DRP,0 を送る
 *
 * 役割（ホストかデバイスか）は基板が決める：機器がつながると TUSB320 の ID が Low になり、Q3 が CM0 の
 * USB_OTG を引く。dwc2 は dr_mode=otg（config.txt）で、それを見て切り替わる。なので、ここでは TUSB320 の
 * モードを変えるだけで、カーネルの extcon-usbc-tusb320 は使わない（Try.SNK を設定できず、probe でチップを
 * リセットして PORT ピンのモードに戻すため）。
 *
 * UART は UI（skjar-ui）や、キーボードモードのアプリも開く。ここは書くだけで読まないので、相手の受信を
 * 横取りしない。1 行を 1 回の write で送るので、行が混ざらない。
 */
#include <errno.h>
#include <fcntl.h>
#include <linux/i2c-dev.h>
#include <linux/i2c.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <time.h>
#include <unistd.h>

#include "link.h"
#include "serial_port.h"
#include "tusb320.h"

#define RESEND_MS 1000      /* DRP,1 を送り直す間隔（RP2040 は 3 秒で切る） */
#define SETTLE_MS 300       /* UFP に戻してから DRP,0 を送るまで */

static volatile sig_atomic_t stop_requested;
static int i2c_fd = -1;     /* -1：TUSB320 に触らない（--i2c none） */
static bool serial_dry_run;

static void on_signal(int sig)
{
    (void)sig;
    stop_requested = 1;
}

/* ms だけ待つ。interruptible なら、止める合図（SIGTERM など）で途中で戻る */
static void wait_ms(int ms, bool interruptible)
{
    struct timespec ts = {ms / 1000, (long)(ms % 1000) * 1000000L};
    while (nanosleep(&ts, &ts) != 0 && errno == EINTR && !(interruptible && stop_requested))
        ;
}

/* ---- I²C（i2c-dev。SMBus のバイトの読み書き） ---- */

static bool reg_read(uint8_t reg, uint8_t *value)
{
    struct i2c_msg msgs[2] = {
        {.addr = TUSB320_ADDR, .flags = 0, .len = 1, .buf = &reg},
        {.addr = TUSB320_ADDR, .flags = I2C_M_RD, .len = 1, .buf = value},
    };
    struct i2c_rdwr_ioctl_data data = {.msgs = msgs, .nmsgs = 2};
    return ioctl(i2c_fd, I2C_RDWR, &data) == 2;
}

static bool reg_write(uint8_t reg, uint8_t value)
{
    uint8_t buf[2] = {reg, value};
    struct i2c_msg msg = {.addr = TUSB320_ADDR, .flags = 0, .len = 2, .buf = buf};
    struct i2c_rdwr_ioctl_data data = {.msgs = &msg, .nmsgs = 1};
    return ioctl(i2c_fd, I2C_RDWR, &data) == 1;
}

static bool tusb_open(const char *path)
{
    i2c_fd = open(path, O_RDWR);
    if (i2c_fd < 0) {
        fprintf(stderr, "skjar-drp: cannot open %s: %s (is i2c-dev loaded?)\n", path, strerror(errno));
        return false;
    }
    uint8_t id[TUSB320_ID_LEN];
    for (int i = 0; i < TUSB320_ID_LEN; i++) {
        if (!reg_read((uint8_t)(TUSB320_REG_ID + i), &id[i])) {
            fprintf(stderr, "skjar-drp: no TUSB320 at 0x%02X on %s: %s\n", TUSB320_ADDR, path, strerror(errno));
            close(i2c_fd);
            i2c_fd = -1;
            return false;
        }
    }
    if (!tusb320_id_ok(id)) {
        fprintf(stderr, "skjar-drp: the chip at 0x%02X on %s is not a TUSB320\n", TUSB320_ADDR, path);
        close(i2c_fd);
        i2c_fd = -1;
        return false;
    }
    return true;
}

static bool tusb_set_mode(tusb320_mode_t mode, tusb320_pref_t pref)
{
    uint8_t current;
    if (!reg_read(TUSB320_REG_CONTROL, &current))
        return false;
    uint8_t w[3];
    tusb320_mode_writes(current, mode, pref, w);
    if (!reg_write(TUSB320_REG_CONTROL, w[0]) || !reg_write(TUSB320_REG_CONTROL, w[1]))
        return false;
    wait_ms(TUSB320_TERM_WAIT_MS, false);
    if (!reg_write(TUSB320_REG_CONTROL, w[2]))
        return false;
    uint8_t check;
    return reg_read(TUSB320_REG_CONTROL, &check) && tusb320_control_is(check, mode, pref);
}

/* ---- UART ---- */

static void send_drp(bool on)
{
    char line[80];
    size_t len = link_format(line, sizeof line, on ? "DRP,1" : "DRP,0");
    if (serial_dry_run) {
        fprintf(stderr, "skjar-drp > %s", line);
        return;
    }
    if (serial_write(line, len) != (int)len)
        fprintf(stderr, "skjar-drp: cannot write to the RP2040 UART: %s\n", strerror(errno));
}

static bool serial_setup(const char *path)
{
    if (strcmp(path, "-") == 0) {
        serial_dry_run = true;
        return true;
    }
    return serial_open(path);
}

/* ---- 動作 ---- */

static int back_to_ufp(void)
{
    int rc = 0;
    if (i2c_fd >= 0) {
        if (tusb_set_mode(TUSB320_MODE_UFP, TUSB320_PREF_STANDARD)) {
            fprintf(stderr, "skjar-drp: Port B is a USB device only again (UFP)\n");
        } else {
            fprintf(stderr, "skjar-drp: cannot set the TUSB320 back to UFP: %s\n", strerror(errno));
            rc = 1;
        }
        wait_ms(SETTLE_MS, false);
    }
    /* 戻せなかったときも DRP,0 は送る：TUSB320 は CM0 が止まれば UFP で始まり直す。RP2040 が負荷を
     * 先回りで落とすほうが、落とさないより安全 */
    send_drp(false);
    return rc;
}

static int run(void)
{
    struct sigaction sa;
    memset(&sa, 0, sizeof sa);
    sa.sa_handler = on_signal;
    sigaction(SIGTERM, &sa, NULL);
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGHUP, &sa, NULL);

    send_drp(true);
    if (i2c_fd >= 0) {
        if (!tusb_set_mode(TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK)) {
            fprintf(stderr, "skjar-drp: cannot set the TUSB320 to DRP: %s\n", strerror(errno));
            back_to_ufp();
            return 1;
        }
        fprintf(stderr, "skjar-drp: Port B is dual role (DRP, Try.SNK)\n");
    } else {
        fprintf(stderr, "skjar-drp: no TUSB320 (--i2c none); only sending DRP to the RP2040\n");
    }

    int last_attached = -1;
    while (!stop_requested) {
        if (i2c_fd >= 0) {
            uint8_t control, status;
            if (reg_read(TUSB320_REG_CONTROL, &control) &&
                !tusb320_control_is(control, TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK)) {
                fprintf(stderr, "skjar-drp: the TUSB320 left DRP (0x0A = 0x%02X); setting it again\n", control);
                if (!tusb_set_mode(TUSB320_MODE_DRP, TUSB320_PREF_TRY_SNK))
                    fprintf(stderr, "skjar-drp: cannot set the TUSB320 to DRP: %s\n", strerror(errno));
            }
            if (reg_read(TUSB320_REG_STATUS, &status)) {
                int attached = (int)tusb320_attached(status);
                if (attached != last_attached) {
                    fprintf(stderr, "skjar-drp: Port B: %s\n", tusb320_attached_name((tusb320_attached_t)attached));
                    last_attached = attached;
                }
                if (status & TUSB320_INTERRUPT_STATUS)
                    reg_write(TUSB320_REG_STATUS, status);  /* 1 を書き戻して消す（ほかの RW のビットはそのまま） */
            }
        }
        send_drp(true);
        wait_ms(RESEND_MS, true);
    }
    return back_to_ufp();
}

static int status(void)
{
    if (i2c_fd < 0) {
        fprintf(stderr, "skjar-drp: status needs the TUSB320 (--i2c)\n");
        return 1;
    }
    uint8_t control, st;
    if (!reg_read(TUSB320_REG_CONTROL, &control) || !reg_read(TUSB320_REG_STATUS, &st)) {
        fprintf(stderr, "skjar-drp: cannot read the TUSB320: %s\n", strerror(errno));
        return 1;
    }
    static const char *const modes[] = {"PORT pin (UFP)", "UFP", "DFP", "DRP"};
    static const char *const prefs[] = {"standard", "Try.SNK", "reserved", "Try.SRC"};
    printf("mode:     %s%s\n", modes[(control & TUSB320_MODE_MASK) >> TUSB320_MODE_SHIFT],
           (control & TUSB320_DISABLE_TERM) ? " (termination disabled)" : "");
    printf("DRP pref: %s\n", prefs[(control & TUSB320_PREF_MASK) >> TUSB320_PREF_SHIFT]);
    printf("Port B:   %s\n", tusb320_attached_name(tusb320_attached(st)));
    printf("0x09 = 0x%02X, 0x0A = 0x%02X\n", st, control);
    return 0;
}

static void usage(void)
{
    fprintf(stderr, "usage: skjar-drp [--i2c <dev>|none] [--serial <dev>|-] [run|off|status]\n");
}

int main(int argc, char **argv)
{
    const char *i2c_path = "/dev/i2c-1";
    const char *serial_path = "/dev/serial0";
    const char *command = "run";
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--i2c") == 0 && i + 1 < argc) {
            i2c_path = argv[++i];
        } else if (strcmp(argv[i], "--serial") == 0 && i + 1 < argc) {
            serial_path = argv[++i];
        } else if (argv[i][0] != '-' && (strcmp(argv[i], "run") == 0 || strcmp(argv[i], "off") == 0 ||
                                         strcmp(argv[i], "status") == 0)) {
            command = argv[i];
        } else {
            usage();
            return 2;
        }
    }

    bool use_i2c = strcmp(i2c_path, "none") != 0;
    if (strcmp(command, "status") == 0)
        return use_i2c && tusb_open(i2c_path) ? status() : 1;

    bool off = strcmp(command, "off") == 0;
    if (use_i2c && !tusb_open(i2c_path) && !off) {
        /* TUSB320 のない基板や試作機：DRP にできないので、RP2040 にも知らせない（Port B はデバイスのまま）。
         * off は、DRP,0 だけでも送る */
        fprintf(stderr, "skjar-drp: Port B stays a USB device only\n");
        return 0;
    }
    if (!serial_setup(serial_path)) {
        /* RP2040 に DRP,1 を届けられないなら DRP にしない（機器を挿したとき、RP2040 が充電器と見誤る）。
         * off は、DRP,0 が届かなくても TUSB320 を UFP に戻す */
        if (!off) {
            fprintf(stderr, "skjar-drp: Port B stays a USB device only\n");
            if (i2c_fd >= 0)
                close(i2c_fd);
            return 1;
        }
    }

    int rc = off ? back_to_ufp() : run();
    if (!serial_dry_run)
        serial_close();
    if (i2c_fd >= 0)
        close(i2c_fd);
    return rc;
}
