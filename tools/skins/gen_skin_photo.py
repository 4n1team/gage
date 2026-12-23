# -*- coding: utf-8 -*-
"""Photoreal retro skins for GΔGE: Classic (2003) and QD (2004).
Geometry, presets and hit zones come from the base gen_skin.py unchanged (layout.json compatible).
Rendering: height field at 3x -> normals -> diffuse + Blinn spec + env sheen + AO + ray-marched cast shadows,
micro grain; labels, strip text and wordmarks are the base own SVG glyphs rasterised as separate passes.
Pressed keys sink: cap lowers (shorter shadow), highlight moves, slight darkening; d-pad tilts toward the pressed side.

    python gen_skin_photo.py [classic|qd|all] [--one]
"""
import os, sys, re, json, copy
import numpy as np
from PIL import Image
from scipy.ndimage import gaussian_filter, shift as nd_shift

HERE = os.path.dirname(os.path.abspath(__file__))
sys.path.insert(0, HERE)
import gen_skin as G

W, H, S = 640, 360, 3
WW, HH = W * S, H * S
yy, xx = np.mgrid[0:HH, 0:WW].astype(np.float32)
X = (xx + .5) / S; Y = (yy + .5) / S          # coordinates in 640x360 units

def hexc(h): h = h.lstrip('#'); return np.array([int(h[i:i + 2], 16) for i in (0, 2, 4)], np.float32) / 255

# ---------------------------------------------------------------- signed distances (640 units)
def sd_circle(cx, cy, r): return np.hypot(X - cx, Y - cy) - r
def sd_rrect(x, y, w, h, r):
    qx = np.abs(X - (x + w / 2)) - (w / 2 - r); qy = np.abs(Y - (y + h / 2)) - (h / 2 - r)
    return np.hypot(np.maximum(qx, 0), np.maximum(qy, 0)) + np.minimum(np.maximum(qx, qy), 0) - r
def sd_body():
    t = (X + 6) / 652.0; c = 112 * t * (1 - t)
    return np.maximum((30 - c) - Y, Y - (330 + c))
def edge(sd, w):        # rounded bevel profile 0 at the edge -> 1 inside after w
    u = np.clip(-sd / w, 0, 1); return np.sqrt(1 - (1 - u) ** 2)
def soft(sd, w=.6):     # anti-aliased coverage
    return np.clip(.5 - sd / (2 * w), 0, 1)

# ---------------------------------------------------------------- variants
VARIANTS = {
    "F_classic": dict(
        title="Classic 2003 (photo)", base="A_classic", qd=False,
        body="#BCC1C8", body_metal=.55, body_ks=.35, body_sh=26, grain=.05,
        well="#AEB3BB", panel="#33363C",
        disc="#3A3E46", pad="#C9CDD3", pad_metal=.6, ok="#4A4F58",
        cap="#DCDFE3", cap_metal=.25, emph="#DCDFE3", cap_ks=.5, cap_sh=55,
        lab="#23262D", emph_lab="#1C1F25", arrow="#3A3E46",
        bezel="#0A0B0D", mark_mode="deboss", mark_col="#8A9099", nokia="#D9DCE0"),
    "G_qd": dict(
        title="QD 2004 (photo)", base="B_qd", qd=True,
        body="#2C2F35", body_metal=.12, body_ks=.18, body_sh=14, grain=.07,
        well="#24272C", panel="#17191C",
        disc="#1E2025", pad="#8E949D", pad_metal=.75, ok="#3C4048",
        cap="#4A4F58", cap_metal=.3, emph="#4A4F58", cap_ks=.45, cap_sh=50,
        lab="#F0F1F3", emph_lab="#F0F1F3", arrow="#F0F1F3",
        bezel="#0A0B0D", mark_mode="print", mark_col="#B9BEC5", nokia="#D9DCE0"),
}

# ---------------------------------------------------------------- label passes via the base SVG
T = "transparent"
def theme_for(v, which):
    t = copy.deepcopy(G.THEMES[v["base"]]) if v["base"] in G.THEMES else None
    for k in ("bg", "body", "well", "hi", "lo", "bezel", "bezel_st", "key", "key_st", "key_p", "emph", "emph_st", "emph_p",
              "ring", "disc", "ok", "ok_st", "wedge_p", "ok_p", "big_st", "panel", "panel_st"):
        t[k] = T
    if which == "labels":
        t.update(lab=v["lab"], emph_lab=v["emph_lab"], arrow=v["arrow"], nokia=T, mark=T, mark_edge=T)
        if t.get("qd"): t["qd"] = T
    else:   # marks
        for k in ("lab", "emph_lab", "arrow", "strip", "corner"): t[k] = T
        t.update(nokia="#FFFFFF", mark="#FFFFFF", mark_edge=T)
        if t.get("qd"): t["qd"] = "#FFFFFF"
    return t

_label_cache = {}
def label_layers(vname, preset, overlay):
    key = (vname, preset, overlay)
    if key in _label_cache: return _label_cache[key]
    v = VARIANTS[vname]; out = {}
    from playwright.sync_api import sync_playwright
    keep_th = {n: copy.deepcopy(t) for n, t in G.THEMES.items()}
    old_violet = G.VIOLET
    with sync_playwright() as p:
        br = p.chromium.launch(channel="chrome")
        pg = br.new_page(viewport=dict(width=W, height=H), device_scale_factor=S)
        for which in ("labels", "marks"):
            G.THEMES["_tmp"] = theme_for(v, which); G.VIOLET = T
            svg = G.build_svg("_tmp", preset, overlay=overlay)
            svg = re.sub(r'<ellipse[^>]*opacity="0\.10"/>', '', svg)
            if overlay:   # compact preset's own key labels sit under the keypad panel
                svg = re.sub(r'<g id="%s-label-key_[a-z0-9]+">.*?</g>' % re.escape(preset), '', svg, flags=re.S)
            if which == "marks":
                svg = re.sub(r'<g id="screen-placeholder">.*?</g>', '', svg, flags=re.S)
                svg = re.sub(r'<g id="strips">.*?</g>\s*</g>', '</g>', svg, flags=re.S) if False else svg
            pg.set_content('<html><body style="margin:0;background:transparent">%s</body></html>' % svg)
            path = os.path.join(HERE, "_tmp_%s.png" % which)
            pg.screenshot(path=path, clip=dict(x=0, y=0, width=W, height=H), omit_background=True)
            out[which] = np.asarray(Image.open(path).convert("RGBA"), np.float32) / 255
            os.remove(path)
        br.close()
    G.THEMES.clear(); G.THEMES.update(keep_th); G.VIOLET = old_violet
    _label_cache[key] = out
    return out

# ---------------------------------------------------------------- scene
GX, GY, GW, GH = 188, 24, 264, 312
DIRS = {"right": (1, 0), "upright": (.707, -.707), "up": (0, -1), "upleft": (-.707, -.707),
        "left": (-1, 0), "downleft": (-.707, .707), "down": (0, 1), "downright": (.707, .707)}

def render(vname, preset="default", pressed=(), overlay=False):
    v = VARIANTS[vname]
    D, presets_, keypad_, prect, oact = G.geo(G.THEMES[v["base"]])
    pressed = set(pressed) | ({"key_123"} if overlay else set())
    keys = list(oact) if overlay else list(presets_[preset])
    if preset == "full" and not overlay: keys = list(presets_["full"])
    hmap = np.zeros((HH, WW), np.float32)
    alb = np.zeros((HH, WW, 3), np.float32)
    metal = np.zeros((HH, WW), np.float32); ks = np.zeros((HH, WW), np.float32); sh = np.full((HH, WW), 20, np.float32)
    emis = np.zeros((HH, WW), np.float32)       # 1 = screen/glass area shown as is (labels on top)
    def put(mask, h, col, m=0., k=.3, s=20., grain=0.):
        nonlocal hmap
        hmap = np.where(mask > 0, h, hmap)
        a = mask[..., None]
        alb[:] = alb * (1 - a) + hexc(col) * a
        metal[:] = metal * (1 - mask) + m * mask; ks[:] = ks * (1 - mask) + k * mask; sh[:] = sh * (1 - mask) + s * mask

    rng = np.random.default_rng(7)
    grain_n = gaussian_filter(rng.standard_normal((HH, WW)).astype(np.float32), .9)
    # body
    sdb = sd_body(); mb = soft(sdb * S)
    hb = 5.0 * edge(sdb, 10) + v["grain"] * grain_n
    hmap = hb * mb; alb[:] = hexc(v["body"]) * mb[..., None]
    metal[:] = v["body_metal"] * mb; ks[:] = v["body_ks"] * mb; sh[:] = v["body_sh"]
    # wells: d-pad and right panel, shallow recess with soft lip
    cx, cy = D["cx"], D["cy"]
    for sdw in (sd_circle(cx, cy, 80), sd_rrect(456, 30, 180, 296, 16)):
        dep = 1.3 * edge(sdw, 3.0) * mb
        hmap = hmap - dep
        a = (soft(sdw * S) * mb)[..., None]; alb[:] = alb * (1 - a) + hexc(v["well"]) * a
    if preset == "full" and not overlay:
        sdl = sd_rrect(8, 216, 172, 52, 14); hmap = hmap - 1.0 * edge(sdl, 3) * mb
        a = soft(sdl * S)[..., None]; alb[:] = alb * (1 - a) + hexc(v["well"]) * a
    # bezel: black glass, raised; screen under it
    sdz = sd_rrect(181, 5, 278, 350, 9)
    put(soft(sdz * S), 5.6 + 1.2 * edge(sdz, 2.5), v["bezel"], 0, .9, 220)
    sdg = sd_rrect(GX, GY, GW, GH, 1); mg = soft(sdg * S)
    emis = np.maximum(emis, soft(sdz * S))
    # panel for keypad (overlay / full)
    if overlay or preset == "full":
        px, py, pw, ph = prect
        sdp = sd_rrect(px, py, pw, ph, 10)
        put(soft(sdp * S), 5.0 + 1.6 * edge(sdp, 2.5) + .03 * grain_n, v["panel"], .1, .25, 18)
    base_of = lambda x0: 6.6 if (overlay or preset == "full") and x0 >= 450 else 5.0

    # d-pad: dark disc, silver pad (tilts), ok
    dsk = sd_circle(cx, cy, D["r_draw"])
    put(soft(dsk * S), 4.6 + 1.6 * edge(dsk, 2.0), v["disc"], .1, .35, 30)
    rr = np.hypot(X - cx, Y - cy)
    rp = D["r_pad"] + 4
    sdp = sd_circle(cx, cy, rp)
    dirp = [s[0] for s in G.SECTORS if "dpad_" + s[0] in pressed]
    tilt = np.zeros_like(X)
    if len(dirp) == 1:
        dx, dy = DIRS[dirp[0]]
        tilt = -3.2 * np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, -1, 1) - .6
    elif len(dirp) > 1:
        tilt = np.full_like(X, -1.6)
    pillow = .9 * (1 - np.clip(rr / rp, 0, 1) ** 2)
    hp = 6.2 + 2.0 * edge(sdp, 5.0) + pillow + tilt
    put(soft(sdp * S), hp, v["pad"], v["pad_metal"], .55, 45)
    if len(dirp) == 1:      # tilted pad: pressed side dips into shade, far side catches light
        dd = np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, -1, 1) * soft(sdp * S)
        alb[:] = alb * (1 - .30 * np.clip(dd, 0, 1) ** 1.3)[..., None] + .10 * np.clip(-dd, 0, 1)[..., None] ** 1.5
        gap = soft((sd_circle(cx, cy, rp + 2.5)) * S) - soft(sdp * S)
        alb[:] = alb * (1 - .7 * (gap * np.clip(((X - cx) * dx + (Y - cy) * dy) / rp, 0, 1)))[..., None]
    elif len(dirp) > 1:
        alb[:] = alb * (1 - .16 * soft(sdp * S))[..., None]
    # concentric brushed rings on the pad (fine height ripple)
    hmap = hmap + soft(sdp * S) * .025 * np.sin(rr * 9.0)
    # ok
    sdg2 = sd_circle(cx, cy, D["r_ok"] + 3)
    hmap = np.where(sdg2 < 0, hmap - .9 * edge(sdg2, 1.5), hmap)
    sdo = sd_circle(cx, cy, D["r_ok"] - .5)
    okp = "dpad_ok" in pressed
    ho = (5.6 if okp else 6.4) + (1.0 if okp else 2.4) * edge(sdo, 3.5) + (.4 if okp else .8) * (1 - np.clip(np.hypot(X - cx, Y - cy) / D["r_ok"], 0, 1) ** 2) + (tilt * .4 if dirp else 0)
    put(soft(sdo * S), ho, v["ok"], .2, .5, 60)
    if okp: alb[:] = alb * (1 - .2 * soft(sdo * S)[..., None])

    # keys
    pressed_masks = []
    for k in keys:
        kid = k["id"]; pr = kid in pressed
        if k["shape"] == "circle":
            sdk = sd_circle(k["cx"], k["cy"], k["r"]); span = k["r"]; x0 = k["cx"] - k["r"]
            cxk, cyk = k["cx"], k["cy"]
        else:
            rad = 10 if k["h"] >= 38 else 8
            sdk = sd_rrect(k["x"], k["y"], k["w"], k["h"], rad); span = min(k["w"], k["h"]) / 2; x0 = k["x"]
            cxk, cyk = k["x"] + k["w"] / 2, k["y"] + k["h"] / 2
        b = base_of(x0)
        # recess ring around the cap
        sdr = sdk - 2.6
        hmap = np.where(sdr < 0, hmap - .7 * edge(sdr, 1.2), hmap)
        col = v["emph"] if (k.get("style") in ("big",) or k.get("ngage") in ("5", "7")) else v["cap"]
        if kid in ("key_end", "key_call"): col = v["cap"]
        if k["shape"] == "circle": ex, ey = span, span
        else: ex, ey = k["w"] / 2, k["h"] / 2
        pil = (1 - np.clip(np.hypot((X - cxk) / ex, (Y - cyk) / ey), 0, 1) ** 2)
        if pr: hk = b - .2 + .8 * edge(sdk, 3.0) + .25 * pil
        else: hk = b + .3 + 3.0 * edge(sdk, 3.0) + .75 * pil
        mk = soft(sdk * S)
        put(mk, hk, col, v["cap_metal"], v["cap_ks"], v["cap_sh"])
        if pr:
            alb[:] = alb * (1 - .2 * mk[..., None]); pressed_masks.append(mk)

    # ---------------- shading
    gy_, gx_ = np.gradient(hmap * S, 1.0)     # height in 640px units -> per-supersample slope
    gx_ /= S; gy_ /= S
    n = np.dstack([-gx_ * 1.6, -gy_ * 1.6, np.ones_like(hmap)]); n /= np.linalg.norm(n, axis=2, keepdims=True)
    L = np.array([-.42, -.62, .66], np.float32); L /= np.linalg.norm(L)
    Hh = L + np.array([0, 0, 1], np.float32); Hh /= np.linalg.norm(Hh)
    diff = np.clip(n @ L, 0, 1)
    spec = np.clip(n @ Hh, 0, 1) ** sh * ks
    env = np.clip(.62 - .55 * n[..., 1] - .15 * n[..., 0], 0, 1.2)            # sky above, floor below
    env = env + .18 * np.exp(-((n[..., 1] + .25) / .12) ** 2)                 # soft studio strip
    # ambient occlusion
    ao = np.clip(1 - np.maximum(gaussian_filter(hmap, 5 * S) - hmap, 0) * .22, .5, 1)
    ao *= np.clip(1 - np.maximum(gaussian_filter(hmap, 1.5 * S) - hmap, 0) * .35, .55, 1)
    # cast shadows: march toward the light
    l2 = np.array([L[0], L[1]]); l2 /= np.linalg.norm(l2); tanel = L[2] / np.hypot(L[0], L[1])
    occ = np.zeros_like(hmap)
    for s in np.arange(.6, 9.0, .6):
        dxp, dyp = int(round(l2[0] * s * S)), int(round(l2[1] * s * S))
        hs = np.roll(np.roll(hmap, -dyp, 0), -dxp, 1)
        occ = np.maximum(occ, np.clip((hs - s * tanel * 1.0 - hmap - .05) * 1.2, 0, 1))
    shadow = 1 - .55 * gaussian_filter(occ, 1.2 * S)
    a = alb; m = metal[..., None]
    lit = a * (.30 + .78 * diff[..., None]) * ao[..., None] * shadow[..., None]
    lit = lit * (1 - m * .55) + a * env[..., None] * m * .75 * shadow[..., None] * ao[..., None]
    lit = lit + (spec * shadow)[..., None] * (np.array([1, 1, 1]) * (1 - m * .3) + a * m * .3)
    # micro albedo grain on body
    lit = lit * (1 + .025 * gaussian_filter(rng.standard_normal((HH, WW)).astype(np.float32), .6)[..., None] * mb[..., None])
    out = lit * mb[..., None] + 0 * (1 - mb[..., None])
    out = np.where(emis[..., None] > 0, lit, out)

    # ---------------- labels / marks
    lab = label_layers(vname, preset, overlay)
    L1 = lab["labels"].copy()
    if overlay:     # the panel hides the compact preset's keys: drop their labels, keep only the keypad's
        px, py, pw, ph = prect
        inside = soft(sd_rrect(px, py, pw, ph, 10) * S)
        keep = np.zeros_like(inside)
        for kk in keypad_: keep = np.maximum(keep, soft(sd_rrect(kk["x"] - 1, kk["y"] - 1, kk["w"] + 2, kk["h"] + 2, 9) * S))
        L1[..., 3] *= 1 - inside * (1 - keep)
    for pm in pressed_masks:                    # labels sink with the cap
        sh1 = np.dstack([nd_shift(L1[..., c], (S * .7, S * .5), order=1) for c in range(4)])
        L1 = L1 * (1 - pm[..., None]) + sh1 * pm[..., None]
    if dirp or okp:
        dmask = soft(sd_circle(cx, cy, rp) * S)
        if len(dirp) == 1:
            dx, dy = DIRS[dirp[0]]; off = (S * .9 * dy, S * .9 * dx)
        else: off = (S * .6, S * .4)
        sh1 = np.dstack([nd_shift(L1[..., c], off, order=1) for c in range(4)])
        L1 = L1 * (1 - dmask[..., None]) + sh1 * dmask[..., None]
    la = L1[..., 3:4]
    on_cap = (hmap > 6.0)[..., None] & ~(emis[..., None] > 0)
    shade = np.clip(.45 + .7 * diff[..., None], .5, 1.15) * ao[..., None] * shadow[..., None]
    out = np.where(on_cap, out * (1 - la) + L1[..., :3] * shade * la, out * (1 - la) + L1[..., :3] * la)
    # screen placeholder stays emissive and flat
    out = out * (1 - mg[..., None]) + L1[..., :3] * mg[..., None] * L1[..., 3:4] + out * mg[..., None] * (1 - L1[..., 3:4])
    M = lab["marks"][..., 3]
    on_glass = emis > 0
    mcol = hexc(v["nokia"])
    out = np.where(on_glass[..., None], out * (1 - M[..., None] * .9) + mcol * M[..., None] * .9, out)
    Mb = M * (~on_glass)
    if v["mark_mode"] == "deboss":   # pressed into the plastic: dark rim top-left, light bottom-right
        e1 = nd_shift(Mb, (-S * .6, -S * .6), order=1); e2 = nd_shift(Mb, (S * .6, S * .6), order=1)
        out = out * (1 - .30 * np.clip(Mb - e2, 0, 1)[..., None]) + .22 * np.clip(Mb - e1, 0, 1)[..., None]
        out = out * (1 - .10 * Mb[..., None])
    else:                            # silver print with a faint lift
        sh2 = nd_shift(Mb, (S * .5, S * .5), order=1)
        out = out * (1 - .5 * sh2[..., None]) ; out = out * (1 - Mb[..., None]) + hexc(v["mark_col"]) * (.8 + .35 * diff[..., None]) * Mb[..., None]
    img = np.clip(out, 0, 1)
    small = Image.fromarray((img * 255).astype(np.uint8)).resize((W, H), Image.LANCZOS)
    return small

# ---------------------------------------------------------------- batch
OUT = os.path.join(HERE, "..")
def run(vname, one=False):
    d = os.path.join(OUT, vname); os.makedirs(d, exist_ok=True)
    if one:
        render(vname, "default").save(os.path.join(d, "%s_default_idle.png" % vname))
        render(vname, "default", G.PRESSED_DEMO).save(os.path.join(d, "%s_default_pressed.png" % vname)); return
    dp_all = ["dpad_" + s[0] for s in G.SECTORS] + ["dpad_ok"]
    _, presets_, _, _, oact = G.geo(G.THEMES[VARIANTS[vname]["base"]])
    for pn, keys in presets_.items():
        render(vname, pn).save(os.path.join(d, "%s_%s_idle.png" % (vname, pn)))
        render(vname, pn, dp_all + [k["id"] for k in keys]).save(os.path.join(d, "%s_%s_allpressed.png" % (vname, pn)))
    render(vname, "default", G.PRESSED_DEMO).save(os.path.join(d, "%s_default_pressed.png" % vname))
    render(vname, "default", overlay=True).save(os.path.join(d, "%s_overlay_open.png" % vname))
    render(vname, "default", dp_all + [k["id"] for k in oact], overlay=True).save(os.path.join(d, "%s_overlay_allpressed.png" % vname))
    # d-pad sprites: the tilt cannot be cut from one all-pressed image, so one crop per direction (+ ok)
    hx, hy = 94 - 86, 130 - 86
    for s_ in G.SECTORS + [("ok",)]:
        pid = "dpad_" + s_[0]
        render(vname, "default", [pid]).crop((hx, hy, hx + 172, hy + 172)).save(os.path.join(d, "%s_dpad_%s.png" % (vname, s_[0])))

if __name__ == "__main__":
    which = sys.argv[1] if len(sys.argv) > 1 else "all"
    one = "--one" in sys.argv
    for vn in (["F_classic", "G_qd"] if which == "all" else ["F_classic" if which == "classic" else "G_qd"]):
        run(vn, one); print("ok", vn)
