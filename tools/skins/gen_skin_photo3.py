# -*- coding: utf-8 -*-
"""Photoreal retro skins v3, drawn from front photos of the real phones (refs in ../_ref_photo, reference only).
Classic (N-Gage 2003): olive metallic body with the "ears", olive cradle around a spun-silver d-pad disc with orange
arrow ticks, silver faceplate with the 3D "carbon" dome grid, black glossy U bezel with a clear rim, satin silver
bullet-shaped keys tilted along the rows, orange 5/7.
QD (2004): dark olive matte bean body (no ears), black glossy face, bone-grey crescent panels, petal fan keys in
alternating light/black columns, orange 5/7 labels; the d-pad is the v2 QD dish.
Hit zones, presets and the game window are the base (gen_skin.py / layout.json) unchanged.

    python gen_skin_photo3.py [classic|qd|all] [--one]
"""
import os, sys, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import gaussian_filter, distance_transform_edt, shift as nd_shift

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_skin as G
import gen_skin_photo as P1
import gen_skin_photo2 as P2
from gen_skin_photo import (W, H, S, WW, HH, X, Y, hexc, sd_circle, sd_rrect, edge, soft, GX, GY, GW, GH, DIRS)

C0 = P2.C0
FONT_I, FONT_B = "C:/Windows/Fonts/segoeuiz.ttf", P2.FONT_B     # bold italic: crisp at 640x360
LETTERS = P2.LETTERS

VARIANTS = {
    "F_classic": dict(base="A_classic", lab="#33363C", hot="#E8641A", arrow="#E2601C", end="#D8231E", call="#22A048",
                      nokia="#D9DCE0"),
    "G_qd": dict(base="B_qd", lab="#2A2C31", lab_dark="#C9CDD3", hot="#EE7A22", arrow="#2A2D33", end="#D8231E",
                 call="#22A048", nokia="#C9CDD3"),
}

# ------------------------------------------------------------------ helpers
def mask_sd(draw_fn):
    """signed distance (canvas px, <0 inside) of a shape drawn with PIL in canvas coordinates"""
    im = Image.new("L", (WW, HH), 0); d = ImageDraw.Draw(im)
    draw_fn(d, lambda pts: [(x * S, y * S) for x, y in pts])
    m = np.asarray(im) > 127
    return ((distance_transform_edt(~m) - distance_transform_edt(m)) / S).astype(np.float32)

def smin(a, b, k):
    h = np.clip(.5 + .5 * (b - a) / k, 0, 1); return b * (1 - h) + a * h - k * h * (1 - h)

def sd_pill(cx, cy, w, h, ang, taper=0., rad=None, tdir=1):
    """rounded bar along ang (rad); taper > 0 narrows one end (tdir 1: the -u end, -1: the +u end) -> bullet key"""
    c, s = math.cos(ang), math.sin(ang)
    u = (X - cx) * c + (Y - cy) * s; v = -(X - cx) * s + (Y - cy) * c
    v = v / np.clip(1 - taper * (-tdir * u / (w / 2)).clip(0, 1), .4, 1)
    rad = h * .48 if rad is None else rad
    qx = np.abs(u) - (w / 2 - rad); qy = np.abs(v) - (h / 2 - rad)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - rad

class Scene:
    def __init__(s):
        s.h = np.zeros((HH, WW), np.float32); s.alb = np.zeros((HH, WW, 3), np.float32)
        s.metal = np.zeros((HH, WW), np.float32); s.ks = np.zeros((HH, WW), np.float32)
        s.sh = np.full((HH, WW), 20, np.float32); s.gloss = np.zeros((HH, WW), np.float32)
    def put(s, mask, h, col, m=0., k=.3, sh=20., gloss=0.):
        s.h = np.where(mask > .5, h, s.h)
        a = mask[..., None]
        col = col if isinstance(col, np.ndarray) and col.ndim == 3 else hexc(col) if isinstance(col, str) else col
        s.alb[:] = s.alb * (1 - a) + col * a
        for arr, val in ((s.metal, m), (s.ks, k), (s.sh, sh), (s.gloss, gloss)):
            arr[:] = arr * (1 - mask) + val * mask

RNG = np.random.default_rng(7)
GRAIN = gaussian_filter(RNG.standard_normal((HH, WW)).astype(np.float32), .9)
BRUSH = gaussian_filter(RNG.standard_normal((HH, WW)).astype(np.float32), (.4, 3.0))

def shade(sc, body_mask):
    hmap = sc.h
    gy_, gx_ = np.gradient(hmap)
    n = np.dstack([-gx_ * 1.6, -gy_ * 1.6, np.ones_like(hmap)]); n /= np.linalg.norm(n, axis=2, keepdims=True)
    L = np.array([-.42, -.62, .66], np.float32); L /= np.linalg.norm(L)
    Hh = L + np.array([0, 0, 1], np.float32); Hh /= np.linalg.norm(Hh)
    diff = np.clip(n @ L, 0, 1); spec = np.clip(n @ Hh, 0, 1) ** sc.sh * sc.ks
    # softbox above-left: wide bright band seen in slopes facing up, used for metal and gloss
    env = np.clip(.62 - .55 * n[..., 1] - .15 * n[..., 0], 0, 1.2) + .18 * np.exp(-((n[..., 1] + .25) / .12) ** 2)
    box = np.exp(-((n[..., 1] + .32) / .10) ** 2) * np.exp(-((n[..., 0] + .12) / .30) ** 2)
    fres = (1 - n[..., 2]) ** 2
    ao = np.clip(1 - np.maximum(gaussian_filter(hmap, 5 * S) - hmap, 0) * .24, .45, 1)
    ao *= np.clip(1 - np.maximum(gaussian_filter(hmap, 1.5 * S) - hmap, 0) * .40, .5, 1)
    l2 = np.array([L[0], L[1]]); l2 /= np.linalg.norm(l2); tanel = L[2] / np.hypot(L[0], L[1])
    occ = np.zeros_like(hmap)
    for s_ in np.arange(.5, 10.0, .5):
        dxp, dyp = int(round(l2[0] * s_ * S)), int(round(l2[1] * s_ * S))
        hs = np.roll(np.roll(hmap, -dyp, 0), -dxp, 1)
        occ = np.maximum(occ, np.clip((hs - s_ * tanel - hmap - .05) * 1.2, 0, 1))
    shadow = 1 - .62 * gaussian_filter(occ, 1.4 * S)
    m = sc.metal[..., None]; alb = sc.alb
    lit = alb * (.28 + .80 * diff[..., None]) * ao[..., None] * shadow[..., None]
    lit = lit * (1 - m * .55) + alb * env[..., None] * m * .78 * shadow[..., None] * ao[..., None]
    lit = lit + (spec * shadow)[..., None] * (1 - m * .3 + alb * m * .3)
    g = sc.gloss[..., None]
    lit = lit + g * (.55 * box + .10 * fres)[..., None] * shadow[..., None] * ao[..., None]
    lit = lit * (1 + .035 * BRUSH[..., None] * m) * (1 + .012 * GRAIN[..., None])
    fall = 1.06 - .16 * np.clip((X / W) * .6 + (Y / H) * .4, 0, 1)
    lit = lit * fall[..., None]
    return lit * body_mask[..., None], diff, ao, shadow

def labels_over(out, LAY, diff, ao, shadow, engrave=True):
    sh_ = (np.clip(.5 + .65 * diff, .55, 1.15) * ao * shadow)[..., None]
    la = LAY[..., 3:4]
    out = out * (1 - la) + LAY[..., :3] * sh_ * la
    if engrave:
        lip = np.clip(nd_shift(LAY[..., 3], (-S * .5, -S * .5), order=1) - LAY[..., 3], 0, 1)[..., None]
        out = out * (1 - .25 * lip)
    return out

def glyph_layer(items):
    """items: (cx, cy, ang_deg, draw(d, mx, my)) -> RGBA float layer"""
    img = Image.new("RGBA", (WW, HH), (0, 0, 0, 0))
    for cx, cy, ang, fn in items:
        lay = Image.new("RGBA", (int(90 * S), int(70 * S)), (0, 0, 0, 0)); d = ImageDraw.Draw(lay)
        fn(d, lay.width / 2, lay.height / 2)
        rot = lay.rotate(-ang, resample=Image.BICUBIC, expand=True)
        img.alpha_composite(rot, (int(cx * S - rot.width / 2), int(cy * S - rot.height / 2)))
    return np.asarray(img, np.float32) / 255

def num_label(ch, col, size, ring=None):
    def fn(d, mx, my):
        fs = size * S
        f = ImageFont.truetype(FONT_I, int(fs)); fl = ImageFont.truetype(FONT_I, int(fs * .5))
        let = LETTERS.get(ch, "")
        tw = d.textlength(ch, font=f) + (d.textlength(let, font=fl) + 1 * S if let else 0)
        x0 = mx - tw / 2
        d.text((x0, my), ch, font=f, fill=col, anchor="lm")
        if let: d.text((x0 + d.textlength(ch, font=f) + 1 * S, my + fs * .12), let, font=fl, fill=col, anchor="lm")
        if ring:
            rw, rh = tw / 2 + 6 * S, fs * .64
            d.ellipse((mx - rw, my - rh, mx + rw, my + rh), outline=ring, width=int(2.0 * S))
    return fn

def service_label(kid, v, col):
    def fn(d, mx, my):
        if kid == "key_end": P2.handset(d, mx, my - 3 * S, 11 * S, v["end"], True)
        elif kid == "key_call": P2.handset(d, mx, my - 3 * S, 11 * S, v["call"], False)
        elif kid == "key_123":
            d.text((mx, my), "123", font=ImageFont.truetype(FONT_B, int(12 * S)), fill=col, anchor="mm")
        elif kid in ("key_softleft", "key_softright"):
            d.rounded_rectangle((mx - 9 * S, my - 1.5 * S, mx + 9 * S, my + 1.5 * S), int(1.5 * S), fill=col)
        elif kid == "key_menu":
            for ix in (-1, 1):
                for iy in (-1, 1):
                    d.rectangle((mx + ix * 4 * S - 2 * S, my + iy * 4 * S - 2 * S, mx + ix * 4 * S + 2 * S, my + iy * 4 * S + 2 * S), fill=col)
        elif kid == "key_edit":
            d.line((mx - 7 * S, my + 7 * S, mx + 6 * S, my - 6 * S), fill=col, width=int(3 * S))
            d.polygon([(mx - 9 * S, my + 9 * S), (mx - 8 * S, my + 4 * S), (mx - 4 * S, my + 8 * S)], fill=col)
        elif kid == "key_clear":
            d.text((mx, my), "C", font=ImageFont.truetype(FONT_B, int(17 * S)), fill=col, anchor="mm")
    return fn

def fan(kx, ky, far):
    """one fan for the whole keypad, as on the phones: centre `far` px beyond the screen centre on the other side;
    rows run along rays, columns along arcs. -> new centre, radius R, ray angle th, side, fan centre x, Rref"""
    side = 1 if kx > 320 else -1
    Cx = 320 - side * far
    Rref = abs((546 if side > 0 else 94) - Cx)
    R = abs(kx - Cx); th = math.atan((ky - 180) / Rref)
    return Cx + side * R * math.cos(th), 180 + R * math.sin(th), R, th, side, Cx, Rref

def sd_strip_key(R, hr, th, ha, C, rad, point=0.):
    """fan segment; point > 0 tapers the angular span toward the inner end (pointed row tip, Classic col 0)"""
    dx, dy = X - C[0], Y - C[1]
    r = np.hypot(dx, dy); t = np.arctan2(dy, dx)
    hae = ha * (1 - point * (1 - np.clip((r - (R - hr)) / (hr * 1.3), 0, 1)) ** 1.5) if point else ha
    qr = np.abs(r - R) - (hr - rad)
    qa = (np.abs(P2.wrap(t - th)) - hae) * r + rad
    return np.hypot(np.maximum(qr, 0), np.maximum(qa, 0)) + np.minimum(np.maximum(qr, qa), 0) - rad

def kgeom(k):
    if k["shape"] == "circle": return k["cx"], k["cy"], 2 * k["r"], 2 * k["r"]
    return k["x"] + k["w"] / 2, k["y"] + k["h"] / 2, k["w"], k["h"]

def finish(sc, out, vname, preset, overlay, emis):
    lab = P2.strip_layers(vname, preset, overlay)
    keep = ((Y < 26) | ((X > 176) & (X < 464))).astype(np.float32)[..., None]     # status bar + screen strips only
    L1 = lab["labels"] * np.concatenate([np.ones_like(keep)] * 3 + [keep], -1)
    out = out * (1 - L1[..., 3:4]) + L1[..., :3] * L1[..., 3:4]
    Mk = lab["marks"][..., 3] * (X < 456).astype(np.float32)      # NOKIA + N-GAGE only, no key icons
    v = VARIANTS[vname]
    sh2 = nd_shift(Mk, (S * .5, S * .5), order=1)
    out = out * (1 - .45 * (sh2 * (1 - emis))[..., None])
    out = out * (1 - Mk[..., None] * .92) + hexc(v["nokia"]) * Mk[..., None] * .9
    return Image.fromarray((np.clip(out, 0, 1) * 255).astype(np.uint8)).resize((W, H), Image.LANCZOS)

def screen_bezel(sc, style):
    if style == "classic":   # black glossy U, big rounded bottom, clear raised rim around it
        sdz = sd_rrect(176, -12, 288, 366, 26)
        rim = sd_rrect(172, -14, 296, 372, 29)
        sc.put(soft(rim * S), 6.0 + 1.0 * edge(rim, 2.0), "#9EA4AA", .6, .7, 90, gloss=.6)
        outer = soft(rim * S)
    else:
        sdz = sd_rrect(178, -12, 284, 366, 12); outer = soft(sdz * S)
    sc.put(soft(sdz * S), 5.4 + .9 * edge(sdz, 2.5), "#08090B", 0, .9, 220, gloss=1.0)
    return soft(sdz * S), outer

# ------------------------------------------------------------------ CLASSIC
def body_classic():
    def fn(d, T):
        pts = []
        # top edge: dips toward the bezel, rises to the ear tips
        for i in range(41):
            x = 4 + i * 316 / 40; t = x / 320
            pts.append((x, 24 + 13 * t ** 1.6))
        pts += [(640 - x, y) for x, y in reversed(pts)]
        # right side down, rounded bottom arc
        bot = []
        for i in range(61):
            a = math.pi * i / 60
            bot.append((320 + 320 * math.cos(a) * .995, 300 + 62 * math.sin(a) ** .55))
        d.polygon(T(pts + bot), fill=255)
    return mask_sd(fn)

def carbon(sc, mask):
    p = 11.0                                 # diagonal grid of round domes, as the 2003 faceplate print
    u = (X + Y) / p; v = (X - Y) / p
    fu = 2 * (u - np.floor(u)) - 1; fv = 2 * (v - np.floor(v)) - 1
    d2 = np.clip((fu ** 2 + fv ** 2) / 1.15, 0, 1)
    dome = np.sqrt(1 - d2)
    dark, light = hexc("#3A3D43"), hexc("#A9AEB6")
    col = dark + (light - dark) * np.clip(dome ** 1.4 * 1.1, 0, 1)[..., None]
    return dome, col

def render_classic(vname, preset="default", pressed=(), overlay=False):
    v = VARIANTS[vname]
    D, presets_, keypad_, prect, oact = G.geo(G.THEMES[v["base"]])
    pressed = set(pressed) | ({"key_123"} if overlay else set())
    keys = list(oact) if overlay else list(presets_[preset])
    sc = Scene()
    sdb = body_classic(); mb = soft(sdb * S)
    sc.put(mb, 4.2 + 3.2 * edge(sdb, 9) + .04 * GRAIN, "#66685A", .55, .45, 30)          # olive metallic rim
    # carbon faceplate inset into the body
    sdpl = sdb + 11
    dome, ccol = carbon(sc, None)
    sc.put(soft(sdpl * S), 4.0 + .9 * dome + .4 * edge(sdpl, 2.0), ccol, .25, .55, 40, gloss=.25)
    # olive cradle around the d-pad, merging with the left rim (teardrop pointing at the screen)
    cx, cy = D["cx"], D["cy"]
    sdc = smin(sd_circle(cx, cy, 86), sd_rrect(-40, 30, 120, 210, 40), 30)
    sdc = np.maximum(sdc, sdb + 2)
    sc.put(soft(sdc * S), 5.6 + 2.2 * edge(sdc, 8) + .04 * GRAIN, "#7A7C6A", .5, .45, 30)
    emis, outer = screen_bezel(sc, "classic")
    if overlay:
        px, py, pw, ph = prect; sdp = sd_rrect(px, py, pw, ph, 12)
        sc.put(soft(sdp * S), 4.9 + .8 * edge(sdp, 2.5), "#34373D", .2, .4, 30)
    # d-pad: spun silver disc in a dark recess of the cradle
    rp = D["r_pad"] + 8
    sdw = sd_circle(cx, cy, rp + 4)
    sc.put(soft(sdw * S), 4.6 + .4 * edge(sdw, 1.5), "#24262A", .1, .3, 25)
    sdpad = sd_circle(cx, cy, rp)
    dirp = [s_[0] for s_ in G.SECTORS if "dpad_" + s_[0] in pressed]; okp = "dpad_ok" in pressed
    rr = np.hypot(X - cx, Y - cy); th = np.arctan2(Y - cy, X - cx)
    disc = 6.6 + 2.2 * edge(sdpad, 5) + .7 * (1 - np.clip(rr / rp, 0, 1) ** 2)
    for a in (0, 90, 180, 270):             # shallow dimples under the four arrows
        t = math.radians(a); sx, sy = cx + math.cos(t) * rp * .66, cy - math.sin(t) * rp * .66
        disc = disc - 1.1 * np.exp(-(((X - sx) ** 2 + (Y - sy) ** 2) / (2 * (rp * .16) ** 2)))
    disc = disc - (.9 if okp else .5) * np.exp(-((rr / 9) ** 2))
    tilt = np.zeros_like(X); dd = None
    if len(dirp) == 1:
        dx, dy = DIRS[dirp[0]]; dd = np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, -1, 1); tilt = -8.0 * dd - 1.4
    elif len(dirp) > 1: tilt = np.full_like(X, -1.4)
    if okp: tilt = tilt - 1.6
    spun = .5 + .5 * np.sin(rr * 7.0 + 2.0 * gaussian_filter(GRAIN, 2 * S))
    pc = hexc("#C9CDD2") * (.92 + .10 * spun)[..., None]
    sc.put(soft(sdpad * S), disc + tilt, pc, .85, .7, 60)
    # anisotropic spun-metal highlight: bright radial bow-tie along the light direction
    thL = math.atan2(-.62, -.42)
    bow = np.exp(-(np.sin(th - thL) / .16) ** 2) * np.clip(rr / rp, .15, 1) * soft(sdpad * S)
    sc.alb[:] = np.clip(sc.alb + .22 * bow[..., None], 0, 1.2)
    if dd is not None:
        m_ = soft(sdpad * S)
        sc.alb[:] = sc.alb * (1 - .50 * (np.clip(dd, 0, 1) ** 1.2 * m_))[..., None] + (.16 * np.clip(-dd, 0, 1) ** 1.5 * m_)[..., None]
        gap = soft(sd_circle(cx, cy, rp + 3.0) * S) - m_
        sc.alb[:] = sc.alb * (1 - .85 * gap * np.clip(dd, 0, 1))[..., None]
    elif dirp or okp:
        sc.alb[:] = sc.alb * (1 - (.22 if okp and not dirp else .14) * soft(sdpad * S))[..., None]
    # keys: satin silver bullets tilted along the rows (rows fan from the screen side)
    items = []; pmask = []
    for k in keys:
        kid = k["id"]; pr = kid in pressed
        kx0, ky0, kw, kh = kgeom(k)
        kx, ky, R, th, side, _, _ = fan(kx0, ky0, 260)
        ang = th * side
        if kid in ("key_end", "key_call", "key_softleft", "key_softright", "key_123", "key_menu", "key_edit", "key_clear"):
            sdk = sd_pill(kx, ky, kw * .94, kh * .76, ang, .18, kh * .30, side)
        elif k["shape"] == "circle":
            sdk = sd_pill(kx, ky, kw * .96, kh * .80, ang, .30, None, side)
        else:                                          # row strips: thin grooves between keys, gaps between rows
            Cx = 320 - side * 260; Rref = abs(546 - Cx)
            col0 = abs(kx0 - 488) < 6
            sdk = sd_strip_key(R, 27.8, th, 25.0 / Rref - 2.6 / R, (Cx, 180.0), 5.0, .55 if col0 else 0.)
        slot = sdk - 1.8
        sc.h = np.where(slot < 0, np.minimum(sc.h, 4.0 - .4 * edge(slot, 1.0)), sc.h)
        a = soft(slot * S)[..., None]; sc.alb[:] = sc.alb * (1 - a * .6) + hexc("#141518") * a * .6
        t_ = ang; c_, s_ = math.cos(t_), math.sin(t_)
        u = ((X - kx) * c_ + (Y - ky) * s_) / (kw / 2); w_ = (-(X - kx) * s_ + (Y - ky) * c_) / (kh * .4)
        pil = 1 - np.clip(u * u + w_ * w_, 0, 1)
        hk = (2.9 + .6 * edge(sdk, 3.0) + .2 * pil - .6 * np.clip(u, -1, 1)) if pr else (5.2 + 3.2 * edge(sdk, 3.5) + .9 * pil)
        mk = soft(sdk * S)
        kc = hexc("#C2C6CC") * (1 + .04 * BRUSH)[..., None]
        sc.put(mk, hk, kc, .7, .55, 55)
        if pr: sc.alb[:] = sc.alb * (1 - .07 * mk[..., None]); pmask.append(mk)
        ch = k.get("ngage")
        hot = ch in ("5", "7")
        if kid.startswith("key_") and ch and ch not in ("end", "call", "softleft", "softright", "menu", "edit", "clear", "123"):
            fn = num_label(ch, v["hot"] if hot else v["lab"], 30 if k["shape"] == "circle" else 21, v["hot"] if hot else None)
        else:
            fn = service_label(kid, v, v["lab"])
        items.append((kx + (.6 if pr else 0), ky + (.5 if pr else 0), math.degrees(ang), fn))
    out, diff, ao, shadow = shade(sc, np.maximum(mb, outer))
    out = labels_over(out, glyph_layer(items), diff, ao, shadow)
    # orange arrow ticks on the disc
    DM = P2.dpad_marks(dict(cx=cx, cy=cy, r_pad=rp - 8), dict(arrow=v["arrow"]))
    out = labels_over(out, DM * np.array([1, 1, 1, .9], np.float32), diff, ao, shadow)
    return finish(sc, out, vname, preset, overlay, emis)

# ------------------------------------------------------------------ QD
def body_qd():
    return sd_rrect(2, 22, 636, 400, 78)        # bean: no ears, big rounded corners (bottom runs off-canvas)

def render_qd(vname, preset="default", pressed=(), overlay=False):
    v = VARIANTS[vname]
    D, presets_, keypad_, prect, oact = G.geo(G.THEMES[v["base"]])
    pressed = set(pressed) | ({"key_123"} if overlay else set())
    keys = list(oact) if overlay else list(presets_[preset])
    sc = Scene()
    sdb = body_qd(); mb = soft(sdb * S)
    sc.put(mb, 4.0 + 4.0 * edge(sdb, 14) + .05 * GRAIN, "#4E5045", .08, .22, 12)        # dark olive soft-touch
    # thin lighter lip on the shell edge
    lip = np.exp(-((sdb + 3.0) / 1.6) ** 2) * mb
    sc.alb[:] = sc.alb + .10 * lip[..., None]
    # black glossy face
    sdf = sd_rrect(14, 30, 612, 360, 64)
    sc.put(soft(sdf * S), 4.6 + .6 * edge(sdf, 2.5), "#101113", .0, .8, 160, gloss=.9)
    # bone-grey crescent panels: left one carries the d-pad, right one sits behind the keypad fan
    CC = (320.0, 190.0)
    rr0 = np.hypot(X - CC[0], Y - CC[1])
    left = np.maximum(np.maximum(rr0 - 302, 266 - rr0), X - 176)
    left = np.maximum(left, sdf + 8)
    sc.put(soft(left * S), 5.0 + .8 * edge(left, 3), "#CFCEC5", .0, .55, 70, gloss=.55)
    right = np.maximum(np.maximum(rr0 - 306, 272 - rr0), 452 - X)
    right = np.maximum(right, sdf + 8)
    sc.put(soft(right * S), 5.0 + .8 * edge(right, 3), "#CFCEC5", .0, .55, 70, gloss=.55)
    emis, outer = screen_bezel(sc, "qd")
    if overlay:
        px, py, pw, ph = prect; sdp = sd_rrect(px, py, pw, ph, 12)
        sc.put(soft(sdp * S), 5.2 + .8 * edge(sdp, 2.5), "#16171A", .0, .6, 120, gloss=.8)
    # d-pad: the v2 QD dish, unchanged geometry and materials
    cx, cy = D["cx"], D["cy"]
    sdh = sd_circle(cx, cy, D["r_draw"] + 12)
    sc.put(soft(sdh * S), 4.8 + 1.8 * edge(sdh, 5) + .03 * GRAIN, "#9AA0A8", .35, .5, 35)   # v2 silver housing
    sdw = sd_circle(cx, cy, D["r_draw"] + 1)
    sc.put(soft(sdw * S), 3.6 + .3 * edge(sdw, 1.2), "#15171A", .1, .3, 25)
    rp = D["r_pad"] + 6
    sdpad = sd_circle(cx, cy, rp)
    dirp = [s_[0] for s_ in G.SECTORS if "dpad_" + s_[0] in pressed]; okp = "dpad_ok" in pressed
    rr = np.hypot(X - cx, Y - cy)
    dish = 5.6 + 2.0 * edge(sdpad, 6) + .9 * (1 - np.clip(rr / rp, 0, 1) ** 2)
    for a in (0, 90, 180, 270):
        t = math.radians(a); sx, sy = cx + math.cos(t) * rp * .55, cy - math.sin(t) * rp * .55
        dish = dish - 5.0 * np.exp(-(((X - sx) ** 2 + (Y - sy) ** 2) / (2 * (rp * .22) ** 2)))
    dish = dish - (1.0 if okp else .55) * np.exp(-((rr / 7.5) ** 2))
    tilt = np.zeros_like(X); dd = None
    if len(dirp) == 1:
        dx, dy = DIRS[dirp[0]]; dd = np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, -1, 1); tilt = -8.0 * dd - 1.4
    elif len(dirp) > 1: tilt = np.full_like(X, -1.4)
    if okp: tilt = tilt - 1.6
    sc.put(soft(sdpad * S), dish + tilt + .02 * np.sin(rr * 9.0), "#AEB3BA", .8, .6, 50)
    if dd is not None:
        m_ = soft(sdpad * S)
        sc.alb[:] = sc.alb * (1 - .50 * (np.clip(dd, 0, 1) ** 1.2 * m_))[..., None] + (.16 * np.clip(-dd, 0, 1) ** 1.5 * m_)[..., None]
        gap = soft(sd_circle(cx, cy, rp + 3.0) * S) - m_
        sc.alb[:] = sc.alb * (1 - .75 * gap * np.clip(dd, 0, 1))[..., None]
    elif dirp or okp:
        sc.alb[:] = sc.alb * (1 - (.22 if okp and not dirp else .14) * soft(sdpad * S))[..., None]
    # keys: petal fan, columns alternate bone-grey / black glossy
    items = []
    for k in keys:
        kid = k["id"]; pr = kid in pressed
        kx0, ky0, kw, kh = kgeom(k)
        ch = k.get("ngage")
        numeric = ch and ch not in ("end", "call", "softleft", "softright", "menu", "edit", "clear", "123")
        kx, ky, R, th, side, Cx, Rref = fan(kx0, ky0, 170)
        dark = (ch in ("2", "5", "8", "0")) or kid in ("key_softleft", "key_softright", "key_menu", "key_edit", "key_clear", "key_123")
        if side > 0:                                   # petal of the fan: constant 4.4 px gaps, outer petals taller
            hr = (26.8 if k["shape"] == "rect" and kw == 50 else kw / 2 - 2.2)
            ha = ((25.0 if k["shape"] == "rect" and kh == 44 else kh / 2 + 2.0) / Rref) - 2.2 / R
            sdk = P2.sd_sector(R - hr, R + hr, th, ha, 4.5, (Cx, 180.0))
            ex, ey = hr, ha * R
        else:
            sdk = sd_pill(kx, ky, kw * .94, kh * .76, -th, 0, kh * .34); ex, ey = kw * .47, kh * .38
        ang = math.degrees(th * side)
        slot = sdk - 2.0
        sc.h = np.where(slot < 0, np.minimum(sc.h, 4.2 - .5 * edge(slot, 1.0)), sc.h)
        a = soft(slot * S)[..., None]; sc.alb[:] = sc.alb * (1 - a * .7) + hexc("#0C0D0F") * a * .7
        t_ = math.radians(ang); c_, s_ = math.cos(t_), math.sin(t_)
        u = ((X - kx) * c_ + (Y - ky) * s_) / max(ex, 1); w_ = (-(X - kx) * s_ + (Y - ky) * c_) / max(ey, 1)
        pil = 1 - np.clip(u * u + w_ * w_, 0, 1)
        hk = (3.1 + .6 * edge(sdk, 3.0) + .2 * pil - .6 * np.clip(u, -1, 1)) if pr else (5.4 + 3.0 * edge(sdk, 3.0) + .9 * pil)
        mk = soft(sdk * S)
        if dark: sc.put(mk, hk, "#1B1C1F", .0, .9, 140, gloss=.9)
        else:    sc.put(mk, hk, "#D6D5CD", .0, .55, 60, gloss=.5)
        if pr: sc.alb[:] = sc.alb * (1 - .07 * mk[..., None])
        hot = ch in ("5", "7")
        lc = v["hot"] if hot else (v["lab_dark"] if dark else v["lab"])
        fn = num_label(ch, lc, 30 if k["shape"] == "circle" else 21) if numeric else service_label(kid, v, v["lab_dark"] if dark else v["lab"])
        items.append((kx + (.6 if pr else 0), ky + (.5 if pr else 0), ang, fn))
    out, diff, ao, shadow = shade(sc, np.maximum(mb, outer))
    out = labels_over(out, glyph_layer(items), diff, ao, shadow)
    DM = P2.dpad_marks(D, dict(arrow=v["arrow"]))
    if dirp or okp:
        m_ = soft(sdpad * S)
        off = (S * .9 * DIRS[dirp[0]][1], S * .9 * DIRS[dirp[0]][0]) if len(dirp) == 1 else (S * .6, S * .4)
        shf = np.dstack([nd_shift(DM[..., c], off, order=1) for c in range(4)]); DM = DM * (1 - m_[..., None]) + shf * m_[..., None]
    out = labels_over(out, DM, diff, ao, shadow)
    return finish(sc, out, vname, preset, overlay, emis)

def render(vname, preset="default", pressed=(), overlay=False):
    return (render_classic if vname == "F_classic" else render_qd)(vname, preset, pressed, overlay)

OUT = os.path.join(HERE, "..", "photo_v3")
def run(vname):
    d = os.path.join(OUT, vname); os.makedirs(d, exist_ok=True)
    dp_all = ["dpad_" + s_[0] for s_ in G.SECTORS] + ["dpad_ok"]
    _, presets_, _, _, oact = G.geo(G.THEMES[VARIANTS[vname]["base"]])
    for pn, keys in presets_.items():
        render(vname, pn).save(os.path.join(d, "%s_%s_idle.png" % (vname, pn)))
        render(vname, pn, dp_all + [k["id"] for k in keys]).save(os.path.join(d, "%s_%s_allpressed.png" % (vname, pn)))
    render(vname, "default", G.PRESSED_DEMO).save(os.path.join(d, "%s_default_pressed.png" % vname))
    render(vname, "default", overlay=True).save(os.path.join(d, "%s_overlay_open.png" % vname))
    render(vname, "default", dp_all + [k["id"] for k in oact], overlay=True).save(os.path.join(d, "%s_overlay_allpressed.png" % vname))
    hx, hy = 94 - 86, 130 - 86
    for s_ in G.SECTORS + [("ok",)]:
        render(vname, "default", ["dpad_" + s_[0]]).crop((hx, hy, hx + 172, hy + 172)).save(os.path.join(d, "%s_dpad_%s.png" % (vname, s_[0])))

if __name__ == "__main__":
    which = sys.argv[1] if len(sys.argv) > 1 else "all"
    for vn in (["F_classic", "G_qd"] if which == "all" else ["F_classic" if which == "classic" else "G_qd"]):
        if "--one" in sys.argv:
            d = os.path.join(OUT, vn); os.makedirs(d, exist_ok=True)
            render(vn, "full").save(os.path.join(d, "%s_full_idle.png" % vn))
        else: run(vn)
        print("ok", vn)
