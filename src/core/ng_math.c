// Floating point of the old ABI: soft-float helpers that lived in EUSER (libgcc of GCC 2.9x) and the Math class.
// The old compiler used the FPA word order for doubles: the most significant word comes first, in registers (r0 = high,
// r1 = low) and in memory. Everything here converts at the boundary and computes with the host compiler's doubles.
#include "ng.h"

typedef union { double d; u64 u; } DU;
typedef union { float f; u32 u; } FU;
static double mk(u32 hi, u32 lo) { DU x; x.u = ((u64)hi << 32) | lo; return x.d; }
static u64 ret(double d) { DU x; x.d = d; return ((u64)(u32)x.u << 32) | (u32)(x.u >> 32); }       // r0 = high word, r1 = low word
static double rdmem(const u32 *p) { return mk(p[0], p[1]); }
static void wrmem(u32 *p, double d) { DU x; x.d = d; p[0] = (u32)(x.u >> 32); p[1] = (u32)x.u; }
static float mkf(u32 v) { FU x; x.u = v; return x.f; }
static u32 retf(float f) { FU x; x.f = f; return x.u; }

static u64 e_adddf3(u32 ah, u32 al, u32 bh, u32 bl) { return ret(mk(ah, al) + mk(bh, bl)); }
static u64 e_subdf3(u32 ah, u32 al, u32 bh, u32 bl) { return ret(mk(ah, al) - mk(bh, bl)); }
static u64 e_muldf3(u32 ah, u32 al, u32 bh, u32 bl) { return ret(mk(ah, al) * mk(bh, bl)); }
static u64 e_divdf3(u32 ah, u32 al, u32 bh, u32 bl) { return ret(mk(ah, al) / mk(bh, bl)); }
static u64 e_negdf2(u32 ah, u32 al) { return ret(-mk(ah, al)); }
static u64 e_floatsidf(int v) { return ret((double)v); }
static int e_fixdfsi(u32 ah, u32 al) { return (int)mk(ah, al); }
static u32 e_fixunsdfsi(u32 ah, u32 al) { double d = mk(ah, al); return d <= 0 ? 0 : (u32)d; }
static int cmp(u32 ah, u32 al, u32 bh, u32 bl) { double a = mk(ah, al), b = mk(bh, bl); return a < b ? -1 : (a > b ? 1 : 0); }
static int e_eqdf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // 0 when equal
static int e_nedf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // non-zero when different
static int e_ltdf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // < 0 when a < b
static int e_ledf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // <= 0 when a <= b
static int e_gtdf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // > 0 when a > b
static int e_gedf2(u32 ah, u32 al, u32 bh, u32 bl) { return cmp(ah, al, bh, bl); }          // >= 0 when a >= b
static u64 e_extendsfdf2(u32 f) { return ret((double)mkf(f)); }
static u32 e_truncdfsf2(u32 ah, u32 al) { return retf((float)mk(ah, al)); }
static u32 e_addsf3(u32 a, u32 b) { return retf(mkf(a) + mkf(b)); }
static u32 e_subsf3(u32 a, u32 b) { return retf(mkf(a) - mkf(b)); }
static u32 e_mulsf3(u32 a, u32 b) { return retf(mkf(a) * mkf(b)); }
static u32 e_divsf3(u32 a, u32 b) { return retf(mkf(a) / mkf(b)); }
static u32 e_negsf2(u32 a) { return retf(-mkf(a)); }
static u32 e_floatsisf(int v) { return retf((float)v); }
static int e_fixsfsi(u32 a) { return (int)mkf(a); }
static int cmpf(u32 a, u32 b) { float x = mkf(a), y = mkf(b); return x < y ? -1 : (x > y ? 1 : 0); }

// ---------------------------------------------------------------- elementary functions (no libm in the core)
#define NG_PI 3.14159265358979323846
static double ng_floor(double x) { double t = (double)(s64)x; return (t > x) ? t - 1.0 : t; }
static double ng_sin(double x)
{
    double k = ng_floor(x / (2 * NG_PI) + 0.5);
    x -= k * 2 * NG_PI;                                   // -pi .. pi
    if (x > NG_PI / 2) x = NG_PI - x; else if (x < -NG_PI / 2) x = -NG_PI - x;
    double x2 = x * x, t = x, s = x; int i;
    for (i = 1; i <= 9; i++) { t = -t * x2 / ((2 * i) * (2 * i + 1)); s += t; }
    return s;
}
static double ng_cos(double x) { return ng_sin(x + NG_PI / 2); }
static double ng_sqrt(double x)
{
    if (x <= 0) return 0;
    double r = x > 1 ? x / 2 : 1.0; int i;
    for (i = 0; i < 40; i++) { double n = 0.5 * (r + x / r); if (n == r) break; r = n; }
    return r;
}
static double ng_atan(double x)
{
    int neg = x < 0, inv = 0, i; double r, x2, t, s;
    if (neg) x = -x;
    if (x > 1.0) { x = 1.0 / x; inv = 1; }
    // reduce further: atan(x) = pi/6 + atan((x*sqrt3 - 1) / (sqrt3 + x)) for x > tan(pi/12)
    int red = 0;
    if (x > 0.2679491924311227) { x = (x * 1.7320508075688772 - 1.0) / (1.7320508075688772 + x); red = 1; }
    x2 = x * x; t = x; s = x;
    for (i = 1; i <= 12; i++) { t = -t * x2; s += t / (2 * i + 1); }
    r = s + (red ? NG_PI / 6 : 0);
    if (inv) r = NG_PI / 2 - r;
    return neg ? -r : r;
}
static double ng_ln(double x)
{
    if (x <= 0) return -1e300;
    int e = 0, i; double y, y2, t, s;
    while (x > 1.5) { x /= 2; e++; }
    while (x < 0.75) { x *= 2; e--; }
    y = (x - 1) / (x + 1); y2 = y * y; t = y; s = y;
    for (i = 1; i <= 20; i++) { t *= y2; s += t / (2 * i + 1); }
    return 2 * s + e * 0.6931471805599453;
}
static double ng_exp(double x)
{
    if (x > 700) return 1e300; if (x < -700) return 0;
    int k = (int)ng_floor(x / 0.6931471805599453 + 0.5), i; double r = x - k * 0.6931471805599453, t = 1, s = 1;
    for (i = 1; i <= 18; i++) { t *= r / i; s += t; }
    while (k > 0) { s *= 2; k--; }
    while (k < 0) { s /= 2; k++; }
    return s;
}
static double ng_pow(double a, double b)
{
    if (b == 0) return 1;
    if (a == 0) return 0;
    if (b == ng_floor(b) && b > -64 && b < 64) { double r = 1; int n = (int)(b < 0 ? -b : b); while (n--) r *= a; return b < 0 ? 1 / r : r; }
    if (a < 0) return 0;
    return ng_exp(b * ng_ln(a));
}
static int e_Math_Sin(u32 *trg, const u32 *src) { wrmem(trg, ng_sin(rdmem(src))); return 0; }
static int e_Math_Cos(u32 *trg, const u32 *src) { wrmem(trg, ng_cos(rdmem(src))); return 0; }
static int e_Math_Tan(u32 *trg, const u32 *src) { double c = ng_cos(rdmem(src)); wrmem(trg, c == 0 ? 1e300 : ng_sin(rdmem(src)) / c); return 0; }
static int e_Math_Sqrt(u32 *trg, const u32 *src) { double v = rdmem(src); if (v < 0) return KErrArgument; wrmem(trg, ng_sqrt(v)); return 0; }
static int e_Math_ATan(u32 *trg, const u32 *src) { wrmem(trg, ng_atan(rdmem(src))); return 0; }
static int e_Math_ATan2(u32 *trg, const u32 *y, const u32 *x)
{
    double yy = rdmem(y), xx = rdmem(x), r;
    if (xx == 0) r = yy > 0 ? NG_PI / 2 : (yy < 0 ? -NG_PI / 2 : 0);
    else { r = ng_atan(yy / xx); if (xx < 0) r += yy >= 0 ? NG_PI : -NG_PI; }
    wrmem(trg, r);
    return 0;
}
static int e_Math_ASin(u32 *trg, const u32 *src) { double v = rdmem(src); if (v > 1 || v < -1) return KErrArgument; wrmem(trg, v >= 1 ? NG_PI / 2 : (v <= -1 ? -NG_PI / 2 : ng_atan(v / ng_sqrt(1 - v * v)))); return 0; }
static int e_Math_ACos(u32 *trg, const u32 *src) { u32 t[2]; int r = e_Math_ASin(t, src); if (r) return r; wrmem(trg, NG_PI / 2 - rdmem(t)); return 0; }
static int e_Math_Pow(u32 *trg, const u32 *a, const u32 *b) { wrmem(trg, ng_pow(rdmem(a), rdmem(b))); return 0; }
static int e_Math_Exp(u32 *trg, const u32 *src) { wrmem(trg, ng_exp(rdmem(src))); return 0; }
static int e_Math_Ln(u32 *trg, const u32 *src) { wrmem(trg, ng_ln(rdmem(src))); return 0; }
static int e_Math_Log(u32 *trg, const u32 *src) { wrmem(trg, ng_ln(rdmem(src)) / 2.302585092994046); return 0; }
static int e_Math_Int(u32 *trg, const u32 *src) { double v = rdmem(src); wrmem(trg, v < 0 ? -ng_floor(-v) : ng_floor(v)); return 0; }
static int e_Math_Int32(int *trg, const u32 *src) { *trg = (int)rdmem(src); return 0; }
static int e_Math_Frac(u32 *trg, const u32 *src) { double v = rdmem(src), i = v < 0 ? -ng_floor(-v) : ng_floor(v); wrmem(trg, v - i); return 0; }
static int e_Math_Round(u32 *trg, const u32 *src, int places)
{
    double v = rdmem(src), m = 1; int i;
    for (i = 0; i < places; i++) m *= 10;
    wrmem(trg, ng_floor(v * m + 0.5) / m);
    return 0;
}

// C library maths (ESTLIB): doubles in the old word order, in r0:r1 / r2:r3
static u64 c_sin(u32 h, u32 l) { return ret(ng_sin(mk(h, l))); }
static u64 c_cos(u32 h, u32 l) { return ret(ng_cos(mk(h, l))); }
static u64 c_tan(u32 h, u32 l) { double c = ng_cos(mk(h, l)); return ret(c == 0 ? 1e300 : ng_sin(mk(h, l)) / c); }
static u64 c_sqrt(u32 h, u32 l) { return ret(ng_sqrt(mk(h, l))); }
static u64 c_atan(u32 h, u32 l) { return ret(ng_atan(mk(h, l))); }
static u64 c_atan2(u32 yh, u32 yl, u32 xh, u32 xl)
{
    double y = mk(yh, yl), x = mk(xh, xl), r;
    if (x == 0) r = y > 0 ? NG_PI / 2 : (y < 0 ? -NG_PI / 2 : 0);
    else { r = ng_atan(y / x); if (x < 0) r += y >= 0 ? NG_PI : -NG_PI; }
    return ret(r);
}
static u64 c_pow(u32 ah, u32 al, u32 bh, u32 bl) { return ret(ng_pow(mk(ah, al), mk(bh, bl))); }
static u64 c_exp(u32 h, u32 l) { return ret(ng_exp(mk(h, l))); }
static u64 c_log(u32 h, u32 l) { return ret(ng_ln(mk(h, l))); }
static u64 c_floor(u32 h, u32 l) { return ret(ng_floor(mk(h, l))); }
static u64 c_ceil(u32 h, u32 l) { double v = mk(h, l), f = ng_floor(v); return ret(f == v ? f : f + 1); }
static u64 c_fabs(u32 h, u32 l) { double v = mk(h, l); return ret(v < 0 ? -v : v); }
static u64 c_fmod(u32 ah, u32 al, u32 bh, u32 bl) { double a = mk(ah, al), b = mk(bh, bl); if (b == 0) return ret(0); double q = a / b; q = q < 0 ? -ng_floor(-q) : ng_floor(q); return ret(a - q * b); }

// TRealX: only ever touched through imports, so it simply holds a double (first 8 bytes, host order)
static u32 *e_TRealX_def(u32 *t) { DU x; x.d = 0; ng_memcpy(t, &x, 8); t[2] = 0; return t; }
static u32 *e_TRealX_d(u32 *t, u32 hi, u32 lo) { DU x; x.d = mk(hi, lo); ng_memcpy(t, &x, 8); t[2] = 0; return t; }
static u32 *e_TRealX_f(u32 *t, u32 f) { DU x; x.d = (double)mkf(f); ng_memcpy(t, &x, 8); t[2] = 0; return t; }
static u32 *e_TRealX_i(u32 *t, int v) { DU x; x.d = (double)v; ng_memcpy(t, &x, 8); t[2] = 0; return t; }
static double rx(const u32 *t) { DU x; ng_memcpy(&x, t, 8); return x.d; }
static u32 e_TRealX_opUi(const u32 *t) { double d = rx(t); return d <= 0 ? 0 : (u32)d; }
static int e_TRealX_opi(const u32 *t) { return (int)rx(t); }
static u64 e_TRealX_opd(const u32 *t) { return ret(rx(t)); }

#define I(n, f) { n, (void *)f, 0 }
const NgImp ng_imps_math[] = {
    I("__6TRealX", e_TRealX_def), I("__6TRealXd", e_TRealX_d), I("__6TRealXi", e_TRealX_i), I("__6TRealXf", e_TRealX_f), I("__opUi__6TRealX", e_TRealX_opUi), I("__opi__6TRealX", e_TRealX_opi), I("__opd__6TRealX", e_TRealX_opd),
    I("sin", c_sin), I("cos", c_cos), I("tan", c_tan), I("sqrt", c_sqrt), I("atan", c_atan), I("atan2", c_atan2), I("pow", c_pow), I("exp", c_exp),
    I("log", c_log), I("floor", c_floor), I("ceil", c_ceil), I("fabs", c_fabs), I("fmod", c_fmod),
    I("__adddf3", e_adddf3), I("__subdf3", e_subdf3), I("__muldf3", e_muldf3), I("__divdf3", e_divdf3), I("__negdf2", e_negdf2),
    I("__floatsidf", e_floatsidf), I("__fixdfsi", e_fixdfsi), I("__fixunsdfsi", e_fixunsdfsi),
    I("__eqdf2", e_eqdf2), I("__nedf2", e_nedf2), I("__ltdf2", e_ltdf2), I("__ledf2", e_ledf2), I("__gtdf2", e_gtdf2), I("__gedf2", e_gedf2),
    I("__extendsfdf2", e_extendsfdf2), I("__truncdfsf2", e_truncdfsf2),
    I("__addsf3", e_addsf3), I("__subsf3", e_subsf3), I("__mulsf3", e_mulsf3), I("__divsf3", e_divsf3), I("__negsf2", e_negsf2),
    I("__floatsisf", e_floatsisf), I("__fixsfsi", e_fixsfsi),
    I("__eqsf2", cmpf), I("__nesf2", cmpf), I("__ltsf2", cmpf), I("__lesf2", cmpf), I("__gtsf2", cmpf), I("__gesf2", cmpf),
    I("Sin__4MathRdRCd", e_Math_Sin), I("Cos__4MathRdRCd", e_Math_Cos), I("Tan__4MathRdRCd", e_Math_Tan), I("Sqrt__4MathRdRCd", e_Math_Sqrt),
    I("ATan__4MathRdRCd", e_Math_ATan), I("ATan__4MathRdRCdT2", e_Math_ATan2), I("ASin__4MathRdRCd", e_Math_ASin), I("ACos__4MathRdRCd", e_Math_ACos),
    I("Pow__4MathRdRCdT2", e_Math_Pow), I("Exp__4MathRdRCd", e_Math_Exp), I("Ln__4MathRdRCd", e_Math_Ln), I("Log__4MathRdRCd", e_Math_Log),
    I("Int__4MathRdRCd", e_Math_Int), I("Int__4MathRlRCd", e_Math_Int32), I("Frac__4MathRdRCd", e_Math_Frac), I("Round__4MathRdRCdi", e_Math_Round),
    { 0, 0, 0 }
};
