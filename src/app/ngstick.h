/* The on-screen cross as a stick. No Qt here, so that it can be tested on a computer.
 * Finger on an arm of the drawn cross: the direction works at once, and turning back is short (the centre stays 14 units behind the finger).
 * Finger in the middle: OK, as long as it stays there. Finger beside the cross: the place it lands on is the centre, the drag is the direction.
 * Units: the 640x360 interface, y grows downwards. */
#ifndef NGSTICK_H
#define NGSTICK_H
#include <math.h>
struct NgStick { bool on, ok, arm, rest; int sec; double ox, oy, lx, ly; };      /* sec: 0 right, 1 up-right, 2 up ... 7 down-right, -1 none */
static inline double ngStickDeg(double dx, double dy) { double d = atan2(dy, dx) * 180.0 / 3.14159265; return d < 0 ? d + 360.0 : d; }
/* sectors: cardinals 60 degrees, diagonals 30; the current sector holds until 10 degrees past its edge */
static inline int ngStickSector(double deg, int prev)
{
    static const double lo[8] = { -30, 30, 60, 120, 150, 210, 240, 300 }, hi[8] = { 30, 60, 120, 150, 210, 240, 300, 330 };
    if (prev >= 0) { double a = deg, l = lo[prev] - 10, h = hi[prev] + 10; if (a > 320 && l < 0) a -= 360; if (a >= l && a < h) return prev; }
    for (int q = 0; q < 8; q++) { double a = deg; if (q == 0 && a >= 330) a -= 360; if (a >= lo[q] && a < hi[q]) return q; }
    return -1;
}
/* landing on an arm: diagonals only 20 degrees wide, so that one tap in a menu is one step */
static inline int ngStickLand(double deg)
{
    int q = (int)((deg + 45.0) / 90.0) & 3; double off = deg - q * 90.0; if (off > 180) off -= 360;
    if (off > 35) return (q * 2 + 1) & 7;
    if (off < -35) return (q * 2 + 7) & 7;
    return q * 2;
}
static inline void ngStickPull(NgStick &s, double x, double y, double leash)      /* the centre follows the finger */
{
    double dx = x - s.ox, dy = y - s.oy, d = sqrt(dx * dx + dy * dy);
    if (d > leash) { s.ox += dx * (d - leash) / d; s.oy += dy * (d - leash) / d; }
}
/* cx, cy, r, rok: the drawn cross and its middle. leash, dead: the numbers for a finger beside the cross. Returns 1 while the finger means OK */
static inline int ngStickTouch(NgStick &s, double x, double y, double cx, double cy, double r, double rok, double leash, double dead)
{
    if (!s.on) {
        double dx = x - cx, dy = y - cy, d = sqrt(dx * dx + dy * dy);
        s.on = true; s.sec = -1; s.ox = s.lx = x; s.oy = s.ly = y; s.rest = false; s.ok = d <= rok; s.arm = s.ok || d <= r + 8;
        if (s.ok) return 1;
        if (s.arm) { s.rest = true; s.sec = ngStickLand(ngStickDeg(dx, -dy)); s.ox = cx; s.oy = cy; ngStickPull(s, x, y, 14); return 0; }
    }
    double dx = x - s.ox, dy = y - s.oy, d = sqrt(dx * dx + dy * dy);
    if (s.ok && d <= 16) return 1;
    s.ok = false;
    ngStickPull(s, x, y, s.arm ? 14 : leash);
    if (s.rest) {                                                  /* a finger that only trembles where it landed: one press, one step */
        if ((x - s.lx) * (x - s.lx) + (y - s.ly) * (y - s.ly) < 64) return 0;
        s.rest = false;
    }
    if (s.arm) {
        if (d < 4) { s.sec = -1; return 0; }
        int q = ngStickSector(ngStickDeg(dx, -dy), s.sec);
        s.sec = (d < 8 && q != s.sec) ? -1 : q;                    /* a finger that rolls back a little keeps its direction */
        return 0;
    }
    s.sec = d < dead ? -1 : ngStickSector(ngStickDeg(dx, -dy), s.sec);
    return 0;
}
#endif
