#!/usr/bin/env python3
"""4. 個人の設定を入れる：マウントしたイメージに、ユーザー・Wi-Fi・SSH などを書く。

personalize.sh から呼ばれる。設定は標準入力の JSON（build.py が作る。ファイルや引数には残さない）。
"""
import json
import os
import subprocess
import sys
import uuid

M = "/mnt/image"


def in_image(*args, stdin=None):
    env = {"PATH": "/usr/local/sbin:/usr/local/bin:/usr/sbin:/usr/bin:/sbin:/bin", "HOME": "/root", "LC_ALL": "C.UTF-8"}
    subprocess.run(["chroot", M, *args], check=True, env=env, input=stdin, text=True)


def write(path, text, mode=0o644):
    with open(os.open(M + path, os.O_WRONLY | os.O_CREAT | os.O_TRUNC, mode), "w", encoding="utf-8") as f:
        f.write(text)
    os.chmod(M + path, mode)


def replace_lines(path, values):
    """KEY=... の行を書き換える。なければ足す"""
    with open(M + path, encoding="utf-8") as f:
        lines = f.read().splitlines()
    for key, value in values.items():
        lines = [line for line in lines if not line.startswith(key + "=")] + [f'{key}="{value}"']
    write(path, "\n".join(lines) + "\n")


def keyfile_value(text):
    """GLib のキーファイルの値：\\ と先頭の空白をエスケープする"""
    text = text.replace("\\", "\\\\")
    return "\\s" + text[1:] if text.startswith(" ") else text


def wifi_keyfile(ssid, psk):
    """NetworkManager の接続。netplan を通すと起動が約 17 秒延びるので、キーファイルで置く
    （docs/open-items.md の「起動の速さ」）。SSID はどんな文字でもよいよう、バイトの並びで書く"""
    text = f"""[connection]
id=wifi
uuid={uuid.uuid4()}
type=wifi

[wifi]
mode=infrastructure
ssid={"".join(f"{b};" for b in ssid.encode())}
"""
    if psk:
        text += f"""
[wifi-security]
key-mgmt=wpa-psk
psk={keyfile_value(psk)}
"""
    return text + """
[ipv4]
method=auto

[ipv6]
method=auto
"""


def main():
    c = json.load(sys.stdin)
    user = c["USER_NAME"]

    # ユーザー：公式のイメージの pi（UID 1000）の名前を変える。userconf は、最初の起動の質問も止める
    password_hash = subprocess.run(["openssl", "passwd", "-6", "-stdin"], input=c["password"] + "\n",
                                   check=True, capture_output=True, text=True).stdout.strip()
    in_image("/usr/lib/userconf-pi/userconf", user, password_hash)
    # userconf は最後にログイン画面（getty@tty1）を有効にする。UI と取り合って UI が出なくなるので、止め直す
    in_image("systemctl", "disable", "getty@tty1.service")

    write("/etc/hostname", c["HOSTNAME"] + "\n")
    with open(M + "/etc/hosts", encoding="utf-8") as f:
        hosts = [line for line in f.read().splitlines() if not line.startswith("127.0.1.1")]
    write("/etc/hosts", "\n".join(hosts) + f"\n127.0.1.1\t{c['HOSTNAME']}\n")

    if c["WIFI_SSID"]:
        write("/etc/NetworkManager/system-connections/wifi.nmconnection",
              wifi_keyfile(c["WIFI_SSID"], c["wifi_password"]), 0o600)
        # 公式のイメージは、国が決まるまで Wi-Fi を切ってある（NetworkManager の状態と rfkill の両方）。
        # 国は下の cmdline.txt で決めるので、両方とも入れる。CM0 の実機で、切れたままになるのを確かめた（2026-12-25）
        write("/var/lib/NetworkManager/NetworkManager.state",
              "[main]\nNetworkingEnabled=true\nWirelessEnabled=true\nWWANEnabled=true\n", 0o600)
        os.makedirs(M + "/etc/systemd/system/NetworkManager.service.d", exist_ok=True)
        write("/etc/systemd/system/NetworkManager.service.d/skjar-wifi.conf",
              "[Service]\nExecStartPre=-/usr/sbin/rfkill unblock wifi\n")
    cmdline = M + "/boot/firmware/cmdline.txt"
    with open(cmdline) as f:
        words = [w for w in f.read().split() if not w.startswith("cfg80211.ieee80211_regdom=")]
    with open(cmdline, "w") as f:
        f.write(" ".join(words + ["cfg80211.ieee80211_regdom=" + c["WIFI_COUNTRY"]]) + "\n")

    if c["SSH"] == "yes":
        in_image("systemctl", "enable", "ssh.service")
        if c["ssh_key"]:
            in_image("install", "-d", "-m", "700", "-o", user, "-g", user, f"/home/{user}/.ssh")
            write(f"/home/{user}/.ssh/authorized_keys", c["ssh_key"].strip() + "\n", 0o600)
            in_image("chown", f"{user}:{user}", f"/home/{user}/.ssh/authorized_keys")
        if c["SSH_PASSWORD_LOGIN"] == "no":
            write("/etc/ssh/sshd_config.d/10-skjar.conf", "PasswordAuthentication no\n")

    os.path.exists(f"{M}/usr/share/zoneinfo/{c['TIMEZONE']}") or sys.exit(f"TIMEZONE が違う：{c['TIMEZONE']}")
    write("/etc/timezone", c["TIMEZONE"] + "\n")
    in_image("ln", "-sfn", f"/usr/share/zoneinfo/{c['TIMEZONE']}", "/etc/localtime")
    replace_lines("/etc/default/keyboard", {"XKBLAYOUT": c["KEYBOARD"]})
    with open(M + "/etc/locale.gen", "a", encoding="utf-8") as f:
        f.write(f"{c['LOCALE']} UTF-8\n")
    in_image("locale-gen")
    write("/etc/default/locale", f"LANG={c['LOCALE']}\n")


main()
