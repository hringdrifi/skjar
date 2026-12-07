#!/usr/bin/env python3
"""隠し機能の動画「オーロラの海」を描く。

空にオーロラ、下はオーロラを映す海。小舟に人がたたずみ、最後に空へ SKJÁR のロゴが浮かび上がる。
水平線はスクリーンの下のほうに置き、海はキーボードまで続く（キーのライトが海の照り返しになる）。

    python aurora.py out.mp4                 # 動画（998 × 604、30 fps、60 秒、可逆）と音
    python aurora.py still --stills 10,30,46 # その時刻のコマを still_<秒>.png に

必要なもの：numpy、Pillow、ffmpeg。ロゴは software/os/splash/source.png（--logo で変える）。
できる動画は可逆（H.264 の 4:4:4、約 590 MB）で、Windows のプレイヤーでは開けない。ふつうの mp4 に
するには、もう一度 ffmpeg に通す（software/ui/README.md の「隠し機能の動画」）。
"""
import argparse
import os
import subprocess
import sys
import tempfile
import wave

import numpy as np
from PIL import Image, ImageDraw, ImageFilter

FPS, W, H = 30, 998, 604
SX, SY, SW, SH = 19, 1, 960, 240        # 枠の中のスクリーン
HOR = 172                               # 水平線（枠の y）
TOTAL = 60.0
SR = 44100

rng = np.random.default_rng(7)
LAT = rng.random((8, 256, 256)).astype(np.float32)


def smooth(e0, e1, x):
    t = np.clip((x - e0) / (e1 - e0), 0, 1)
    return t * t * (3 - 2 * t)


def vnoise(u, v, k=0):
    """値ノイズ（0〜1）。u、v は配列でも数でもよい"""
    u, v = np.broadcast_arrays(np.asarray(u, np.float32), np.asarray(v, np.float32))
    iu, iv = np.floor(u).astype(np.int32), np.floor(v).astype(np.int32)
    fu, fv = u - iu, v - iv
    fu, fv = fu * fu * (3 - 2 * fu), fv * fv * (3 - 2 * fv)
    g = LAT[k % 8]
    a, b = g[iu & 255, iv & 255], g[(iu + 1) & 255, iv & 255]
    c, d = g[iu & 255, (iv + 1) & 255], g[(iu + 1) & 255, (iv + 1) & 255]
    return (a + (b - a) * fu) * (1 - fv) + (c + (d - c) * fu) * fv


def fbm(u, v, k=0, octaves=3):
    s, amp, tot = 0.0, 1.0, 0.0
    for o in range(octaves):
        s = s + amp * vnoise(u * 2 ** o + 17.3 * o, v * 1.7 ** o + 5.1 * o, k + o)
        tot += amp
        amp *= 0.5
    return s / tot


# ---- 動かないもの -------------------------------------------------------------------------------
XS = np.arange(W, dtype=np.float32)
YS = np.arange(HOR, dtype=np.float32)

# 空の地の色（上は深い紺、水平線の近くは少し青緑に明るい）
g = (YS / HOR)[:, None]
SKY = np.zeros((HOR, W, 3), np.float32)
SKY[:] = np.array([0.012, 0.016, 0.050]) * (1 - g)[..., None] + np.array([0.020, 0.055, 0.105]) * g[..., None]
SKY += (np.exp(-(HOR - YS) / 22.0)[:, None, None]) * np.array([0.010, 0.045, 0.060])

# 星
NSTAR = 620
star_x = rng.integers(0, W, NSTAR)
star_y = (rng.random(NSTAR) ** 1.3 * (HOR - 6)).astype(int)
star_b = rng.random(NSTAR) ** 4 * 0.9 + 0.08
star_p = rng.random(NSTAR) * 6.28
star_f = 0.6 + rng.random(NSTAR) * 2.2
star_c = np.stack([0.85 + 0.15 * rng.random(NSTAR), 0.9 + 0.1 * rng.random(NSTAR), np.ones(NSTAR)], 1)

# 遠くの陸の影（左右の端だけ。真ん中は海が開けている）
hill = 3 + 15 * fbm(XS * 0.012, 0.0, 5) * (smooth(430, 60, XS) + 0.8 * smooth(650, 960, XS)) \
    + 5 * fbm(XS * 0.05, 3.0, 6) * (smooth(380, 100, XS) + smooth(700, 940, XS))
HILL = smooth(-0.6, 0.6, YS[:, None] - (HOR - hill)[None, :])[..., None]      # 1 = 陸

# オーロラの帯（下の縁の高さ、うねりの幅、細かさ、速さ、色の寄せ方、強さ）
CURTAINS = [
    dict(y0=112, amp=34, f=0.0085, sp=0.045, k=0, tint=0.00, gain=1.15, ln=90),
    dict(y0=84, amp=26, f=0.0110, sp=0.034, k=2, tint=0.35, gain=0.75, ln=70),
    dict(y0=134, amp=20, f=0.0060, sp=0.055, k=4, tint=-0.15, gain=0.60, ln=55),
]
C_LOW = np.array([0.16, 1.00, 0.62], np.float32)    # 縁：明るい青緑
C_MID = np.array([0.08, 0.50, 1.00], np.float32)    # 中ほど：青
C_TOP = np.array([0.62, 0.22, 1.00], np.float32)    # 上：紫


def activity(t):
    """オーロラの強さの移り変わり（0〜1 強）"""
    a = 0.55 * smooth(3, 13, t) + 0.45 * smooth(12, 24, t)
    a *= 1 + 0.25 * np.sin(t * 0.21) * smooth(14, 22, t)
    a += 0.45 * smooth(37, 42.5, t) * (1 - smooth(43, 48, t))      # ロゴの前のひと盛り上がり
    a *= 1 - 0.35 * smooth(44, 50, t)
    return a


def aurora(t):
    out = np.zeros((HOR, W, 3), np.float32)
    act = activity(t)
    if act <= 0.001:
        return out
    for c in CURTAINS:
        k = c["k"]
        edge = c["y0"] + c["amp"] * 2 * (fbm(XS * c["f"] + t * c["sp"], t * 0.03 + k, k, 3) - 0.5)
        slope = np.gradient(edge)
        fold = np.minimum(np.sqrt(1 + (slope * 5) ** 2), 2.6) / 1.4       # 帯がこちらを向くところは濃い
        rays = fbm(XS * 0.022 + t * 0.10 * (1 if k != 2 else -1), t * 0.16 + 9 * k, k + 1, 3)
        rays = smooth(0.26, 0.80, rays) ** 1.3
        fine = 0.74 + 0.26 * vnoise(XS * 0.21 - t * 0.5, t * 0.45 + k, k + 3)   # 細い光の筋
        patch = smooth(0.25, 0.60, fbm(XS * 0.0035 - t * 0.02, t * 0.05 + 3 * k, k + 5, 2))
        ln = c["ln"] * (0.45 + 1.1 * fbm(XS * 0.007 + 4 * k, t * 0.08, k + 2, 2))
        inten = c["gain"] * act * rays * fine * fold * (0.25 + 0.75 * patch)

        d = edge[None, :] - YS[:, None]                                    # 縁からの高さ
        dn = np.maximum(d, 0) / ln[None, :]
        prof = np.where(d >= 0, np.exp(-dn) * (1 - 0.35 * np.exp(-np.maximum(d, 0) / 3.0)), np.exp(d / 5.0))
        hcol = np.clip(dn / 1.9 + c["tint"] * 0.5, 0, 1)[..., None]
        col = np.where(hcol < 0.45, C_LOW + (C_MID - C_LOW) * (hcol / 0.45),
                       C_MID + (C_TOP - C_MID) * ((hcol - 0.45) / 0.55))
        out += (inten[None, :] * prof)[..., None] * col
    # 広い淡い光（帯の後ろの霞）
    haze = act * 0.10 * fbm(XS[None, :] * 0.004 + t * 0.02, YS[:, None] * 0.012 + t * 0.03, 7, 2)
    haze = haze * smooth(HOR, 40, YS)[:, None]
    out += haze[..., None] * np.array([0.15, 0.55, 0.75], np.float32)
    return out


def _box(a, r, axis):
    r = max(1, int(round(r)))
    pad = [(0, 0)] * a.ndim
    pad[axis] = (r + 1, r)
    c = np.cumsum(np.pad(a, pad, mode="edge"), axis=axis, dtype=np.float64)
    n = a.shape[axis]
    hi = np.take(c, np.arange(2 * r + 1, 2 * r + 1 + n), axis=axis)
    lo = np.take(c, np.arange(0, n), axis=axis)
    return ((hi - lo) / (2 * r + 1)).astype(np.float32)


def blur_rgb(img, radius, shrink=4):
    """浮動小数の絵をぼかす（縮めて、箱のぼかしを 3 回かけて、戻す）"""
    h, w = img.shape[:2]
    out = np.empty_like(img)
    for ch in range(3):
        im = Image.fromarray(np.ascontiguousarray(img[..., ch]), "F").resize((w // shrink, h // shrink), Image.BOX)
        a = np.asarray(im, np.float32)
        for _ in range(3):
            a = _box(_box(a, radius / shrink * 0.6, 0), radius / shrink * 0.6, 1)
        out[..., ch] = np.asarray(Image.fromarray(a, "F").resize((w, h), Image.BICUBIC), np.float32)
    return np.maximum(out, 0)


# ---- 舟と人 -------------------------------------------------------------------------------------
BS = 2
BW, BH, SS = 120 * BS, 64 * BS, 3                 # 舟の絵の大きさ（画素）と、描くときの倍率
B_WATER = 50 * BS                            # 絵の中の水面の高さ
BOAT_X, BOAT_Y = 290, HOR + 30          # 舟の真ん中の x、水面の y


def make_boat():
    im = Image.new("L", (BW * SS, BH * SS), 0)
    dr = ImageDraw.Draw(im)

    def P(pts):
        return [(x * SS * BS, y * SS * BS) for x, y in pts]

    # 船体：両端が反り上がった小さな木の舟
    hull = [(14, 39.0), (18, 41.5), (24, 43.6), (34, 44.9), (60, 45.4), (86, 44.9), (96, 43.6), (102, 41.5),
            (106, 39.0), (108.5, 36.2), (104, 42.5), (98, 47.2), (88, 50.6), (32, 50.6), (22, 47.2),
            (16, 42.5), (11.5, 36.2)]
    dr.polygon(P(hull), fill=255)
    # 舳先の灯りの柱
    dr.line(P([(96, 44), (96, 30)]), fill=255, width=int(0.9 * SS * BS))
    dr.line(P([(96, 30.4), (92.5, 30.4)]), fill=255, width=int(0.8 * SS * BS))
    # 人：長い上着で立って、空を見上げている（少し後ろに反った背）
    px0 = 50.0
    coat = [(px0 - 3.6, 45.5), (px0 - 3.2, 34.5), (px0 - 2.9, 28.2), (px0 - 1.4, 26.6), (px0 + 1.6, 26.6),
            (px0 + 3.1, 28.2), (px0 + 3.4, 34.5), (px0 + 4.2, 45.5)]
    dr.polygon(P(coat), fill=255)
    dr.ellipse([(px0 - 2.1 + 0.5) * SS * BS, 21.3 * SS * BS, (px0 + 2.1 + 0.5) * SS * BS, 25.9 * SS * BS], fill=255)      # 頭（少し上向き）
    dr.polygon(P([(px0 - 0.8, 25.2), (px0 + 1.6, 25.2), (px0 + 1.3, 27.2), (px0 - 1.0, 27.2)]), fill=255)   # 首
    # 腕（体に沿って下ろす）
    dr.line(P([(px0 + 3.0, 29.0), (px0 + 4.3, 36.5)]), fill=255, width=int(1.5 * SS * BS))
    dr.line(P([(px0 - 2.9, 29.0), (px0 - 3.9, 36.5)]), fill=255, width=int(1.5 * SS * BS))
    return im


BOAT_IM = make_boat()
LANTERN = (92.5 * BS, 32.6 * BS)                  # 絵の中の灯りの位置


def boat_mask(t):
    """舟の影（0〜1）と、灯りの位置（枠の座標）"""
    ang = 1.6 * np.sin(t * 0.9) + 0.6 * np.sin(t * 0.53 + 1)
    bob = 0.9 * np.sin(t * 0.7 + 0.5)
    im = BOAT_IM.rotate(ang, Image.BICUBIC, center=(BW // 2 * SS, B_WATER * SS))
    m = np.asarray(im.resize((BW, BH), Image.LANCZOS), np.float32) / 255
    a = np.radians(-ang)
    dx, dy = LANTERN[0] - BW // 2, LANTERN[1] - B_WATER
    lx = BW // 2 + dx * np.cos(a) - dy * np.sin(a)
    ly = B_WATER + dx * np.sin(a) + dy * np.cos(a)
    x0, y0 = BOAT_X - BW // 2, int(round(BOAT_Y - B_WATER + bob))
    return np.clip(m, 0, 1), x0, y0, x0 + lx, y0 + ly


# ---- ロゴ ---------------------------------------------------------------------------------------
def load_logo(path):
    src = np.asarray(Image.open(path).convert("RGB").resize((SW, SH), Image.LANCZOS), np.float32) / 255
    yy, xx = np.mgrid[0:SH, 0:SW].astype(np.float32)
    mask = smooth(292, 322, xx) * smooth(650, 620, xx) * smooth(38, 58, yy) * smooth(152, 134, yy)
    layer = np.clip(src - np.array([0.035, 0.025, 0.09]), 0, 1) * mask[..., None]
    full = np.zeros((HOR, W, 3), np.float32)
    full[SY:HOR, SX:SX + SW] = layer[:HOR - SY]
    glow = blur_rgb(full, 14) * 1.6
    soft = np.zeros((HOR, W), np.float32)
    soft[SY:HOR, SX:SX + SW] = mask[:HOR - SY]
    return full, glow, soft


# ---- 海 -----------------------------------------------------------------------------------------
SEA_H = H - HOR
DS = np.arange(SEA_H, dtype=np.float32)                     # 水平線からの深さ（画素）
SEA_BASE = np.array([0.006, 0.016, 0.034], np.float32)


def sea(sky, t):
    """空を水面に映す。下（キーボードのあたり）ほど、ゆるく大きく揺れる"""
    f = (HOR - 2) * (1 - np.exp(-DS / 105.0))                # 空のどの高さを映すか
    wob = (vnoise(DS * 0.33, t * 1.3, 1) - 0.5) * np.minimum(DS / 8, 9)
    row_a = np.clip(HOR - 1 - f + wob, 0, HOR - 1).astype(np.int32)
    wob2 = (vnoise(DS * 0.21 + 40, t * 1.0, 2) - 0.5) * np.minimum(DS / 6, 14)
    row_b = np.clip(HOR - 1 - f + wob2, 0, HOR - 1).astype(np.int32)
    amp = np.minimum(1.5 + DS / 10, 16)
    shift = ((fbm(DS * 0.28, t * 0.9, 3, 2) - 0.5) * 2 * amp)
    col = np.clip(XS[None, :] + shift[:, None], 0, W - 1).astype(np.int32)
    col2 = np.clip(XS[None, :] - shift[:, None] * 0.7 + 3, 0, W - 1).astype(np.int32)
    r = 0.5 * (sky[row_a[:, None], col] + sky[row_b[:, None], col2])
    # さざ波のきらめき（横に長い筋）
    glint = fbm(XS[None, :] * 0.018 + t * 0.12, DS[:, None] * (0.42 / (1 + DS[:, None] / 160)) - t * 0.5, 4, 2)
    r = r * (0.50 + 1.05 * smooth(0.28, 0.75, glint))[..., None]
    fres = (0.62 + 0.25 * smooth(0, 70, DS))[:, None, None]
    led = (1 + 0.9 * smooth(SY + SH - HOR - 5, SY + SH - HOR + 70, DS))[:, None, None]   # 画面の外はライト用に明るく
    base = SEA_BASE * (1 - 0.5 * smooth(0, 200, DS))[:, None, None]
    out = base + r * fres * led
    peak = out.max(2, keepdims=True)                       # 白く飛ばさない（色を保ったまま抑える）
    return out * np.where(peak > 0.9, 0.9 / np.maximum(peak, 1e-6), 1.0)


# ---- 1 コマ -------------------------------------------------------------------------------------
def render(t, logo):
    full, glow, soft = logo
    a2 = smooth(41.5, 46.5, t)                # ロゴの線
    a1 = smooth(39.5, 44.0, t)                # ロゴの光（先に出る）
    au = aurora(t)
    au *= (1 - 0.72 * a2 * blur_soft(soft))[..., None]
    au = _box(au, 1.6, 1)
    au = au + 0.55 * blur_rgb(au, 16)
    sky = SKY + 1 - np.exp(-au * 1.55)

    tw = 0.72 + 0.28 * np.sin(t * star_f + star_p)
    dim = 1 - 0.55 * np.clip(au[star_y, star_x].max(1) * 1.5, 0, 1)
    sky[star_y, star_x] += (star_b * tw * dim)[:, None] * star_c
    big = star_b > 0.55
    for ox, oy in ((1, 0), (-1, 0), (0, 1), (0, -1)):
        yy, xx = np.clip(star_y[big] + oy, 0, HOR - 1), np.clip(star_x[big] + ox, 0, W - 1)
        sky[yy, xx] += (star_b[big] * tw[big] * 0.22)[:, None] * star_c[big]

    lg = full * a2 + glow * (0.75 * a1 * (1 - 0.45 * a2))
    sky = 1 - (1 - np.clip(sky, 0, 1)) * (1 - np.clip(lg, 0, 1))

    land = np.array([0.010, 0.020, 0.036], np.float32)
    sky_l = sky * (1 - HILL) + land * HILL
    img = np.empty((H, W, 3), np.float32)
    img[:HOR] = sky_l
    img[HOR:] = sea(sky_l, t)
    img[HOR:HOR + 2] = img[HOR:HOR + 2] * 0.8 + np.array([0.012, 0.03, 0.045])     # 水平線の淡い明るみ

    # 舟：水に映る影、船体と人、灯り
    m, x0, y0, lx, ly = boat_mask(t)
    wl = y0 + B_WATER                                    # 水面の y
    for i in range(60):                                  # 映り込み（水面より上の形を、下へ折り返す）
        srow = B_WATER - 1 - int(i * 1.3)
        if srow < 0:
            break
        dx = int(round(np.sin(i * 0.9 + t * 2.3) * (0.8 + i * 0.10)))
        seg = m[srow] * (0.85 * np.exp(-i / 26.0))
        xa = x0 + dx
        img[wl + i, xa:xa + BW] *= (1 - seg)[:, None]
    dark = np.array([0.006, 0.009, 0.016], np.float32)
    top = m[:B_WATER + 2]
    reg = img[y0:y0 + B_WATER + 2, x0:x0 + BW]
    reg[:] = reg * (1 - top[..., None]) + dark * top[..., None]

    warm = np.array([1.0, 0.66, 0.30], np.float32)
    flick = 0.9 + 0.1 * np.sin(t * 7.3) * np.sin(t * 3.1)
    yy, xx = np.mgrid[int(ly) - 16:int(ly) + 17, int(lx) - 16:int(lx) + 17].astype(np.float32)
    r2 = (xx - lx) ** 2 + (yy - ly) ** 2
    gl = flick * (1.3 * np.exp(-r2 / 4.5) + 0.32 * np.exp(-r2 / 40.0) + 0.08 * np.exp(-r2 / 160.0))
    img[int(ly) - 16:int(ly) + 17, int(lx) - 16:int(lx) + 17] += gl[..., None] * warm
    for i in range(64):                                  # 灯りが水に落とす筋
        y = wl + 2 + i
        cx = lx + np.sin(i * 0.8 + t * 2.6) * (0.8 + i * 0.07)
        wdt = 2.0 + i * 0.07
        on = 0.5 + 0.5 * np.sin(i * 1.7 - t * 3.0)
        xr = np.arange(int(cx) - 8, int(cx) + 9)
        img[y, xr] += (flick * 0.50 * np.exp(-i / 22.0) * (0.35 + 0.65 * on)
                       * np.exp(-((xr - cx) / wdt) ** 2))[:, None] * warm

    fade = smooth(0, 2.5, t) * (1 - smooth(TOTAL - 4.5, TOTAL - 0.4, t))
    return (np.clip(img * fade, 0, 1) ** (1 / 1.12) * 255 + 0.5).astype(np.uint8)


_soft_cache = {}


def blur_soft(soft):
    if "v" not in _soft_cache:
        _soft_cache["v"] = blur_rgb(np.repeat(soft[..., None], 3, 2), 22)[..., 0]
    return _soft_cache["v"]


# ---- 音 -----------------------------------------------------------------------------------------
def make_audio():
    n = int(TOTAL * SR)
    t = np.arange(n) / SR
    r = np.random.default_rng(3)
    mix = np.zeros((n, 2))
    # 持続する和音（D の sus2。ロゴのところで長三度が加わる）
    voices = [(73.42, 0.30, 0), (110.0, 0.22, 0), (146.83, 0.20, 0), (164.81, 0.13, 0), (220.0, 0.10, 0),
              (185.0, 0.14, 40), (369.99, 0.07, 41), (293.66, 0.08, 20)]
    for i, (f, a, start) in enumerate(voices):
        env = smooth(start, start + 9, t) * (0.7 + 0.3 * np.sin(t * (0.11 + 0.03 * i) + i))
        for det, pan in ((-0.25, 0.3), (0.25, 0.7)):
            ph = 2 * np.pi * (f + det) * t + 0.4 * np.sin(2 * np.pi * 0.07 * t + i)
            s = np.sin(ph) + 0.18 * np.sin(2 * ph) + 0.05 * np.sin(3 * ph)
            mix[:, 0] += s * env * a * (1 - pan)
            mix[:, 1] += s * env * a * pan
    # 波の音（低めの雑音が、ゆっくり寄せて返す）
    freq = np.fft.rfftfreq(n, 1 / SR)
    shape = (freq / 300) / (1 + (freq / 300) ** 2) / (1 + (freq / 2500) ** 4)
    for ch in range(2):
        noise = np.fft.irfft(np.fft.rfft(r.standard_normal(n)) * shape, n)
        noise /= np.abs(noise).max()
        swell = (0.5 + 0.5 * np.sin(2 * np.pi * t / 7.3 + ch * 0.6)) ** 2.2 * (0.7 + 0.3 * np.sin(t / 3.1))
        mix[:, ch] += noise * (0.10 + 0.55 * swell) * 0.9
    # ロゴが出るところの、遠い鐘のような音
    for start, f, pan in ((41.6, 587.33, 0.4), (42.5, 739.99, 0.65), (43.4, 880.0, 0.35), (44.6, 1174.66, 0.6),
                          (46.2, 739.99, 0.5)):
        age = np.maximum(t - start, 0)
        env = (t >= start) * (1 - np.exp(-age / 0.004)) * np.exp(-age / 2.6)
        s = np.sin(2 * np.pi * f * age) + 0.35 * np.sin(2 * np.pi * f * 2.01 * age) * np.exp(-age / 0.9)
        mix[:, 0] += s * env * 0.10 * (1 - pan)
        mix[:, 1] += s * env * 0.10 * pan
    mix *= (smooth(0, 3, t) * (1 - smooth(TOTAL - 5, TOTAL - 0.2, t)))[:, None]
    mix *= 0.6 / np.abs(mix).max()
    return (mix * 32767).astype("<i2")


def main():
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("out")
    ap.add_argument("--logo", default=os.path.join(os.path.dirname(os.path.abspath(__file__)),
                                               "..", "..", "os", "splash", "source.png"))
    ap.add_argument("--stills", help="秒,秒,…")
    ap.add_argument("--seconds", type=float, default=TOTAL)
    args = ap.parse_args()
    logo = load_logo(args.logo)
    raw = ["-f", "rawvideo", "-pix_fmt", "rgb24", "-s", f"{W}x{H}"]
    if args.stills:
        for s in args.stills.split(","):
            Image.fromarray(render(float(s), logo)).save(f"{args.out}_{float(s):04.1f}.png")
        return
    with tempfile.TemporaryDirectory() as tmp:
        wav = os.path.join(tmp, "a.wav")
        with wave.open(wav, "wb") as w:
            w.setnchannels(2)
            w.setsampwidth(2)
            w.setframerate(SR)
            w.writeframes(make_audio().tobytes())
        frames = int(min(args.seconds, TOTAL) * FPS)
        proc = subprocess.Popen(["ffmpeg", "-loglevel", "error", "-y", *raw, "-r", str(FPS), "-i", "-", "-i", wav,
                                 "-c:v", "libx264rgb", "-qp", "0", "-preset", "veryfast", "-c:a", "pcm_s16le",
                                 "-shortest", args.out], stdin=subprocess.PIPE)
        for i in range(frames):
            proc.stdin.write(render(i / FPS, logo).tobytes())
            if (i + 1) % 150 == 0:
                print(f"  {i + 1} / {frames}", flush=True)
        proc.stdin.close()
        if proc.wait() != 0:
            sys.exit("ffmpeg failed")
    print("wrote", args.out)


if __name__ == "__main__":
    main()
