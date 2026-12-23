# -*- coding: utf-8 -*-
"""N-Gage "handheld console" skin generator for Nokia 808 (640x360 landscape).

One geometry model -> SVG per variant (layered, ids per key), layout.json,
PNG mock-ups (rasterised by a local headless Chrome/Edge through Playwright),
contact sheet. No network access is used.

    python gen_skin.py            # writes everything next to this file
"""
import io, json, math, os, sys

OUT = os.path.dirname(os.path.abspath(__file__))
W, H = 640, 360
GAME = (188, 24, 264, 312)            # x, y, w, h  -> x 188..451, y 24..335
VIOLET = "#8A5CFF"
FONT = "'Segoe UI', Arial, Helvetica, sans-serif"

# ----------------------------------------------------------------- geometry
DPAD = dict(cx=94, cy=130, r_draw=72, r_pad=60, r_ok=22, r_dead=28, r_hit=86)

def R(kid, ngage, x, y, w, h, hit, style="cap", **extra):
    d = dict(id=kid, ngage=ngage, shape="rect", x=x, y=y, w=w, h=h, hit=list(hit), style=style)
    d.update(extra)
    return d


def C(kid, ngage, cx, cy, r, rhit, style="big", **extra):
    d = dict(id=kid, ngage=ngage, shape="circle", cx=cx, cy=cy, r=r, rhit=rhit, style=style)
    d.update(extra)
    return d


# --- right zone, always-present service keys
K_END = R("key_end", "end", 462, 36, 48, 38, (458, 30, 58, 50), layer_action="exit_to_menu")
K_CALL = R("key_call", "call", 524, 36, 48, 38, (516, 30, 62, 50))
K_123 = R("key_123", None, 586, 36, 48, 38, (578, 30, 60, 50), layer_action="toggle_keypad_overlay")
K_SL = R("key_softleft", "softleft", 462, 284, 82, 40, (458, 280, 90, 52))
K_SR = R("key_softright", "softright", 552, 284, 82, 40, (548, 280, 90, 52))
# --- big action buttons (diagonal, 7 lower-left of 5 as on the real pad) + extra slots
K_5 = C("key_5", "5", 590, 136, 40, 46)
K_7 = C("key_7", "7", 506, 222, 40, 46)
SLOT_A = (506, 136)      # upper-left extra
SLOT_B = (590, 222)      # lower-right extra


def extra_key(ch, slot):
    return C("key_" + NAMES.get(ch, ch), ch, slot[0], slot[1], 34, 38, style="mid")


# --- optional left small keys (below the d-pad)
LEFT = {}
for i, kid in enumerate(["menu", "edit", "clear"]):
    hx0 = [8, 66, 122][i]; hx1 = [66, 122, 180][i]
    LEFT[kid] = R("key_" + kid, kid, 14 + i * 56, 222, 48, 40, (hx0, 218, hx1 - hx0, 52))

# --- full 3x4 keypad (overlay / "full" preset): keys 50x44, pitch 58x50
NAMES = {"*": "star", "#": "hash"}
PAD = [["1", "2", "3"], ["4", "5", "6"], ["7", "8", "9"], ["*", "0", "#"]]
HX = [458, 517, 575, 634]
OVERLAY_PANEL = (456, 78, 180, 204)
KEYPAD = []
for r in range(4):
    for c in range(3):
        ch = PAD[r][c]
        KEYPAD.append(R("key_" + NAMES.get(ch, ch), ch, [463, 521, 579][c], 83 + r * 50, 50, 44,
                        (HX[c], 80 + r * 50, HX[c + 1] - HX[c], 50),
                        style="emph" if ch in "57" else "cap"))

BASE = [K_END, K_123, K_SL, K_SR]
PRESETS = {
    "default": BASE + [K_5, K_7],
    "three": BASE + [K_5, K_7, extra_key("0", SLOT_B)],
    "three_star": BASE + [K_5, K_7, extra_key("*", SLOT_B)],
    "four": BASE + [K_5, K_7, extra_key("2", SLOT_A), extra_key("8", SLOT_B)],
    "four_13": BASE + [K_5, K_7, extra_key("1", SLOT_A), extra_key("3", SLOT_B)],
    "full": [K_END, K_CALL, K_SL, K_SR] + KEYPAD + [LEFT["menu"], LEFT["edit"], LEFT["clear"]],
}
# keypad overlay opened by key_123 on top of any compact preset
OVERLAY_ACTIVE = BASE + KEYPAD

# ------------------------------------------------- ergo (gamepad) geometry, used by themes with convex=True
DPAD_E = dict(cx=92, cy=232, r_draw=84, r_pad=70, r_ok=24, r_dead=30, r_hit=92)
_E_END = R("key_end", "end", 470, 8, 52, 30, (462, 0, 66, 44), layer_action="exit_to_menu")
_E_CALL = R("key_call", "call", 532, 8, 52, 30, (528, 0, 60, 44))
_E_123 = R("key_123", None, 532, 8, 52, 30, (528, 0, 60, 44), layer_action="toggle_keypad_overlay")
_E_SL = R("key_softleft", "softleft", 10, 40, 166, 38, (0, 34, 186, 50))
_E_SR = R("key_softright", "softright", 464, 50, 170, 38, (458, 46, 182, 48))
_E_5 = C("key_5", "5", 578, 226, 42, 48)
_E_7 = C("key_7", "7", 500, 284, 38, 44)
_E_SA = (500, 176); _E_SB = (594, 318)
def _ex(ch, slot):
    return C("key_" + NAMES.get(ch, ch), ch, slot[0], slot[1], 30, 36, style="mid")
_E_LEFT = {}
for i, kid in enumerate(["menu", "edit", "clear"]):
    _E_LEFT[kid] = R("key_" + kid, kid, 14 + i * 56, 92, 48, 34, (8 + i * 58, 88, 58, 44))
PANEL_E = (456, 102, 180, 204)
KEYPAD_E = []
for r in range(4):
    for c in range(3):
        ch = PAD[r][c]
        KEYPAD_E.append(R("key_" + NAMES.get(ch, ch), ch, [463, 521, 579][c], 107 + r * 50, 50, 44,
                          (HX[c], 104 + r * 50, HX[c + 1] - HX[c], 50), style="emph" if ch in "57" else "cap"))
_E_BASE = [_E_END, _E_123, _E_SL, _E_SR]
PRESETS_E = {
    "default": _E_BASE + [_E_5, _E_7],
    "three": _E_BASE + [_E_5, _E_7, _ex("0", _E_SB)],
    "three_star": _E_BASE + [_E_5, _E_7, _ex("*", _E_SB)],
    "four": _E_BASE + [_E_5, _E_7, _ex("2", _E_SA), _ex("8", _E_SB)],
    "four_13": _E_BASE + [_E_5, _E_7, _ex("1", _E_SA), _ex("3", _E_SB)],
    "full": [_E_END, _E_CALL, _E_SL, _E_SR] + KEYPAD_E + [_E_LEFT["menu"], _E_LEFT["edit"], _E_LEFT["clear"]],
}
OVERLAY_ACTIVE_E = _E_BASE + KEYPAD_E


def geo(t):
    if t.get("convex"):
        return DPAD_E, PRESETS_E, KEYPAD_E, PANEL_E, OVERLAY_ACTIVE_E
    return DPAD, PRESETS, KEYPAD, OVERLAY_PANEL, OVERLAY_ACTIVE


def write_ergo_header(path):
    SC = {'softleft': 0xa4, 'softright': 0xa5, '*': 0x85, '#': 0x7f, 'menu': 0xb4, 'edit': 0x12, 'clear': 0x01, 'call': 0xc4}
    def row(k):
        ng = k.get('ngage'); act = {'exit_to_menu': 1, 'toggle_keypad_overlay': 2}.get(k.get('layer_action'), 0)
        sc = 0 if act else (ord(ng) if ng and len(ng) == 1 and ng.isdigit() else SC.get(ng, 0))
        stay = 1 if k['id'] in ('key_end', 'key_123', 'key_softleft', 'key_softright') else 0
        if k['shape'] == 'circle': g = (1, k['cx'], k['cy'], k['rhit'], 0)
        else: g = (0,) + tuple(k['hit'])
        return '{ "%s", 0x%x, %d, %d, %d, %d, %d, %d, %d }' % (ng or k['id'][4:], sc, g[0], g[1], g[2], g[3], g[4], act, stay)
    o = ['// generated by skin/gen_skin.py (ergo / gamepad geometry) - do not edit', '#ifndef NGKEYS_ERGO_H', '#define NGKEYS_ERGO_H']
    names = []
    for n, keys in PRESETS_E.items():
        o.append('static const Key KKeysE_%s[] = { %s };' % (n, ', '.join(row(k) for k in keys))); names.append((n, len(keys)))
    o.append('static const Key KKeysOverlayE[] = { %s };' % ', '.join(row(k) for k in KEYPAD_E))
    o.append('static const Preset KPresetsE[] = { %s };' % ', '.join('{ "%s", KKeysE_%s, %d }' % (n, n, c) for n, c in names))
    d = DPAD_E
    o.append('static const int KDpadE[6] = { %d, %d, %d, %d, %d, %d };   // cx, cy, r_draw, r_hit, r_ok, r_dead' % (d["cx"], d["cy"], d["r_draw"], d["r_hit"], d["r_ok"], d["r_dead"]))
    o.append('#endif')
    io.open(path, 'w', newline='\n').write('\n'.join(o) + '\n')

HAS_PANEL = {"full"}

HOTSPOTS = [
    dict(id="hot_menu", meaning="layer_menu", layer_action="open_menu",
         hit=[0, 0, 72, 24], label="MENU"),
    dict(id="hot_softleft_label", meaning="softleft", hit=[180, 336, 110, 24]),
    dict(id="hot_softright_label", meaning="softright", hit=[350, 336, 110, 24]),
]

SECTORS = [  # angle: 0 = right, 90 = up (screen y inverted), degrees
    ("right", ["right"], -22.5, 22.5), ("upright", ["up", "right"], 22.5, 67.5),
    ("up", ["up"], 67.5, 112.5), ("upleft", ["up", "left"], 112.5, 157.5),
    ("left", ["left"], 157.5, 202.5), ("downleft", ["down", "left"], 202.5, 247.5),
    ("down", ["down"], 247.5, 292.5), ("downright", ["down", "right"], 292.5, 337.5),
]

S60 = {  # hints only, verify against e32keys.h before use
    "up": 0x10, "down": 0x11, "left": 0x0E, "right": 0x0F, "ok": 0xA7,
    "softleft": 0xA4, "softright": 0xA5, "call": 0xC4, "end": 0xC5,
    "menu": 0xB4, "edit": 0x12, "clear": 0x01, "*": 0x85, "#": 0x7F,
}
for d in "0123456789":
    S60[d] = ord(d)

# ------------------------------------------------------------------- themes
THEMES = {
    "A_classic": dict(
        title="A · classic 2003", bg="#000000", body="#B7BBC2", well="#A7ACB4",
        hi="#DADDE2", lo="#858A93", bezel="#15171B", bezel_st="#5E636C",
        key="#E3E5E9", key_st="#858A93", lab="#23262D", key_p="#FAFAFC",
        emph="#2F3440", emph_st="#1A1D24", emph_lab="#FFFFFF", emph_p="#646B80",
        ring="#858A93", disc="#3A3E47", ok="#4D525D", ok_st="#23262D", arrow="#DADDE2",
        wedge_p="#6E7587", ok_p="#858CA0",
        strip="#C9CDD3", corner="#9AA0A8", mark="#8C919A", mark_edge="#DADDE2", nokia="#E4E6EA",
        qd=None, minimal=False, wordmarks=True,
        big_st="#5E636C", big_sw=2, panel="#989DA6", panel_st="#7C818A"),
    "B_qd": dict(
        title="B · QD", bg="#000000", body="#2B2E34", well="#212428",
        hi="#474C55", lo="#141518", bezel="#0B0C0E", bezel_st="#5A5F68",
        key="#4A4F58", key_st="#6C727C", lab="#F0F1F3", key_p="#858B96",
        emph="#F07C1E", emph_st="#B4580C", emph_lab="#1A1A1A", emph_p="#FFB06A",
        ring="#F07C1E", disc="#3A3E46", ok="#565C66", ok_st="#1C1E22", arrow="#F0F1F3",
        wedge_p="#6C7280", ok_p="#8D94A0",
        strip="#C9CDD3", corner="#9AA0A8", mark="#9EA3AC", mark_edge="#111215", nokia="#E4E6EA",
        qd="#F07C1E", minimal=False, wordmarks=True,
        big_st="#F07C1E", big_sw=2, panel="#17191C", panel_st="#474C55"),
    "C_deltaos": dict(
        title="C · ΔOS minimal", bg="#000000", body=None, well=None,
        hi="#3A3A3E", lo="#3A3A3E", bezel="#000000", bezel_st="#3A3A3E",
        key="#000000", key_st="#3A3A3E", lab="#FFFFFF", key_p="#2C2C33",
        emph="#000000", emph_st=VIOLET, emph_lab="#FFFFFF", emph_p="#2C2440",
        ring="#3A3A3E", disc="#000000", ok="#000000", ok_st="#3A3A3E", arrow="#FFFFFF",
        wedge_p="#2C2C33", ok_p="#2C2C33",
        strip="#FFFFFF", corner="#8C8C92", mark="#8C8C92", nokia=None,
        qd=None, minimal=True, wordmarks=False,
        big_st=VIOLET, big_sw=1, panel="#000000", panel_st="#3A3A3E"),
    "D_ergo": dict(
        title="D · ergo", bg="#0E0F13", body=None, well=None,
        hi="#24262D", lo="#24262D", bezel="#000000", bezel_st="#24262D",
        key="url(#gKey)", key_st="#05060A", lab="#E8E9EE", key_p="#1A1C22",
        emph="url(#gEmph)", emph_st="#2A1F4A", emph_lab="#FFFFFF", emph_p="#4A3A86",
        ring="url(#gRing)", disc="#15161B", ok="url(#gKey)", ok_st="#05060A", arrow="#C9CBD3",
        wedge_p="#3A2F66", ok_p="#4A3A86",
        strip="#C9CBD3", corner="#7C7F88", mark="#7C7F88", nokia=None,
        qd=None, minimal=False, wordmarks=False, convex=True,
        big_st="#05060A", big_sw=1, panel="#15161B", panel_st="#2A2C33"),
}
PRESSED_DEMO = ["dpad_right", "key_5", "key_7", "key_softleft"]

# ---------------------------------------------------------------------- svg
BODY_PATH = "M-6,30 Q320,-26 646,30 L646,330 Q320,386 -6,330 Z"
TOP_EDGE = "M-6,30 Q320,-26 646,30"
BOT_EDGE = "M-6,330 Q320,386 646,330"


def rrect(x, y, w, h, r, fill, stroke=None, sw=1, extra=""):
    if stroke:   # stroke drawn inside the nominal box, on pixel centres
        o = sw / 2.0
        return ('<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s" '
                'stroke="%s" stroke-width="%g"%s/>' %
                (x + o, y + o, w - sw, h - sw, max(r - o, 0), fill, stroke, sw, extra))
    return '<rect x="%g" y="%g" width="%g" height="%g" rx="%g" fill="%s"%s/>' % (
        x, y, w, h, r, fill, extra)


def text(x, y, s, size, fill, weight="600", anchor="middle", extra=""):
    return ('<text x="%g" y="%g" font-family="%s" font-size="%g" font-weight="%s" '
            'fill="%s" text-anchor="%s"%s>%s</text>' % (x, y, FONT, size, weight, fill, anchor, extra, s))


def polar(cx, cy, r, deg):
    a = math.radians(deg)
    return cx + r * math.cos(a), cy - r * math.sin(a)


def wedge(cx, cy, r0, r1, a0, a1):
    p0 = polar(cx, cy, r1, a0); p1 = polar(cx, cy, r1, a1)
    p2 = polar(cx, cy, r0, a1); p3 = polar(cx, cy, r0, a0)
    return ("M%.2f,%.2f A%g,%g 0 0 0 %.2f,%.2f L%.2f,%.2f A%g,%g 0 0 1 %.2f,%.2f Z" %
            (p0[0], p0[1], r1, r1, p1[0], p1[1], p2[0], p2[1], r0, r0, p3[0], p3[1]))


# ------------------------------------------------------------- wordmarks
# Hand-built letterforms (no fonts). Local coords: origin top-left of the letter,
# integer grid; (width, path). All paths are filled with fill-rule evenodd.
NOKIA_H = 11
NOKIA_GLYPHS = {
    "N": (12, "M0,0 H3.7 L9,6.6 V0 H12 V11 H8.3 L3,4.4 V11 H0 Z"),
    "O": (14, "M4.5,0 H9.5 Q14,0 14,4.5 V6.5 Q14,11 9.5,11 H4.5 Q0,11 0,6.5 V4.5 Q0,0 4.5,0 Z "
              "M5,3 Q3,3 3,5 V6 Q3,8 5,8 H9 Q11,8 11,6 V5 Q11,3 9,3 Z"),
    "K": (12, "M0,0 H3 V4.1 L7.7,0 H12 L6.4,4.9 L12,11 H7.9 L4.2,6.8 L3,7.9 V11 H0 Z"),
    "I": (3, "M0,0 H3 V11 H0 Z"),
    "A": (13, "M5.4,0 H7.6 L13,11 H9.6 L8.7,9 H4.3 L3.4,11 H0 Z M6.5,3.6 L5.2,6.5 H7.8 Z"),
}
NGAGE_H = 13
NGAGE_GLYPHS = {
    "N": (14, "M0,0 H3.8 L11,8.3 V0 H14 V13 H10.2 L3,4.7 V13 H0 Z"),
    "-": (5, "M0,5.5 H5 V8.5 H0 Z"),
    "G": (14, "M4,0 H14 V3 H4.5 Q3,3 3,4.5 V8.5 Q3,10 4.5,10 H11 V8.5 H7 V6 H14 V13 H4 Q0,13 0,9 V4 Q0,0 4,0 Z"),
    "A": (15, "M6,0 H9 L15,13 H11.6 L10.6,10.6 H4.4 L3.4,13 H0 Z M7.5,3.9 L5.6,8 H9.4 Z"),
    "E": (11, "M0,0 H11 V3 H3 V5 H10 V8 H3 V10 H11 V13 H0 Z"),
    "Q": (14, "M4,0 H10 Q14,0 14,4 V9 Q14,10.6 13.3,11.6 L14.6,13 H11.2 L10.8,12.6 Q10.4,13 10,13 H4 Q0,13 0,9 V4 Q0,0 4,0 Z "
              "M4.5,3 Q3,3 3,4.5 V8.5 Q3,10 4.5,10 H8.4 L7.2,8.6 H10.6 L11,9 V4.5 Q11,3 9.5,3 Z"),
    "D": (13, "M0,0 H8 Q13,0 13,5 V8 Q13,13 8,13 H0 Z M3,3 V10 H8 Q10,10 10,8 V5 Q10,3 8,3 Z"),
}
NGAGE_SLANT = 13   # degrees


def word_paths(glyphs, word, gap, fill, x0=0):
    """Letters of one word as <path>s; returns (svg, total_width)."""
    o, x = [], x0
    for i, ch in enumerate(word):
        w, d = glyphs[ch]
        o.append('<path transform="translate(%g 0)" d="%s" fill="%s" fill-rule="evenodd"/>' % (x, d, fill))
        x += w + (gap if i < len(word) - 1 else 0)
    return "".join(o), x - x0


def mark_nokia(t):
    _, w = word_paths(NOKIA_GLYPHS, "NOKIA", 2, t["nokia"])
    x0 = round(320 - w / 2.0)
    body, _ = word_paths(NOKIA_GLYPHS, "NOKIA", 2, t["nokia"])
    return '<g id="mark-nokia" transform="translate(%d 8)">%s</g>' % (x0, body)


def mark_ngage(t):
    def run(c_main, c_qd):
        s, w = word_paths(NGAGE_GLYPHS, "N-GAGE", 2, c_main)
        if t["qd"]:
            s2, w2 = word_paths(NGAGE_GLYPHS, "QD", 2, c_qd, x0=w + 7)
            s, w = s + s2, w + 7 + w2
        return s, w
    _, w = run(t["mark"], t["qd"])
    shift = NGAGE_H * math.tan(math.radians(NGAGE_SLANT))
    x0 = round(94 - (w + shift) / 2.0 + shift)
    face, _ = run(t["mark"], t["qd"])
    edge, _ = run(t["mark_edge"], t["mark_edge"])
    sk = 'skewX(-%d)' % NGAGE_SLANT
    return ('<g id="mark-ngage"><g id="mark-ngage-edge" transform="translate(%d 290) %s">%s</g>'
            '<g id="mark-ngage-face" transform="translate(%d 289) %s">%s</g></g>' % (x0, sk, edge, x0, sk, face))


def centre(k):
    if k["shape"] == "circle":
        return k["cx"], k["cy"]
    return k["x"] + k["w"] / 2.0, k["y"] + k["h"] / 2.0


def glyph(k, t, col):
    """Label for one key, centred in its drawn shape."""
    cx, cy = centre(k)
    kid = k["id"]
    ch = k["ngage"]
    if k["shape"] == "circle" or (ch and len(ch) == 1 and ch in "0123456789*#"):
        size = {"big": 36, "mid": 28}.get(k["style"], 21)
        dy = size * 0.36
        if ch == "*":
            dy = size * 0.62
            size = size * 1.3
        return text(cx, cy + dy, ch, size, col, "700")
    if kid == "key_123":
        return text(cx, cy + 4.5, "123", 13, col, "700", extra=' letter-spacing="0.5"')
    if kid in ("key_softleft", "key_softright"):
        return '<rect x="%g" y="%g" width="22" height="4" rx="2" fill="%s"/>' % (cx - 11, cy - 2, col)
    if kid in ("key_call", "key_end"):
        c = "#2FBF4A" if kid == "key_call" else "#E5383B"
        return ('<path d="M%g,%g Q%g,%g %g,%g" fill="none" stroke="%s" stroke-width="5" '
                'stroke-linecap="round"/>' % (cx - 10, cy + 4, cx, cy - 8, cx + 10, cy + 4, c))
    if kid == "key_menu":     # application key: 2x2 squares
        s = ""
        for dx in (-7, 2):
            for dy in (-7, 2):
                s += '<rect x="%g" y="%g" width="5" height="5" rx="1" fill="%s"/>' % (cx + dx, cy + dy, col)
        return s
    if kid == "key_edit":     # pencil
        return ('<g transform="translate(%g %g) rotate(45)"><rect x="-2.5" y="-10" width="5" height="13" '
                'fill="%s"/><path d="M-2.5,5 L2.5,5 L0,10 Z" fill="%s"/></g>' % (cx, cy, col, col))
    if kid == "key_clear":
        return text(cx, cy + 7, "C", 20, col, "700")
    return ""


def cap(k, t, pressed=False):
    """Drawn key cap (idle or pressed)."""
    st = k["style"]
    mn = t["minimal"]
    if pressed:
        fill, stroke, sw = (t["emph_p"] if st == "emph" else t["key_p"]), VIOLET, 1.5
    elif st == "emph":
        fill, stroke, sw = t["emph"], t["emph_st"], (1 if mn else 1.5)
    elif st == "big":
        fill, stroke, sw = t["key"], t["big_st"], t["big_sw"]
    else:
        fill, stroke, sw = t["key"], t["key_st"], 1
    cvx = t.get("convex") and not pressed
    if k["shape"] == "circle":
        s = ('<circle cx="%g" cy="%g" r="%g" fill="#000" opacity="0.55"/>' % (k["cx"], k["cy"] + 4, k["r"] - 1)) if cvx else ""
        s += '<circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="%g"/>' % (
            k["cx"], k["cy"], k["r"] - sw / 2.0, fill, stroke, sw)
        if cvx:   # specular highlight: reads as a domed cap
            s += '<ellipse cx="%g" cy="%g" rx="%g" ry="%g" fill="#FFFFFF" opacity="0.10"/>' % (
                k["cx"], k["cy"] - k["r"] * 0.38, k["r"] * 0.62, k["r"] * 0.34)
        elif not mn and not pressed:   # flat bevel ring, reads as a moulded cap
            s += '<circle cx="%g" cy="%g" r="%g" fill="none" stroke="%s" stroke-width="1" opacity="0.45"/>' % (
                k["cx"], k["cy"], k["r"] - 5.5, t["key_st"])
        return s
    if cvx:
        return (rrect(k["x"] + 1, k["y"] + 4, k["w"] - 2, k["h"] - 2, 14, "#000", extra=' opacity="0.55"') +
                rrect(k["x"], k["y"], k["w"], k["h"], 14, fill, stroke, sw) +
                rrect(k["x"] + 6, k["y"] + 3, k["w"] - 12, k["h"] * 0.38, 10, "#FFFFFF", extra=' opacity="0.08"'))
    return rrect(k["x"], k["y"], k["w"], k["h"], 12, fill, stroke, sw)


def key_layers(prefix, keys, t, pressed, panel=False, prect=None):
    def vis(pid):
        return "" if pid in pressed else ' display="none"'
    o = []
    if panel:
        px, py, pw, ph = prect or OVERLAY_PANEL
        o.append('<g id="%s-panel">%s</g>' % (prefix, rrect(px, py, pw, ph, 12, t["panel"], t["panel_st"], 1)))
    o.append('<g id="%s-keys">' % prefix)
    for k in keys:
        o.append('<g id="%s-%s">%s</g>' % (prefix, k["id"], cap(k, t)))
    o.append('</g><g id="%s-pressed">' % prefix)
    for k in keys:
        o.append('<g id="%s-pressed-%s"%s>%s</g>' % (prefix, k["id"], vis(k["id"]), cap(k, t, True)))
    o.append('</g><g id="%s-labels">' % prefix)
    for k in keys:
        col = t["emph_lab"] if k["style"] == "emph" else t["lab"]
        o.append('<g id="%s-label-%s">%s</g>' % (prefix, k["id"], glyph(k, t, col)))
    o.append('</g>')
    return o


def build_svg(name, preset="default", pressed=(), overlay=False):
    t = THEMES[name]
    mn = t["minimal"]
    d, presets_, keypad_, prect_, _ = geo(t)
    cx, cy = d["cx"], d["cy"]
    pressed = list(pressed) + (["key_123"] if overlay else [])
    o = []
    o.append('<svg xmlns="http://www.w3.org/2000/svg" width="%d" height="%d" viewBox="0 0 %d %d" '
             'shape-rendering="geometricPrecision" text-rendering="geometricPrecision">' % (W, H, W, H))
    o.append('<title>N-Gage layer skin %s (640x360, Nokia 808). Personal use on the owner\'s device only.</title>' % name)
    if t.get("convex"):
        o.append('<defs>'
                 '<radialGradient id="gKey" cx="50%" cy="30%" r="75%"><stop offset="0" stop-color="#4A4D57"/><stop offset="0.6" stop-color="#2A2C33"/><stop offset="1" stop-color="#17181D"/></radialGradient>'
                 '<radialGradient id="gEmph" cx="50%" cy="30%" r="75%"><stop offset="0" stop-color="#9C7BFF"/><stop offset="0.6" stop-color="#6A4BD6"/><stop offset="1" stop-color="#3B2A80"/></radialGradient>'
                 '<radialGradient id="gRing" cx="50%" cy="35%" r="70%"><stop offset="0" stop-color="#3A3C45"/><stop offset="0.7" stop-color="#22242B"/><stop offset="1" stop-color="#121318"/></radialGradient>'
                 '<radialGradient id="gBg" cx="50%" cy="50%" r="70%"><stop offset="0" stop-color="#1A1C22"/><stop offset="1" stop-color="#0A0B0E"/></radialGradient>'
                 '</defs>')
        o.append('<g id="background"><rect width="%d" height="%d" fill="url(#gBg)"/></g>' % (W, H))
    else:
        o.append('<g id="background"><rect width="%d" height="%d" fill="%s"/></g>' % (W, H, t["bg"]))

    # ---- body
    o.append('<g id="body">')
    if t.get("convex"):
        pass
    elif not mn:
        o.append('<path id="body-shell" d="%s" fill="%s"/>' % (BODY_PATH, t["body"]))
        o.append('<path id="body-highlight" d="M-6,31.5 Q320,-24.5 646,31.5" fill="none" stroke="%s" stroke-width="2"/>' % t["hi"])
        o.append('<path id="body-shadow" d="M-6,328.5 Q320,384.5 646,328.5" fill="none" stroke="%s" stroke-width="2"/>' % t["lo"])
        o.append('<circle id="body-well-dpad" cx="%g" cy="%g" r="80" fill="%s"/>' % (cx, cy, t["well"]))
        o.append(rrect(456, 30, 180, 296, 16, t["well"], extra=' id="body-well-right"'))
    else:
        o.append('<path id="body-outline-top" d="%s" fill="none" stroke="%s" stroke-width="1"/>' % (TOP_EDGE, t["hi"]))
        o.append('<path id="body-outline-bottom" d="%s" fill="none" stroke="%s" stroke-width="1"/>' % (BOT_EDGE, t["lo"]))
    o.append('</g>')

    # ---- bezel + screen placeholder
    o.append('<g id="bezel">' + rrect(181, 5, 278, 350, 9, t["bezel"], t["bezel_st"], 1) + '</g>')
    gx, gy, gw, gh = GAME
    o.append('<g id="screen-placeholder">')
    o.append('<rect x="%d" y="%d" width="%d" height="%d" fill="#10202C"/>' % (gx, gy, gw, gh))
    o.append('<rect x="%d" y="%d" width="%d" height="96" fill="#16303F"/>' % (gx, gy + 150, gw))
    o.append('<rect x="%d" y="%d" width="%d" height="66" fill="#1C3A2E"/>' % (gx, gy + 246, gw))
    o.append(text(320, 172, "176×208 ×1.5", 20, "#7FA3B8", "600"))
    o.append(text(320, 192, "game picture 264×312", 11, "#5F8296", "400"))
    o.append('</g>')

    # ---- d-pad (always present)
    def vis(pid):
        return "" if pid in pressed else ' display="none"'
    o.append('<g id="dpad">')
    o.append('<g id="dpad-base">')
    if mn:
        o.append('<circle cx="%g" cy="%g" r="%g" fill="none" stroke="%s" stroke-width="1"/>' % (cx, cy, d["r_draw"] - .5, t["ring"]))
        o.append('<circle cx="%g" cy="%g" r="%g" fill="none" stroke="%s" stroke-width="1"/>' % (cx, cy, d["r_pad"] + 5.5, t["ring"]))
    else:
        if t.get("convex"):
            o.append('<circle cx="%g" cy="%g" r="%g" fill="#000" opacity="0.6"/>' % (cx, cy + 5, d["r_draw"] - 1))
        o.append('<circle cx="%g" cy="%g" r="%g" fill="%s"/>' % (cx, cy, d["r_draw"], t["ring"]))
        o.append('<circle cx="%g" cy="%g" r="%g" fill="%s"/>' % (cx, cy, d["r_pad"] + 6, t["disc"]))
    o.append('</g><g id="dpad-pressed">')
    for sid, _, a0, a1 in SECTORS:
        pid = "dpad_" + sid
        o.append('<g id="pressed-%s"%s><path d="%s" fill="%s" stroke="%s" stroke-width="1.5" stroke-linejoin="round"/></g>' % (
            pid, vis(pid), wedge(cx, cy, d["r_dead"], d["r_pad"] + 4, a0 + 1.5, a1 - 1.5), t["wedge_p"], VIOLET))
    o.append('</g>')
    o.append('<g id="dpad-ok"><circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="1"/></g>' % (
        cx, cy, d["r_ok"] - .5, t["ok"], t["ok_st"]))
    o.append('<g id="pressed-dpad_ok"%s><circle cx="%g" cy="%g" r="%g" fill="%s" stroke="%s" stroke-width="1.5"/></g>' % (
        vis("dpad_ok"), cx, cy, d["r_ok"] - .75, t["ok_p"], VIOLET))
    o.append('<g id="label-dpad">')
    for ang in (0, 90, 180, 270):
        sc_ = d['r_draw'] / 72.0; tip = polar(cx, cy, 53 * sc_, ang); b1 = polar(cx, cy, 41 * sc_, ang + 11); b2 = polar(cx, cy, 41 * sc_, ang - 11)
        o.append('<path d="M%.2f,%.2f L%.2f,%.2f L%.2f,%.2f Z" fill="%s"/>' % (tip + b1 + b2 + (t["arrow"],)))
    for ang in (45, 135, 225, 315):
        p = polar(cx, cy, 46 * d['r_draw'] / 72.0, ang)
        o.append('<circle cx="%.2f" cy="%.2f" r="2" fill="%s" opacity="0.7"/>' % (p[0], p[1], t["arrow"]))
    o.append('</g></g>')

    # ---- presets: one group each, only the active one displayed
    for pn, keys in presets_.items():
        o.append('<g id="preset-%s"%s>' % (pn, "" if pn == preset else ' display="none"'))
        if not mn and any(k["id"] == "key_menu" for k in keys):
            o.append(rrect(8, 216, 172, 52, 14, t["well"], extra=' id="%s-well-leftkeys"' % pn))
        o += key_layers(pn, keys, t, pressed, panel=pn in HAS_PANEL, prect=prect_)
        o.append('</g>')

    # ---- slide-out keypad overlay (opened by key_123), drawn over the action buttons
    o.append('<g id="overlay-keypad"%s>' % ("" if overlay else ' display="none"'))
    o += key_layers("overlay", keypad_, t, pressed, panel=True, prect=prect_)
    o.append('</g>')

    # ---- marks
    o.append('<g id="marks">')
    if t.get("convex"):
        pass
    elif t["wordmarks"]:
        o.append(mark_nokia(t))
        o.append(mark_ngage(t))
    else:
        o.append('<g id="mark-deltaos"><path d="M76,301.5 L82,290.5 L88,301.5 Z" fill="none" stroke="%s" '
                 'stroke-width="1.2" stroke-linejoin="round"/>%s</g>' % (
                     t["mark"], text(93, 302, "OS", 12, t["mark"], "600", "start", ' letter-spacing="1"')))
    o.append('</g>')

    # ---- strips (sample content; the layer draws live text here)
    o.append('<g id="strips">')
    o.append('<g id="strip-menu"><path d="M6,7.5 h9 M6,10.5 h9 M6,13.5 h9" stroke="%s" stroke-width="1"/>%s</g>' % (
        t["corner"], text(19, 14, "MENU", 9, t["corner"], "700", "start", ' letter-spacing="0.5"')))
    o.append('<g id="strip-status"><rect x="583.5" y="6.5" width="15" height="8" rx="1.5" fill="none" stroke="%s"/>'
             '<rect x="599" y="9" width="2" height="3" fill="%s"/><rect x="585" y="8" width="9" height="5" fill="%s"/>%s</g>' % (
                 t["corner"], t["corner"], t["corner"], text(634, 14, "12:45", 9, t["corner"], "700", "end")))
    o.append('<g id="strip-softleft">' + text(190, 350, "Options", 10, t["strip"], "600", "start") + '</g>')
    o.append('<g id="strip-title">' + text(320, 350, "GAME TITLE", 9, t["corner"], "600", extra=' letter-spacing="1"') + '</g>')
    o.append('<g id="strip-softright">' + text(450, 350, "Back", 10, t["strip"], "600", "end") + '</g>')
    o.append('</g>')
    o.append('</svg>')
    return "\n".join(o)


# ------------------------------------------------------------------- layout
def entry(k, prefix):
    if k["shape"] == "circle":
        drawn = dict(shape="circle", cx=k["cx"], cy=k["cy"], r=k["r"])
        hit = dict(shape="circle", cx=k["cx"], cy=k["cy"], r=k["rhit"])
    else:
        drawn = dict(shape="roundrect", x=k["x"], y=k["y"], w=k["w"], h=k["h"])
        hit = dict(shape="rect", x=k["hit"][0], y=k["hit"][1], w=k["hit"][2], h=k["hit"][3])
    e = dict(id=k["id"], ngage=k["ngage"], style=k["style"], drawn=drawn, hit=hit,
             svg_ids=dict(key="%s-%s" % (prefix, k["id"]), label="%s-label-%s" % (prefix, k["id"]),
                          pressed="%s-pressed-%s" % (prefix, k["id"])))
    if k["ngage"] in S60:
        e["s60_scancode_hint"] = S60[k["ngage"]]
    if "layer_action" in k:
        e["layer_action"] = k["layer_action"]
    return e


def build_layout():
    d = DPAD
    dp = dict(
        id="dpad", center=[d["cx"], d["cy"]], drawn_radius=d["r_draw"],
        hit=dict(shape="circle", cx=d["cx"], cy=d["cy"], r=d["r_hit"]),
        ok=dict(ngage="ok", radius=d["r_ok"], svg_ids=dict(key="dpad-ok", pressed="pressed-dpad_ok"),
                s60_scancode_hint=S60["ok"],
                rule="touch whose distance from center is <= ok radius -> centre press"),
        dead_zone=dict(r_inner=d["r_ok"], r_outer=d["r_dead"],
                       rule="between ok radius and r_outer nothing changes: a finger sliding out of the "
                            "centre keeps OK, one sliding in keeps the last direction"),
        direction_ring=dict(r_inner=d["r_dead"], r_outer=d["r_hit"]),
        angle_convention="deg = atan2(cy - y, x - cx); 0 = right, 90 = up, counter-clockwise",
        sectors=[dict(id="dpad_" + sid, keys=keys_, from_deg=a0, to_deg=a1,
                      svg_pressed="pressed-dpad_" + sid) for sid, keys_, a0, a1 in SECTORS],
        hysteresis_deg=4)
    presets = {pn: [dict(id="dpad", ref="dpad")] + [entry(k, pn) for k in keys] for pn, keys in PRESETS.items()}
    return dict(
        name="ngage_layer_skin", version=2,
        license_note="Personal use on the owner's own device only; not for distribution.",
        note="Coordinates are screen pixels, origin top-left, x right, y down; rect = x,y,w,h "
             "(covers x..x+w-1). Inside one preset (and with the overlay open) hit areas never overlap "
             "each other or the game picture. s60_scancode_hint values are from memory of e32keys.h - "
             "verify before use.",
        screen=dict(w=W, h=H, orientation="landscape"),
        game_picture=dict(x=GAME[0], y=GAME[1], w=GAME[2], h=GAME[3], source_w=176, source_h=208, scale=1.5),
        zones=dict(left=[0, 24, 188, 312], right=[452, 24, 188, 312],
                   top_strip=[0, 0, 640, 24], bottom_strip=[0, 336, 640, 24]),
        default_variant="A_classic",
        variants={n: dict(svg=n + ".svg", png="%s_<preset>_idle.png" % n,
                          all_pressed="%s_<preset>_allpressed.png" % n,
                          overlay_open="%s_overlay_open.png" % n,
                          overlay_all_pressed="%s_overlay_allpressed.png" % n) for n in THEMES},
        pressed_style=dict(ring=VIOLET, ring_width=1.5, fill="lighter than idle (svg *-pressed-* groups; "
                           "or copy the key's rectangle from the *_allpressed.png of the same preset)"),
        dpad=dp,
        presets=presets,
        preset_notes=dict(
            default="5 and 7 only (80 px round caps, diagonal), soft keys, red key, 123 toggle",
            three="default + 0 in the lower-right slot", three_star="default + * in the lower-right slot",
            four="default + 2 (upper-left slot) and 8 (lower-right slot)",
            four_13="default + 1 (upper-left slot) and 3 (lower-right slot)",
            full="fixed 3x4 keypad, call key, and the left menu/edit/clear keys; no 123 toggle"),
        extra_slots=dict(upper_left=dict(cx=SLOT_A[0], cy=SLOT_A[1], r=34, hit_r=38),
                         lower_right=dict(cx=SLOT_B[0], cy=SLOT_B[1], r=34, hit_r=38),
                         note="any digit may be put into a slot; the drawn label is just the key's character"),
        optional_left_keys=dict(
            note="may be added to any preset per game (they never collide with other hit areas)",
            keys=[entry(LEFT[n], "full") for n in ("menu", "edit", "clear")]),
        keypad_overlay=dict(
            toggle="key_123", svg_group="overlay-keypad",
            panel=dict(x=OVERLAY_PANEL[0], y=OVERLAY_PANEL[1], w=OVERLAY_PANEL[2], h=OVERLAY_PANEL[3]),
            slide="from the right edge, ~120 ms; panel covers the action buttons",
            keys=[entry(k, "overlay") for k in KEYPAD],
            stays_active=["dpad", "key_end", "key_123", "key_softleft", "key_softright", "hotspots"],
            close="tap key_123 again, or a tap outside the panel that hits no other key"),
        hotspots=HOTSPOTS,
        game_table_example={"_default": dict(preset="default"),
                            "some_game_uid": dict(preset="four_13", left=["key_clear"])},
        text_slots=dict(
            menu=dict(x=19, baseline=14, anchor="start", size=9),
            status_clock=dict(x=634, baseline=14, anchor="end", size=9),
            status_battery=dict(x=583, y=6, w=18, h=9),
            wordmark_top=dict(x=320, baseline=19, anchor="middle", note="NOKIA in A/B, empty in C"),
            softleft_label=dict(x=190, baseline=350, anchor="start", size=10, max_w=90),
            title=dict(x=320, baseline=350, anchor="middle", size=9, max_w=80),
            softright_label=dict(x=450, baseline=350, anchor="end", size=10, max_w=90)),
    )


def shapes_of(keys):
    out = []
    for k in keys:
        if k["shape"] == "circle":
            out.append((k["id"], "c", k["cx"], k["cy"], k["rhit"]))
        else:
            out.append((k["id"], "r") + tuple(k["hit"]))
    return out


def overlap(a, b):
    if a[1] == "r" and b[1] == "r":
        return a[2] < b[2] + b[4] and b[2] < a[2] + a[4] and a[3] < b[3] + b[5] and b[3] < a[3] + a[5]
    if a[1] == "c" and b[1] == "c":
        return math.hypot(a[2] - b[2], a[3] - b[3]) < a[4] + b[4]
    if a[1] == "r":
        a, b = b, a
    nx = min(max(a[2], b[2]), b[2] + b[4]); ny = min(max(a[3], b[3]), b[3] + b[5])
    return math.hypot(a[2] - nx, a[3] - ny) < a[4]


def check():
    bad = []
    game = ("game", "r") + GAME
    common = [("dpad", "c", DPAD["cx"], DPAD["cy"], DPAD["r_hit"])]
    common += [(h["id"], "r") + tuple(h["hit"]) for h in HOTSPOTS]
    common += shapes_of(LEFT.values())
    sets = dict(PRESETS); sets["overlay"] = OVERLAY_ACTIVE
    for sn, keys in sets.items():
        ids = set(k["id"] for k in keys)
        sh = shapes_of(keys) + [c for c in common if c[0] not in ids]
        for i, a in enumerate(sh):
            if overlap(a, game):
                bad.append((sn, a[0], "game"))
            if a[1] == "r" and (a[2] < 0 or a[3] < 0 or a[2] + a[4] > W or a[3] + a[5] > H):
                bad.append((sn, a[0], "offscreen"))
            if a[1] == "c" and (a[2] - a[4] < 0 or a[3] - a[4] < 0 or a[2] + a[4] > W or a[3] + a[4] > H):
                bad.append((sn, a[0], "offscreen"))
            for b in sh[i + 1:]:
                if overlap(a, b):
                    bad.append((sn, a[0], b[0]))
    return bad


# ------------------------------------------------------------------- render
def rasterise(jobs):
    """jobs: list of (svg_text, png_path). Uses local Chrome/Edge via Playwright."""
    from playwright.sync_api import sync_playwright
    with sync_playwright() as p:
        br = None
        for ch in ("chrome", "msedge", None):
            try:
                br = p.chromium.launch(channel=ch) if ch else p.chromium.launch()
                break
            except Exception as e:
                last = e
        if br is None:
            raise last
        pg = br.new_page(viewport=dict(width=W, height=H), device_scale_factor=1)
        for svg, path in jobs:
            pg.set_content('<html><body style="margin:0;background:#000;overflow:hidden">%s</body></html>' % svg)
            pg.screenshot(path=path, clip=dict(x=0, y=0, width=W, height=H))
        br.close()


SHEET_COLS = [("default_idle", "default"), ("default_pressed", "default, keys pressed"),
              ("three_idle", "preset three"), ("four_idle", "preset four"),
              ("overlay_open", "123 keypad overlay open"), ("full_idle", "preset full")]


def contact_sheet():
    from PIL import Image, ImageDraw, ImageFont
    names = list(THEMES)
    pad, lab = 24, 36
    cw, ch = W * 2, H * 2
    sheet = Image.new("RGB", (pad + len(SHEET_COLS) * (cw + pad), pad + len(names) * (ch + lab + pad)), "#1E1F23")
    dr = ImageDraw.Draw(sheet)
    try:
        f = ImageFont.truetype("segoeui.ttf", 24)
    except Exception:
        f = ImageFont.load_default()
    for r, n in enumerate(names):
        for c, (suffix, cap_) in enumerate(SHEET_COLS):
            im = Image.open(os.path.join(OUT, "%s_%s.png" % (n, suffix))).convert("RGB")
            im = im.resize((cw, ch), Image.NEAREST)
            x = pad + c * (cw + pad); y = pad + r * (ch + lab + pad)
            dr.text((x, y), "%s  /  %s   (640x360 shown at 2x)" % (n, cap_), fill="#D0D2D6", font=f)
            sheet.paste(im, (x, y + lab))
    sheet.save(os.path.join(OUT, "contact_sheet_2x.png"))


def closeup():
    """wordmarks_closeup.png: vector at 4x and the real 1x pixels enlarged 4x."""
    from PIL import Image, ImageDraw, ImageFont
    from playwright.sync_api import sync_playwright
    crops = [("NOKIA", (280, 4, 80, 20)), ("N-GAGE", (26, 282, 136, 28))]
    big = {}
    with sync_playwright() as p:
        br = None
        for ch in ("chrome", "msedge", None):
            try:
                br = p.chromium.launch(channel=ch) if ch else p.chromium.launch()
                break
            except Exception:
                pass
        pg = br.new_page(viewport=dict(width=W, height=H), device_scale_factor=4)
        for n in ("A_classic", "B_qd"):
            pg.set_content('<html><body style="margin:0;background:#000;overflow:hidden">%s</body></html>' % build_svg(n))
            path = os.path.join(OUT, "_tmp4x.png")
            pg.screenshot(path=path, clip=dict(x=0, y=0, width=W, height=H))
            big[n] = Image.open(path).convert("RGB").copy()
        br.close()
    os.remove(os.path.join(OUT, "_tmp4x.png"))
    try:
        f = ImageFont.truetype("segoeui.ttf", 16)
    except Exception:
        f = ImageFont.load_default()
    pad, lab = 16, 24
    colw = 136 * 4
    sheet = Image.new("RGB", (pad + 2 * (colw + pad), pad + 4 * (28 * 4 + lab + pad)), "#1E1F23")
    dr = ImageDraw.Draw(sheet)
    row = 0
    for n in ("A_classic", "B_qd"):
        one = Image.open(os.path.join(OUT, n + "_default_idle.png")).convert("RGB")
        for title, (x, y, w, h) in crops:
            yy = pad + row * (28 * 4 + lab + pad)
            v = big[n].crop((x * 4, y * 4, (x + w) * 4, (y + h) * 4))
            r = one.crop((x, y, x + w, y + h)).resize((w * 4, h * 4), Image.NEAREST)
            dr.text((pad, yy), "%s  %s  - vector rendered at 4x" % (n, title), fill="#D0D2D6", font=f)
            sheet.paste(v, (pad, yy + lab))
            dr.text((pad + colw + pad, yy), "%s  %s  - actual 640x360 pixels, enlarged 4x" % (n, title), fill="#D0D2D6", font=f)
            sheet.paste(r, (pad + colw + pad, yy + lab))
            row += 1
    sheet.save(os.path.join(OUT, "wordmarks_closeup.png"))


def main():
    bad = check()
    if bad:
        print("LAYOUT PROBLEMS:", bad); sys.exit(1)
    with open(os.path.join(OUT, "layout.json"), "w", encoding="utf-8") as fh:
        json.dump(build_layout(), fh, ensure_ascii=False, indent=1)
    dp_all = ["dpad_" + s[0] for s in SECTORS] + ["dpad_ok"]
    jobs = []
    for n in THEMES:
        with open(os.path.join(OUT, n + ".svg"), "w", encoding="utf-8") as fh:
            fh.write('<?xml version="1.0" encoding="UTF-8"?>\n' + build_svg(n))
        _, presets_, _, _, oact_ = geo(THEMES[n])
        for pn, keys in presets_.items():
            jobs.append((build_svg(n, pn), os.path.join(OUT, "%s_%s_idle.png" % (n, pn))))
            jobs.append((build_svg(n, pn, dp_all + [k["id"] for k in keys]),
                         os.path.join(OUT, "%s_%s_allpressed.png" % (n, pn))))
        jobs.append((build_svg(n, "default", PRESSED_DEMO), os.path.join(OUT, "%s_default_pressed.png" % n)))
        jobs.append((build_svg(n, "default", overlay=True), os.path.join(OUT, "%s_overlay_open.png" % n)))
        jobs.append((build_svg(n, "default", dp_all + [k["id"] for k in oact_], overlay=True),
                     os.path.join(OUT, "%s_overlay_allpressed.png" % n)))
    write_ergo_header(os.path.join(OUT, '..', 'src', 'app', 'ngkeys_ergo.h'))
    rasterise(jobs)
    contact_sheet()
    closeup()
    print("ok", len(jobs), "png")


if __name__ == "__main__":
    main()
