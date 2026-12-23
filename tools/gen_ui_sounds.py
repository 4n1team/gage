"""Interface sounds of GAGE, synthesised from scratch (square/triangle tones and noise, no samples).
Usage: python gen_ui_sounds.py <output dir>   ->  eight 16 kHz mono 16-bit WAV files."""
import sys, os, math, random, struct, wave
R = 16000
def tone(f0, dur, f1=None, shape="sq", vol=0.35):
    n = int(R * dur); ph = 0.0; out = []
    for i in range(n):
        f = f0 + ((f1 if f1 else f0) - f0) * i / n; ph = (ph + f / R) % 1.0
        v = (1.0 if ph < 0.5 else -1.0) if shape == "sq" else 4 * abs(ph - 0.5) - 1
        env = min(1.0, i / (R * 0.004)) * min(1.0, (n - i) / (R * 0.02))
        out.append(v * env * vol)
    return out
def noise(dur, vol=0.2):
    n = int(R * dur); rnd = random.Random(7)
    return [rnd.uniform(-1, 1) * vol * (1 - i / n) ** 2 * min(1.0, i / (R * 0.004)) for i in range(n)]
def rest(dur): return [0.0] * int(R * dur)
SOUNDS = {
    "nav":       tone(1320, 0.03),
    "select":    tone(880, 0.06) + tone(1320, 0.10),
    "back":      tone(990, 0.06) + tone(660, 0.10),
    "error":     tone(196, 0.13) + rest(0.04) + tone(165, 0.15),
    "hint":      tone(1175, 0.10, shape="tri", vol=0.5) + tone(1568, 0.20, shape="tri", vol=0.5),
    "play":      tone(392, 0.12) + tone(523, 0.12) + tone(659, 0.12) + tone(784, 0.39),
    "scan_done": tone(784, 0.10) + tone(988, 0.10) + tone(1175, 0.35, shape="tri", vol=0.5),
    "splash":    noise(0.25) + tone(130, 0.55, f1=520) + tone(523, 0.25) + tone(659, 0.25) + tone(784, 0.25) + tone(1047, 0.95, shape="tri", vol=0.5),
}
# loudness, dB RMS (peak is also held at -6 dB)
LEVEL = {"nav": -17, "select": -16, "back": -17, "error": -20, "hint": -19, "play": -19, "scan_done": -17, "splash": -23}
def level(s, name):
    rms = math.sqrt(sum(v * v for v in s) / len(s)); peak = max(map(abs, s))
    k = min(10 ** (LEVEL[name] / 20) / rms, 10 ** (-6 / 20) / peak)
    return [v * k for v in s]
d = sys.argv[1]; os.makedirs(d, exist_ok=True)
for name, s in SOUNDS.items():
    s = level(s, name)
    w = wave.open(os.path.join(d, "gage_%s.wav" % name), "wb"); w.setnchannels(1); w.setsampwidth(2); w.setframerate(R)
    w.writeframes(b"".join(struct.pack("<h", int(max(-1, min(1, v)) * 32767)) for v in s)); w.close()
