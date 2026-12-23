# -*- coding: utf-8 -*-
"""Photoreal retro skins v2: button shapes as on the real phones.
Classic (N-Gage 2003): keypad fanned around the screen, every key a curved petal (annular sector), 5 and 7 with the
orange ring, "2abc"-style italic labels; slanted lozenge call/end/soft keys; silver dish d-pad with four concave
scoops and orange arrow ticks in a dark well and silver rim; dark dotted front plate inside a silver frame.
QD (2004): same fan, pill-shaped silver keys, dark smooth body, silver d-pad ring.
Hit zones, presets and the game window are the base (gen_skin.py / layout.json) unchanged.

    python gen_skin_photo2.py [classic|qd|all] [--one]
"""
import os, sys, re, copy, math
import numpy as np
from PIL import Image, ImageDraw, ImageFont
from scipy.ndimage import gaussian_filter, shift as nd_shift

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_skin as G
import gen_skin_photo as P1          # label/marks passes and helpers from v1
from gen_skin_photo import (W, H, S, WW, HH, X, Y, hexc, sd_circle, sd_rrect, sd_body, edge, soft, GX, GY, GW, GH, DIRS)

C0 = (320.0, 180.0)                  # screen centre
FAN = {1: (395.0, 180.0), -1: (245.0, 180.0)}   # tighter fan centres -> stronger curve, as on the 2003 phone
FONT_I = "C:/Windows/Fonts/seguisbi.ttf"
FONT_B = "C:/Windows/Fonts/segoeuib.ttf"
LETTERS = {"1": "", "2": "abc", "3": "def", "4": "ghi", "5": "jkl", "6": "mno", "7": "pqrs", "8": "tuv", "9": "wxyz",
           "0": "", "*": "+", "#": ""}

VARIANTS = {
    "F_classic": dict(
        base="A_classic", style="petal", rad=4.0,
        frame="#C3C7CE", frame_metal=.7, plate="#3B4048", plate_dots=True,
        housing="#C9CDD3", well="#1E2126", pad="#CDD1D7", pad_metal=.75,
        cap="#C7CBD1", cap_metal=.65, cap_ks=.55, cap_sh=60,
        lab="#30343B", hot="#E4641C", arrow="#E0581C", end="#D8231E", call="#22A048",
        nokia="#BFC4CB", mark_mode="print_plate"),
    "G_qd": dict(
        base="B_qd", style="pill", rad=0.0,
        frame="#3A3E45", frame_metal=.35, plate="#23262B", plate_dots=False,
        housing="#9AA0A8", well="#15171A", pad="#AEB3BA", pad_metal=.8,
        cap="#A3A8B0", cap_metal=.6, cap_ks=.5, cap_sh=55,
        lab="#25282E", hot="#25282E", arrow="#2A2D33", end="#D8231E", call="#22A048",
        nokia="#C9CDD3", mark_mode="print_plate"),
}

# ---------------------------------------------------------------- shapes
def wrap(a): return (a + np.pi) % (2 * np.pi) - np.pi

def sd_sector(r0, r1, ac, ha, rad, C=C0):
    dx, dy = X - C[0], Y - C[1]
    r = np.hypot(dx, dy); th = np.arctan2(dy, dx)
    rm, hr = (r0 + r1) / 2, (r1 - r0) / 2
    qr = np.abs(r - rm) - (hr - rad)
    qa = (np.abs(wrap(th - ac)) - ha) * r + rad
    return np.hypot(np.maximum(qr, 0), np.maximum(qa, 0)) + np.minimum(np.maximum(qr, qa), 0) - rad

def sd_lozenge(cx, cy, w, h, ang, shear, rad):
    """rounded parallelogram, rotated by ang (rad), sheared along its length"""
    c, s = math.cos(ang), math.sin(ang)
    u = (X - cx) * c + (Y - cy) * s; v = -(X - cx) * s + (Y - cy) * c
    u = u - shear * v
    qx = np.abs(u) - (w / 2 - rad); qy = np.abs(v) - (h / 2 - rad)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - rad

def key_shape(k, v):
    """-> (sd, centre, label angle deg, extents for the pillow)"""
    if k["shape"] == "circle":
        cx, cy, r = k["cx"], k["cy"], k["r"]
        w = h = 2 * r * .96
    else:
        cx, cy, w, h = k["x"] + k["w"] / 2, k["y"] + k["h"] / 2, k["w"], k["h"]
    kid = k["id"]
    side = 1 if cx > C0[0] else -1
    C = FAN[side] if k["shape"] != "circle" else C0          # big round-zone keys: gentle fan, no kite shapes
    R = math.hypot(cx - C[0], cy - C[1]); th = math.atan2(cy - C[1], cx - C[0])
    th0 = math.atan2(cy - C0[1], cx - C0[0])
    # slanted service keys (call/end/123/soft) are lozenges tilted along the fan
    if kid in ("key_end", "key_call", "key_123", "key_softleft", "key_softright"):
        tilt = th0 if side > 0 else th0 - math.pi
        tilt *= .5
        sd = sd_lozenge(cx, cy, w * .98, h * .80, tilt, -.28 * side * (1 if cy < C0[1] else -1), h * .38 if v["style"] == "pill" else 9)
        return sd, (cx, cy), math.degrees(tilt), (w / 2, h * .4)
    # everything else is a petal of the fan
    rad = min(w, h) * .45 if v["style"] == "pill" else v["rad"] + (6 if k["shape"] == "circle" else 0)
    hr = w * (.47 if k["shape"] != "circle" else .5); ha = (h * (.45 if k["shape"] != "circle" else .5)) / R
    sd = sd_sector(R - hr, R + hr, th, ha, rad, C)
    ang = math.degrees(th if side > 0 else th - math.pi)
    return sd, (cx, cy), ang, (hr, ha * R)

# ---------------------------------------------------------------- labels drawn by us (keys + d-pad)
def handset(dr, cx, cy, s, col, down):
    w = 1.0 * s
    box = (cx - w, cy - w * .55, cx + w, cy + w * 1.25) if not down else (cx - w, cy - w * .25, cx + w, cy + w * 1.55)
    dr.arc(box, 200 if not down else 205, 340 if not down else 335, fill=col, width=max(3, int(s * .55)))

def key_labels(keys, v, pressed):
    img = Image.new("RGBA", (WW, HH), (0, 0, 0, 0))
    for k in keys:
        _, (cx, cy), ang, (ex, ey) = key_shape(k, v)
        ch = k.get("ngage"); kid = k["id"]
        lay = Image.new("RGBA", (int(ex * 4 * S) + 8, int(ey * 4 * S) + 8), (0, 0, 0, 0))
        d = ImageDraw.Draw(lay); lw, lh = lay.size; mx, my = lw / 2, lh / 2
        big = k["shape"] == "circle"
        hot = ch in ("5", "7") and v["style"] == "petal"
        col = v["hot"] if hot else v["lab"]
        if kid == "key_end": handset(d, mx, my - 3 * S, 12 * S, v["end"], True)
        elif kid == "key_call": handset(d, mx, my - 3 * S, 12 * S, v["call"], False)
        elif kid == "key_123":
            f = ImageFont.truetype(FONT_B, int(13 * S)); d.text((mx, my), "123", font=f, fill=v["lab"], anchor="mm")
        elif kid in ("key_softleft", "key_softright"):
            d.rounded_rectangle((mx - 9 * S, my - 1.6 * S, mx + 9 * S, my + 1.6 * S), int(1.6 * S), fill=v["lab"])
        elif kid == "key_menu":
            for ix in (-1, 1):
                for iy in (-1, 1): d.rectangle((mx + ix * 4 * S - 2 * S, my + iy * 4 * S - 2 * S, mx + ix * 4 * S + 2 * S, my + iy * 4 * S + 2 * S), fill=v["lab"])
        elif kid == "key_edit":
            d.line((mx - 7 * S, my + 7 * S, mx + 6 * S, my - 6 * S), fill=v["lab"], width=int(3.2 * S))
            d.polygon([(mx - 9 * S, my + 9 * S), (mx - 8 * S, my + 4 * S), (mx - 4 * S, my + 8 * S)], fill=v["lab"])
        elif kid == "key_clear":
            f = ImageFont.truetype(FONT_B, int(18 * S)); d.text((mx, my), "C", font=f, fill=v["lab"], anchor="mm")
        elif ch:
            fs = (34 if big else 23) * S if k.get("style") != "mid" else 27 * S
            f = ImageFont.truetype(FONT_I, int(fs)); fl = ImageFont.truetype(FONT_I, int(fs * .48))
            let = LETTERS.get(ch, "")
            tw = d.textlength(ch, font=f) + (d.textlength(let, font=fl) + 1 * S if let else 0)
            x0 = mx - tw / 2
            d.text((x0, my), ch, font=f, fill=col, anchor="lm")
            if let: d.text((x0 + d.textlength(ch, font=f) + 1 * S, my + fs * .12), let, font=fl, fill=col, anchor="lm")
            if hot:     # the orange ring around 5 / 7
                rw, rh = tw / 2 + 7 * S, fs * .62
                d.ellipse((mx - rw, my - rh, mx + rw, my + rh), outline=v["hot"], width=int(2.2 * S))
        rot = lay.rotate(-ang, resample=Image.BICUBIC, expand=True)
        img.alpha_composite(rot, (int(cx * S - rot.width / 2), int(cy * S - rot.height / 2)))
    return np.asarray(img, np.float32) / 255

def dpad_marks(D, v):
    img = Image.new("RGBA", (WW, HH), (0, 0, 0, 0)); d = ImageDraw.Draw(img)
    cx, cy = D["cx"] * S, D["cy"] * S; r = (D["r_pad"] - 5) * S
    for a in (0, 90, 180, 270):
        t = math.radians(a); ux, uy = math.cos(t), -math.sin(t); px, py = -uy, ux
        tip = (cx + ux * r, cy + uy * r); b = (cx + ux * (r - 9 * S), cy + uy * (r - 9 * S))
        d.polygon([tip, (b[0] + px * 6 * S, b[1] + py * 6 * S), (b[0] - px * 6 * S, b[1] - py * 6 * S)], fill=v["arrow"])
    return np.asarray(img, np.float32) / 255

# ---------------------------------------------------------------- strips / screen / wordmarks via the base SVG (v1 passes)
_strip_cache = {}
def strip_layers(vname, preset, overlay):
    key = (vname, preset, overlay)
    if key not in _strip_cache:
        v = VARIANTS[vname]
        P1.VARIANTS[vname + "_v2"] = dict(base=v["base"], lab="transparent", emph_lab="transparent", arrow="transparent")
        _strip_cache[key] = P1.label_layers(vname + "_v2", preset, overlay)
    return _strip_cache[key]

# ---------------------------------------------------------------- render
def render(vname, preset="default", pressed=(), overlay=False):
    v = VARIANTS[vname]
    D, presets_, keypad_, prect, oact = G.geo(G.THEMES[v["base"]])
    pressed = set(pressed) | ({"key_123"} if overlay else set())
    keys = list(oact) if overlay else list(presets_[preset])
    hmap = np.zeros((HH, WW), np.float32); alb = np.zeros((HH, WW, 3), np.float32)
    metal = np.zeros((HH, WW), np.float32); ks = np.zeros((HH, WW), np.float32); sh = np.full((HH, WW), 20, np.float32)
    def put(mask, h, col, m=0., k=.3, s=20.):
        nonlocal hmap
        hmap = np.where(mask > 0, h, hmap)
        a = mask[..., None]; alb[:] = alb * (1 - a) + hexc(col) * a
        metal[:] = metal * (1 - mask) + m * mask; ks[:] = ks * (1 - mask) + k * mask; sh[:] = sh * (1 - mask) + s * mask
    rng = np.random.default_rng(7)
    grain = gaussian_filter(rng.standard_normal((HH, WW)).astype(np.float32), .9)

    # silver / dark frame (the taco) and the inner front plate
    sdb = sd_body(); mb = soft(sdb * S)
    put(mb, 5.0 * edge(sdb, 10) + .04 * grain, v["frame"], v["frame_metal"], .45, 30)
    sdpl = sdb + 9
    hp_ = 4.4 + .5 * edge(sdpl, 3)
    if v["plate_dots"]:     # the dotted texture of the 2003 front plate
        dots = (np.sin(X * 2 * np.pi / 3.2) * np.sin(Y * 2 * np.pi / 3.2)) ** 2
        hp_ = hp_ + .16 * dots
    put(soft(sdpl * S), hp_ + .03 * grain, v["plate"], .15, .30, 22)
    if v["plate_dots"]:
        alb[:] = alb * (1 - .22 * (dots * soft(sdpl * S))[..., None])

    # screen bezel
    sdz = sd_rrect(181, 5, 278, 350, 9)
    put(soft(sdz * S), 5.6 + 1.2 * edge(sdz, 2.5), "#0A0B0D", 0, .9, 220)
    emis = soft(sdz * S); mg = soft(sd_rrect(GX, GY, GW, GH, 1) * S)

    if overlay or preset == "full":         # keypad sits on the plate; overlay gets its own darker tray
        px, py, pw, ph = prect
        if overlay:
            sdp = sd_rrect(px, py, pw, ph, 12)
            put(soft(sdp * S), 4.9 + .8 * edge(sdp, 2.5), v["plate"], .15, .3, 22)

    # d-pad: silver housing, dark well, silver dish with four scoops, centre dimple
    cx, cy = D["cx"], D["cy"]
    sdh = sd_circle(cx, cy, D["r_draw"] + 12)
    put(soft(sdh * S), 4.8 + 1.8 * edge(sdh, 5) + .03 * grain, v["housing"], v["frame_metal"], .5, 35)
    sdw = sd_circle(cx, cy, D["r_draw"] + 1)
    put(soft(sdw * S), 3.6 + .3 * edge(sdw, 1.2), v["well"], .1, .3, 25)
    rp = D["r_pad"] + 6
    sdpad = sd_circle(cx, cy, rp)
    dirp = [s_[0] for s_ in G.SECTORS if "dpad_" + s_[0] in pressed]
    okp = "dpad_ok" in pressed
    rr = np.hypot(X - cx, Y - cy)
    dish = 5.6 + 2.0 * edge(sdpad, 6) + .9 * (1 - np.clip(rr / rp, 0, 1) ** 2)
    for a in (0, 90, 180, 270):             # thumb scoops on the four directions -> X-shaped ridges between them
        t = math.radians(a); sx, sy = cx + math.cos(t) * rp * .55, cy - math.sin(t) * rp * .55
        dish = dish - 5.0 * np.exp(-(((X - sx) ** 2 + (Y - sy) ** 2) / (2 * (rp * .22) ** 2)))
    dish = dish - (1.0 if okp else .55) * np.exp(-((rr / 7.5) ** 2))       # centre dimple = select
    tilt = np.zeros_like(X); dd = None
    if len(dirp) == 1:
        dx, dy = DIRS[dirp[0]]
        dd = np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, -1, 1)
        tilt = -3.0 * dd - .6
    elif len(dirp) > 1: tilt = np.full_like(X, -1.4)
    if okp: tilt = tilt - .5
    put(soft(sdpad * S), dish + tilt + .02 * np.sin(rr * 9.0), v["pad"], v["pad_metal"], .6, 50)
    if dd is not None:
        m_ = soft(sdpad * S)
        alb[:] = alb * (1 - .30 * (np.clip(dd, 0, 1) ** 1.3 * m_))[..., None] + (.10 * np.clip(-dd, 0, 1) ** 1.5 * m_)[..., None]
        gap = soft(sd_circle(cx, cy, rp + 2.0) * S) - m_
        alb[:] = alb * (1 - .75 * gap * np.clip(dd, 0, 1))[..., None]
    elif dirp or okp:
        alb[:] = alb * (1 - .14 * soft(sdpad * S))[..., None]

    # keys
    pressed_masks = []
    for k in keys:
        kid = k["id"]; pr = kid in pressed
        sdk, (kcx, kcy), ang, (ex, ey) = key_shape(k, v)
        sdr = sdk - 2.2                                          # dark slot around each key
        hmap = np.where(sdr < 0, np.minimum(hmap, 4.2 - .5 * edge(sdr, 1.0)), hmap)
        a = soft(sdr * S)[..., None]; alb[:] = alb * (1 - a * .55) + hexc("#111317") * a * .55
        t_ = math.radians(ang); c_, s_ = math.cos(t_), math.sin(t_)
        u = ((X - kcx) * c_ + (Y - kcy) * s_) / max(ex, 1); w_ = (-(X - kcx) * s_ + (Y - kcy) * c_) / max(ey, 1)
        pil = 1 - np.clip(u * u + w_ * w_, 0, 1)
        b = 5.0
        if pr: hk = b - .3 + .8 * edge(sdk, 3.0) + .25 * pil
        else: hk = b + .3 + 3.0 * edge(sdk, 3.0) + .8 * pil
        mk = soft(sdk * S)
        put(mk, hk, v["cap"], v["cap_metal"], v["cap_ks"], v["cap_sh"])
        if pr: alb[:] = alb * (1 - .2 * mk[..., None]); pressed_masks.append(mk)

    # ---------------- shading (same model as v1)
    gy_, gx_ = np.gradient(hmap)          # same normal strength as v1
    n = np.dstack([-gx_ * 1.6, -gy_ * 1.6, np.ones_like(hmap)]); n /= np.linalg.norm(n, axis=2, keepdims=True)
    L = np.array([-.42, -.62, .66], np.float32); L /= np.linalg.norm(L)
    Hh = L + np.array([0, 0, 1], np.float32); Hh /= np.linalg.norm(Hh)
    diff = np.clip(n @ L, 0, 1); spec = np.clip(n @ Hh, 0, 1) ** sh * ks
    env = np.clip(.62 - .55 * n[..., 1] - .15 * n[..., 0], 0, 1.2) + .18 * np.exp(-((n[..., 1] + .25) / .12) ** 2)
    ao = np.clip(1 - np.maximum(gaussian_filter(hmap, 5 * S) - hmap, 0) * .22, .5, 1)
    ao *= np.clip(1 - np.maximum(gaussian_filter(hmap, 1.5 * S) - hmap, 0) * .35, .55, 1)
    l2 = np.array([L[0], L[1]]); l2 /= np.linalg.norm(l2); tanel = L[2] / np.hypot(L[0], L[1])
    occ = np.zeros_like(hmap)
    for s in np.arange(.6, 9.0, .6):
        dxp, dyp = int(round(l2[0] * s * S)), int(round(l2[1] * s * S))
        hs = np.roll(np.roll(hmap, -dyp, 0), -dxp, 1)
        occ = np.maximum(occ, np.clip((hs - s * tanel - hmap - .05) * 1.2, 0, 1))
    shadow = 1 - .55 * gaussian_filter(occ, 1.2 * S)
    m = metal[..., None]
    lit = alb * (.30 + .78 * diff[..., None]) * ao[..., None] * shadow[..., None]
    lit = lit * (1 - m * .55) + alb * env[..., None] * m * .75 * shadow[..., None] * ao[..., None]
    lit = lit + (spec * shadow)[..., None] * (1 - m * .3 + alb * m * .3)
    # brushed micro texture on metal parts
    br = gaussian_filter(rng.standard_normal((HH, WW)).astype(np.float32), (.4, 3.0))
    lit = lit * (1 + .035 * br[..., None] * m)
    out = lit * mb[..., None]
    out = np.where(emis[..., None] > 0, lit, out)

    # ---------------- printed / engraved labels on keys and d-pad
    KL = key_labels(keys, v, pressed)
    for pm in pressed_masks:
        shf = np.dstack([nd_shift(KL[..., c], (S * .7, S * .5), order=1) for c in range(4)])
        KL = KL * (1 - pm[..., None]) + shf * pm[..., None]
    DM = dpad_marks(D, v)
    if dirp or okp:
        m_ = soft(sdpad * S)
        off = (S * .9 * DIRS[dirp[0]][1], S * .9 * DIRS[dirp[0]][0]) if len(dirp) == 1 else (S * .6, S * .4)
        shf = np.dstack([nd_shift(DM[..., c], off, order=1) for c in range(4)]); DM = DM * (1 - m_[..., None]) + shf * m_[..., None]
    shade = (np.clip(.5 + .65 * diff, .55, 1.15) * ao * shadow)[..., None]
    for LAY in (KL, DM):
        la = LAY[..., 3:4]
        out = out * (1 - la) + LAY[..., :3] * shade * la
        # engraving: thin dark lip under each glyph edge
        lip = np.clip(nd_shift(LAY[..., 3], (-S * .5, -S * .5), order=1) - LAY[..., 3], 0, 1)[..., None]
        out = out * (1 - .25 * lip)

    # ---------------- strips, screen placeholder, NOKIA / N-GAGE (the base glyphs)
    lab = strip_layers(vname, preset, overlay)
    L1 = lab["labels"]
    out = out * (1 - L1[..., 3:4]) + L1[..., :3] * L1[..., 3:4]
    Mk = lab["marks"][..., 3]
    mcol = hexc(v["nokia"])
    sh2 = nd_shift(Mk, (S * .5, S * .5), order=1)
    out = out * (1 - .45 * (sh2 * (1 - emis))[..., None])
    out = out * (1 - Mk[..., None] * .92) + mcol * (.75 + .3 * diff[..., None]) * Mk[..., None] * .92
    img = np.clip(out, 0, 1)
    return Image.fromarray((img * 255).astype(np.uint8)).resize((W, H), Image.LANCZOS)

OUT = os.path.join(HERE, "..", "photo_v2")
def run(vname, one=False):
    d = os.path.join(OUT, vname); os.makedirs(d, exist_ok=True)
    if one:
        render(vname, "default").save(os.path.join(d, "%s_default_idle.png" % vname))
        render(vname, "full").save(os.path.join(d, "%s_full_idle.png" % vname))
        render(vname, "default", G.PRESSED_DEMO).save(os.path.join(d, "%s_default_pressed.png" % vname)); return
    dp_all = ["dpad_" + s[0] for s in G.SECTORS] + ["dpad_ok"]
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
    one = "--one" in sys.argv
    for vn in (["F_classic", "G_qd"] if which == "all" else ["F_classic" if which == "classic" else "G_qd"]):
        run(vn, one); print("ok", vn)
