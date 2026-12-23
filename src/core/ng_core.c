// N-Gage layer core: utilities, EKA1 image loader, import binding, TRAP/Leave, cleanup stack, scheduler.
#include "ng.h"

volatile int ng_state = 0;
volatile u32 ng_frames = 0;
u32 ng_unimpl_hits = 0;
u32 ng_trace_pos = 0;
u32 ng_trace_buf[256];
u32 ng_cur_import = 0;
void **ng_import_table = 0;
char ng_gamedir[256];
char ng_appname[64];

// ------------------------------------------------------------------------------------------------ libc-ish
// ng-mem begin. 20.12: copy and fill by words (measured on the 808: byte loops were 20-50% of the core's instructions per frame).
// Results are the same as with the old byte loops, overlap included: ng_memcpy with dst inside [src, src+n) still copies
// forward byte by byte (the pattern repeats, some code counts on that); ng_memmove keeps the source intact. All word
// accesses are aligned; bytes outside dst are never written.
typedef u32 __attribute__((may_alias)) u32a;
typedef struct { u32 w[8]; } __attribute__((may_alias)) NgBlk;
#define NG_NOIDIOM __attribute__((optimize("no-tree-loop-distribute-patterns")))   /* never turn a loop back into a memcpy call */
NG_NOIDIOM static void copy_up(u8 *a, const u8 *b, u32 n)        // forward; safe unless a is inside (b, b+n)
{
    if (n >= 16) {
        while ((u32)(unsigned long)a & 3) { *a++ = *b++; n--; }
        u32 off = (u32)(unsigned long)b & 3;
        if (!off) {
            while (n >= 32) { __builtin_prefetch(b + 64); *(NgBlk *)a = *(const NgBlk *)b; a += 32; b += 32; n -= 32; }
            while (n >= 4) { *(u32a *)a = *(const u32a *)b; a += 4; b += 4; n -= 4; }
        } else {                                              // source not on a word boundary: join two aligned words (little-endian)
            const u32a *w = (const u32a *)(b - off); u32 lo = *w++, rs = off * 8, ls = 32 - rs;
            while (n >= 4) { u32 hi = *w++; *(u32a *)a = (lo >> rs) | (hi << ls); lo = hi; a += 4; b += 4; n -= 4; }
        }
    }
    while (n--) *a++ = *b++;
}
NG_NOIDIOM static void copy_down(u8 *a, const u8 *b, u32 n)      // backward, for a above b
{
    a += n; b += n;
    if (n >= 16 && !(((u32)(unsigned long)a ^ (u32)(unsigned long)b) & 3)) {
        while ((u32)(unsigned long)a & 3) { *--a = *--b; n--; }
        while (n >= 32) { a -= 32; b -= 32; n -= 32; NgBlk t = *(const NgBlk *)b; *(NgBlk *)a = t; }
        while (n >= 4) { a -= 4; b -= 4; n -= 4; *(u32a *)a = *(const u32a *)b; }
    }
    while (n--) *--a = *--b;
}
NG_NOIDIOM void *ng_memcpy(void *d, const void *s, u32 n)
{
    u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
    if (a > b && (u32)(a - b) < n) { while (n--) *a++ = *b++; } else copy_up(a, b, n);
    return d;
}
void *ng_memmove(void *d, const void *s, u32 n)
{
    u8 *a = (u8 *)d; const u8 *b = (const u8 *)s;
    if (a == b) return d;
    if (a > b && (u32)(a - b) < n) copy_down(a, b, n); else copy_up(a, b, n);
    return d;
}
NG_NOIDIOM void *ng_memset(void *d, int c, u32 n)
{
    u8 *a = (u8 *)d;
    if (n >= 16) {
        u32 v = (u8)c * 0x01010101u;
        while ((u32)(unsigned long)a & 3) { *a++ = (u8)c; n--; }
        NgBlk f = { { v, v, v, v, v, v, v, v } };
        while (n >= 32) { *(NgBlk *)a = f; a += 32; n -= 32; }
        while (n >= 4) { *(u32a *)a = v; a += 4; n -= 4; }
    }
    while (n--) *a++ = (u8)c;
    return d;
}
// ng-mem end
int ng_strlen(const char *s) { int n = 0; while (s[n]) n++; return n; }
int ng_strcmp(const char *a, const char *b) { while (*a && *a == *b) { a++; b++; } return (u8)*a - (u8)*b; }
static int lc(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
int ng_stricmp(const char *a, const char *b) { while (*a && lc(*a) == lc(*b)) { a++; b++; } return lc((u8)*a) - lc((u8)*b); }

static void outc(char **p, char *end, int c) { if (*p < end) *(*p)++ = (char)c; }
// one formatted field: sign/prefix, body, padding (flags '-', '0', width, precision as in C)
static void outfield(char **p, char *end, const char *pre, const char *body, int blen, int prec0, int width, int left, int zero)
{
    int plen = ng_strlen(pre), total = plen + prec0 + blen, i;
    if (!left && !zero) for (i = total; i < width; i++) outc(p, end, ' ');
    while (*pre) outc(p, end, *pre++);
    if (!left && zero) for (i = total; i < width; i++) outc(p, end, '0');
    for (i = 0; i < prec0; i++) outc(p, end, '0');
    for (i = 0; i < blen; i++) outc(p, end, body[i]);
    if (left) for (i = total; i < width; i++) outc(p, end, ' ');
}
static void outnum(char **p, char *end, u32 v, int base, int width, int zero, int neg, int upper)
{
    char t[16]; int n = 0, i; char r[16];
    do { int dg = v % base; t[n++] = (char)(dg < 10 ? '0' + dg : (upper ? 'A' : 'a') + dg - 10); v /= base; } while (v);
    for (i = 0; i < n; i++) r[i] = t[n - 1 - i];
    outfield(p, end, neg ? "-" : "", r, n, 0, width, 0, zero);
}
static int fmt_u64(char *r, unsigned long long v, int base, int upper)
{
    char t[24]; int n = 0, i;
    do { int dg = (int)(v % (unsigned)base); t[n++] = (char)(dg < 10 ? '0' + dg : (upper ? 'A' : 'a') + dg - 10); v /= (unsigned)base; } while (v);
    for (i = 0; i < n; i++) r[i] = t[n - 1 - i];
    return n;
}
int ng_vsnprintf(char *out, int size, const char *fmt, __builtin_va_list ap)
{
    char *p = out, *end = out + size - 1;
    for (; *fmt; fmt++) {
        if (*fmt != '%') { outc(&p, end, *fmt); continue; }
        const char *start = fmt++;
        int left = 0, zero = 0, plus = 0, space = 0, alt = 0, width = 0, prec = -1, lng = 0;
        for (;; fmt++) { if (*fmt == '-') left = 1; else if (*fmt == '0') zero = 1; else if (*fmt == '+') plus = 1; else if (*fmt == ' ') space = 1; else if (*fmt == '#') alt = 1; else break; }
        if (*fmt == '*') { width = __builtin_va_arg(ap, int); if (width < 0) { left = 1; width = -width; } fmt++; }
        else while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        if (*fmt == '.') { fmt++; prec = 0; if (*fmt == '*') { prec = __builtin_va_arg(ap, int); fmt++; } else while (*fmt >= '0' && *fmt <= '9') prec = prec * 10 + (*fmt++ - '0'); }
        for (;; fmt++) { if (*fmt == 'l') lng++; else if (*fmt == 'h' || *fmt == 'L' || *fmt == 'z' || *fmt == 'j' || *fmt == 't') { if (*fmt == 'L') lng = 2; } else break; }
        if (left) zero = 0;
        char r[64]; int n;
        switch (*fmt) {
        case 'd': case 'i': case 'u': case 'x': case 'X': case 'o': {
            unsigned long long v; int neg = 0, base = (*fmt == 'x' || *fmt == 'X') ? 16 : (*fmt == 'o' ? 8 : 10);
            if (*fmt == 'd' || *fmt == 'i') { long long sv = lng >= 2 ? __builtin_va_arg(ap, long long) : (long long)__builtin_va_arg(ap, int); if (sv < 0) { neg = 1; v = (unsigned long long)-sv; } else v = (unsigned long long)sv; }
            else v = lng >= 2 ? __builtin_va_arg(ap, unsigned long long) : (unsigned long long)__builtin_va_arg(ap, u32);
            n = (prec == 0 && v == 0) ? 0 : fmt_u64(r, v, base, *fmt == 'X');
            const char *pre = neg ? "-" : (plus && base == 10 && (*fmt == 'd' || *fmt == 'i') ? "+" : (space && (*fmt == 'd' || *fmt == 'i') ? " " : ""));
            if (alt && v && base == 16) pre = *fmt == 'X' ? "0X" : "0x";
            if (alt && base == 8 && (n == 0 || r[0] != '0')) pre = "0";
            if (prec >= 0) zero = 0;
            outfield(&p, end, pre, r, n, prec > n ? prec - n : 0, width, left, zero);
            break;
        }
        case 'p': n = fmt_u64(r, __builtin_va_arg(ap, u32), 16, 0); outfield(&p, end, "0x", r, n, n < 8 ? 8 - n : 0, width, left, 0); break;
        case 'c': r[0] = (char)__builtin_va_arg(ap, int); outfield(&p, end, "", r, 1, 0, width, left, 0); break;
        case 's': { const char *s = __builtin_va_arg(ap, const char *); if (!s) s = "(null)"; n = ng_strlen(s); if (prec >= 0 && n > prec) n = prec; outfield(&p, end, "", s, n, 0, width, left, 0); break; }
        case 'S': { const void *d = __builtin_va_arg(ap, const void *); char t[200]; if (d) d_to_utf8(d, t, sizeof(t)); else t[0] = 0;
                    n = ng_strlen(t); if (prec >= 0 && n > prec) n = prec; outfield(&p, end, "", t, n, 0, width, left, 0); break; }
        case 'f': case 'F': case 'e': case 'E': case 'g': case 'G': {
            double v = __builtin_va_arg(ap, double); int neg = v < 0, k; if (neg) v = -v;
            if (prec < 0) prec = 6; if (prec > 9) prec = 9;
            unsigned long long sc = 1; for (k = 0; k < prec; k++) sc *= 10;
            if (v > 1e18) v = 1e18;
            unsigned long long ip = (unsigned long long)v, fp = (unsigned long long)((v - (double)ip) * (double)sc + 0.5);
            if (fp >= sc) { ip++; fp -= sc; }
            n = fmt_u64(r, ip, 10, 0);
            if (prec > 0 || alt) { r[n++] = '.'; char f[24]; int fn = fmt_u64(f, fp, 10, 0); for (k = fn; k < prec; k++) r[n++] = '0'; for (k = 0; k < fn && prec; k++) r[n++] = f[k]; }
            outfield(&p, end, neg ? "-" : (plus ? "+" : (space ? " " : "")), r, n, 0, width, left, zero);
            break;
        }
        case 'n': { int *q = __builtin_va_arg(ap, int *); if (q) *q = (int)(p - out); break; }
        case '%': outc(&p, end, '%'); break;
        default: while (start <= fmt && *start) outc(&p, end, *start++); if (!*fmt) fmt--; break;
        }
    }
    *p = 0;
    return (int)(p - out);
}
int ng_snprintf(char *out, int size, const char *fmt, ...)
{
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int n = ng_vsnprintf(out, size, fmt, ap);
    __builtin_va_end(ap);
    return n;
}
void ng_log(const char *fmt, ...)
{
    char b[400];
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    ng_vsnprintf(b, sizeof(b), fmt, ap);
    __builtin_va_end(ap);
    host_log(b);
}
static void dump_trace(void)
{
    char b[400]; int n = 0, i;
    for (i = 0; i < 24; i++) {
        u32 idx = ng_trace_buf[(ng_trace_pos - i) & 255];
        const char *nm = ng_import_name(idx);
        n += ng_snprintf(b + n, sizeof(b) - n, "%s < ", nm ? nm : "?");
        if (n > 300) { host_log(b); n = 0; }
    }
    if (n) host_log(b);
}
void ng_dump_trace(void) { dump_trace(); }
static void dump_trace_more(void)
{
    // distinct imports among the last 256 calls
    char b[400]; int n = 0, i, j; u32 seen[256]; int ns = 0;
    for (i = 0; i < 256; i++) {
        u32 idx = ng_trace_buf[(ng_trace_pos - i) & 255];
        for (j = 0; j < ns; j++) if (seen[j] == idx) break;
        if (j < ns) continue;
        seen[ns++] = idx;
        const char *nm = ng_import_name(idx);
        n += ng_snprintf(b + n, sizeof(b) - n, "%s | ", nm ? nm : "?");
        if (n > 300) { host_log(b); n = 0; }
    }
    if (n) host_log(b);
}
void ng_fatal(const char *fmt, ...)
{
    char b[400];
    __builtin_va_list ap; __builtin_va_start(ap, fmt);
    int n = ng_snprintf(b, sizeof(b), "FATAL: ");
    ng_vsnprintf(b + n, sizeof(b) - n, fmt, ap);
    __builtin_va_end(ap);
    host_log(b);
    dump_trace();
    ng_state = 4;
    ng_sched_stop();
    ng_exit_all();
}

// zero-filled: on EKA1 most of a game's early allocations come from freshly committed heap pages, which the kernel zeroes,
// and games rely on it (Virtua Cop's TLS block: User::Alloc(0x160), field +0x5c never set, read as "not created yet").
// The PC stand's memory starts zeroed; the phone's malloc returns reused memory - that is why it crashed only on the phone.
// every block carries an 8-byte header {magic, size}: RHeap::AllocLen / User::AllocLen and ReAlloc need the size,
// and ng_free ignores pointers that are not ours (a game deleting a static object must not reach the host heap)
#define NG_BLK_MAGIC 0x4b4c4247u
static u32 g_heap_lo;
void *ng_heap_base(void) { return (void *)(g_heap_lo & ~0xfffffu); }      // RHeap::Base: games (Mophun) accept only pointers in [base, base + free]
static void *blk_new(u32 n)
{
    u32 *h = (u32 *)host_alloc((n ? n : 1) + 8);
    if (!h) { static int nf; if (nf++ < 20) { int m; void ng_fault_report(void *sp, int type); ng_log("ALLOC FAILED: %u bytes - who asked (type -1 = not a fault):", n); ng_fault_report(&m, -1); } return 0; }
    h[0] = NG_BLK_MAGIC; h[1] = n;
    if (!g_heap_lo || (u32)h < g_heap_lo) g_heap_lo = (u32)h;
    ng_memset(h + 2, 0, n ? n : 1);
    return h + 2;
}
void *ng_alloc(u32 n) { return blk_new(n); }
void *ng_allocz(u32 n) { return blk_new(n); }
u32 ng_msize(const void *p) { const u32 *h = (const u32 *)p - 2; return (p && h[0] == NG_BLK_MAGIC) ? h[1] : 0; }
void ng_free(void *p)
{
    u32 *h;
    if (!p) return;
    h = (u32 *)p - 2;
    if (h[0] != NG_BLK_MAGIC) { static int nb; if (nb++ < 10) ng_log("free of a block that is not ours: %p (ignored)", p); return; }
    h[0] = 0;
    host_free(h);
}
void *ng_new_cbase(u32 size) { void *p = ng_allocz(size); if (!p) ng_leave(KErrNoMemory); return p; }

// ------------------------------------------------------------------------------------------------ descriptors
int d_len(const void *d) { return (int)(*(const u32 *)d & 0x0fffffff); }
int d_type(const void *d) { return (int)(*(const u32 *)d >> 28); }
int d_max(const void *d)
{
    int t = d_type(d);
    if (t == 2 || t == 3 || t == 4) return ((const int *)d)[1];
    return d_len(d);
}
void *d_ptr(const void *d)
{
    const u32 *w = (const u32 *)d;
    switch (w[0] >> 28) {
    case 0: return (void *)(w + 1);
    case 1: return (void *)w[1];
    case 2: return (void *)w[2];
    case 3: return (void *)(w + 2);
    case 4: return (void *)(w[2] + 4);
    }
    ng_log("bad descriptor type %d at %p", (int)(w[0] >> 28), d);
    return (void *)(w + 1);
}
void d_setlen(void *d, int n)
{
    u32 *w = (u32 *)d;
    w[0] = (w[0] & 0xf0000000) | (u32)n;
    if ((w[0] >> 28) == 4) { u32 *h = (u32 *)w[2]; h[0] = (h[0] & 0xf0000000) | (u32)n; }
}
void d_to_utf8(const void *d16, char *out, int outsize)
{
    const u16 *s = (const u16 *)d_ptr(d16); int n = d_len(d16), i, o = 0;
    for (i = 0; i < n && o < outsize - 4; i++) {
        u32 c = s[i];
        if (c < 0x80) out[o++] = (char)c;
        else if (c < 0x800) { out[o++] = (char)(0xc0 | (c >> 6)); out[o++] = (char)(0x80 | (c & 63)); }
        else { out[o++] = (char)(0xe0 | (c >> 12)); out[o++] = (char)(0x80 | ((c >> 6) & 63)); out[o++] = (char)(0x80 | (c & 63)); }
    }
    out[o] = 0;
}
void d8_to_cstr(const void *d8, char *out, int outsize)
{
    const u8 *s = (const u8 *)d_ptr(d8); int n = d_len(d8), i;
    if (n > outsize - 1) n = outsize - 1;
    for (i = 0; i < n; i++) out[i] = (char)s[i];
    out[n] = 0;
}

// ------------------------------------------------------------------------------------------------ TRAP / Leave / cleanup stack
typedef struct TTrapOld { u32 state[16]; struct TTrapOld *next; int *result; void *handler; } TTrapOld;
static TTrapOld *g_trap_top = 0;

typedef struct { int kind; void *ptr; void *fn; } CleanupItem;   // kind 1 CBase*, 2 TAny* (free), 3 TCleanupItem
#define CLEANUP_MAX 512
static CleanupItem g_cleanup[CLEANUP_MAX];
static int g_cleanup_n = 0;

void ng_trap_push(TTrapOld *t, int *result)
{
    t->state[10] = (u32)g_cleanup_n;
    t->next = g_trap_top;
    t->result = result;
    t->handler = 0;
    if (result) *result = 0;
    g_trap_top = t;
}
void ng_UnTrap(void)
{
    if (g_trap_top) g_trap_top = g_trap_top->next;
}
static void cleanup_destroy(CleanupItem *it)
{
    if (it->kind == 1) { if (it->ptr) ((u32 (*)(void *, int))VFN(it->ptr, 0))(it->ptr, 3); }
    else if (it->kind == 2) ng_free(it->ptr);
    else if (it->kind == 3) { if (it->fn) ((void (*)(void *))it->fn)(it->ptr); }
}
void ng_leave(int code)
{
    TTrapOld *t = g_trap_top;
    if (!t) { host_log("LEAVE with no trap frame - cannot continue"); ng_state = 4; for (;;) host_wait_ms(1000); }
    if (code != -9999) { extern int ng_keylog; ng_log("leave %d (cleanup depth %d -> %d)", code, g_cleanup_n, (int)t->state[10]); if (ng_keylog) dump_trace(); }
    while (g_cleanup_n > (int)t->state[10]) {
        CleanupItem it = g_cleanup[--g_cleanup_n];
        if (code != -9999) cleanup_destroy(&it);
    }
    g_trap_top = t->next;
    if (t->result) *t->result = code;
    ng_trap_resume(t->state);
}
static int posts_fire(u32 now, u32 *next_wait);
int ng_thread_yield(void);
// leave the game for good: unwind to the outermost trap (the one ng_run installed), skipping the game's own TRAPs
void ng_exit_all(void)
{
    TTrapOld *t = g_trap_top;
    if (!t) { host_log("exit with no trap frame"); ng_state = 4; for (;;) host_wait_ms(1000); }
    while (t->next) t = t->next;
    g_cleanup_n = 0;
    g_trap_top = 0;
    if (t->result) *t->result = -9999;
    ng_trap_resume(t->state);
}
// User::WaitForRequest: let timers and callbacks run until the request completes
void ng_wait_request(int *status)
{
    int guard = 0;
    while (*status == KRequestPending && !host_quit() && guard++ < 200000) {
        u32 wait = 0xffffffff;
        if (!posts_fire(host_time_ms(), &wait)) { if (ng_thread_yield()) wait = 1; host_wait_ms(wait > 10 ? 10 : (wait ? wait : 1)); }
    }
    if (ng_cur_thread && host_quit()) ng_exit_all();
}
void ng_cleanup_push(int kind, void *ptr, void *fn)
{
    if (g_cleanup_n >= CLEANUP_MAX) ng_fatal("cleanup stack overflow");
    g_cleanup[g_cleanup_n].kind = kind; g_cleanup[g_cleanup_n].ptr = ptr; g_cleanup[g_cleanup_n].fn = fn;
    g_cleanup_n++;
}
void ng_cleanup_pop(int n, int destroy)
{
    while (n-- > 0) {
        if (g_cleanup_n <= 0) { ng_log("cleanup stack underflow"); return; }
        CleanupItem it = g_cleanup[--g_cleanup_n];
        if (destroy) cleanup_destroy(&it);
    }
}

int ng_call_trap(u32 *ret, void *fn, u32 a0, u32 a1, u32 a2, u32 a3)
{
    volatile TTrapOld t; volatile int err = 0; volatile u32 r = 0;
    if (ng_Trap((void *)&t, (int *)&err) == 0) {
        r = ((NgF)fn)(a0, a1, a2, a3);
        ng_UnTrap();
    }
    if (ret) *ret = r;
    return err;
}
u32 ng_vcall(void *obj, int slot, u32 a1, u32 a2, u32 a3) { return ((NgF)VFN(obj, slot))((u32)obj, a1, a2, a3); }
int ng_vcall_trap(u32 *ret, void *obj, int slot, u32 a1, u32 a2, u32 a3) { return ng_call_trap(ret, VFN(obj, slot), (u32)obj, a1, a2, a3); }

// ------------------------------------------------------------------------------------------------ native timers
#define POST_MAX 64
typedef struct { NgTimerFn fn; void *arg; u32 due; int used; int id; int owner; } Post;
int ng_cur_thread = 0;          // index of the running game thread (0 = the first one)
u32 ng_activity = 0;            // counts things that happened (callbacks, completed requests): a waiting thread sleeps only when nothing did
static Post g_posts[POST_MAX];
static int g_post_seq = 1;
static int g_sched_stop = 0;

int ng_post(NgTimerFn fn, void *arg, u32 delay_ms)
{
    int i;
    for (i = 0; i < POST_MAX; i++) if (!g_posts[i].used) {
        g_posts[i].used = 1; g_posts[i].fn = fn; g_posts[i].arg = arg; g_posts[i].due = host_time_ms() + delay_ms; g_posts[i].id = g_post_seq++; g_posts[i].owner = ng_cur_thread;
        return g_posts[i].id;
    }
    ng_log("ng_post: table full");
    return 0;
}
void ng_unpost(int id) { int i; for (i = 0; i < POST_MAX; i++) if (g_posts[i].used && g_posts[i].id == id) g_posts[i].used = 0; }
void ng_unpost_arg(void *arg) { int i; for (i = 0; i < POST_MAX; i++) if (g_posts[i].used && g_posts[i].arg == arg) g_posts[i].used = 0; }
static int posts_fire(u32 now, u32 *next_wait)
{
    int i, fired = 0; u32 best = 0xffffffff;
    for (i = 0; i < POST_MAX; i++) if (g_posts[i].used && g_posts[i].owner == ng_cur_thread) {       // a callback runs in the thread that asked for it
        s32 dt = (s32)(g_posts[i].due - now);
        if (dt <= 0) { Post p = g_posts[i]; g_posts[i].used = 0; p.fn(p.arg); fired++; ng_activity++; }
        else if ((u32)dt < best) best = (u32)dt;
    }
    *next_wait = best;
    return fired;
}
void ng_request_completed(int *status);
void ng_complete(int *status, int code) { if (status) { *status = code; ng_request_completed(status); } }

void ng_present_if_dirty(void);
// ------------------------------------------------------------------------------------------------ active scheduler
// Old CActive: { vptr, TRequestStatus iStatus(4), TBool iActive, TPriQueLink{next, prev, priority} }  = 24 bytes
typedef struct CActiveOld { void **vt; int iStatus; int iActive; void *next; void *prev; int prio; } CActiveOld;
#define ACT_MAX 128
static CActiveOld *g_act[ACT_MAX];
static int g_act_n = 0;

void ng_active_unawait(CActiveOld *a); int ng_thread_count(void);
void ng_active_add(CActiveOld *a)
{
    int i, pos;
    for (i = 0; i < g_act_n; i++) if (g_act[i] == a) return;
    if (g_act_n >= ACT_MAX) ng_fatal("too many active objects");
    pos = g_act_n;
    for (i = 0; i < g_act_n; i++) if (g_act[i]->prio < a->prio) { pos = i; break; }
    for (i = g_act_n; i > pos; i--) g_act[i] = g_act[i - 1];
    g_act[pos] = a; g_act_n++;
    a->next = a; a->prev = a;
}
void ng_active_deque(CActiveOld *a)
{
    int i, j;
    ng_active_unawait(a);
    for (i = 0; i < g_act_n; i++) if (g_act[i] == a) {
        for (j = i; j < g_act_n - 1; j++) g_act[j] = g_act[j + 1];
        g_act_n--; break;
    }
    a->next = 0; a->prev = 0;
}
void ng_sched_stop(void) { g_sched_stop = 1; }
// An active object the game arms (SetActive) while its iStatus is not KRequestPending has not been completed by anybody
// yet, unless that status was completed just before. The real scheduler would wait for the completion signal; here such
// an object is kept out of the run until its status is completed through one of our calls, becomes pending, or changes.
#define AW_MAX 32
static struct { CActiveOld *a; int armed; } g_await[AW_MAX];
static int *g_done_ring[16]; static u32 g_done_pos = 0;
static int await_find(const CActiveOld *a) { int i; for (i = 0; i < AW_MAX; i++) if (g_await[i].a == a) return i; return -1; }
void ng_active_unawait(CActiveOld *a) { int i = await_find(a); if (i >= 0) g_await[i].a = 0; }
void ng_request_completed(int *status)
{
    int i = await_find((CActiveOld *)((u8 *)status - 4));
    ng_activity++;
    if (i >= 0) { g_await[i].a = 0; return; }
    g_done_ring[g_done_pos++ & 15] = status;
}
void ng_active_armed(CActiveOld *a)
{
    int i;
    if (a->iStatus == KRequestPending) return;
    for (i = 0; i < 16; i++) if (g_done_ring[i] == &a->iStatus) { g_done_ring[i] = 0; return; }
    if (await_find(a) >= 0) return;
    for (i = 0; i < AW_MAX; i++) if (!g_await[i].a) { g_await[i].a = a; g_await[i].armed = a->iStatus; return; }
}
static int active_ready(CActiveOld *a)
{
    int i;
    if (!a->iActive || a->iStatus == KRequestPending) { if (a->iStatus == KRequestPending) ng_active_unawait(a); return 0; }
    i = await_find(a);
    if (i >= 0) { if (a->iStatus == g_await[i].armed) return 0; g_await[i].a = 0; }
    return 1;
}
void ng_await_reset(void) { ng_memset(g_await, 0, sizeof(g_await)); ng_memset(g_done_ring, 0, sizeof(g_done_ring)); }

static int run_one_active(void)
{
    int i;
    for (i = 0; i < g_act_n; i++) {
        CActiveOld *a = g_act[i];
        if (active_ready(a)) {
            u32 r; int k;
            a->iActive = 0;
            for (k = 0; k < 16; k++) if (g_done_ring[k] == &a->iStatus) g_done_ring[k] = 0;
            int err = ng_vcall_trap(&r, a, 2, 0, 0, 0);          // RunL
            if (err) {
                if (err == -9999) return 1;
                ng_log("RunL of %p left with %d", a, err);
                ng_vcall(a, 3, (u32)err, 0, 0);                   // RunError
            }
            return 1;
        }
    }
    return 0;
}
// pieces of the loop for a program that runs its own (User::WaitForAnyRequest / CActiveScheduler::RunIfReady)
int ng_pump(void)
{
    u32 wait = 0xffffffff; int scan, down, guard = 0;
    int did = posts_fire(host_time_ms(), &wait);
    while (!ng_cur_thread && guard++ < 8 && host_poll_key(&scan, &down)) { ng_fw_key(scan, down); did++; }
    if (host_quit()) { if (!ng_cur_thread) ng_log("host requested quit"); g_sched_stop = 1; ng_exit_all(); }
    ng_gfx_direct_tick();
    if (ng_thread_yield()) did++;
    return did;
}
int ng_any_active_ready(int minprio) { int i; for (i = 0; i < g_act_n; i++) if (g_act[i]->prio >= minprio && active_ready(g_act[i])) return 1; return 0; }
int ng_run_if_ready(int *err, int minprio)
{
    int i;
    for (i = 0; i < g_act_n; i++) {
        CActiveOld *a = g_act[i];
        if (a->prio >= minprio && active_ready(a)) {
            u32 r;
            a->iActive = 0;
            *err = ng_vcall_trap(&r, a, 2, 0, 0, 0);          // RunL
            if (*err == -9999) *err = 0;
            return 1;
        }
    }
    return 0;
}
void ng_active_clear(void) { g_act_n = 0; }
void ng_sched_loop(void)
{
    g_sched_stop = 0;
    while (!g_sched_stop && ng_state != 4) {
        u32 wait = 0xffffffff;
        int did = posts_fire(host_time_ms(), &wait);
        int scan, down, guard = 0;
        while (!ng_cur_thread && guard++ < 8 && host_poll_key(&scan, &down)) { ng_fw_key(scan, down); did++; }
        if (host_quit()) { if (!ng_cur_thread) ng_log("host requested quit"); break; }
        did += run_one_active();
        if (did) ng_activity++;
        if (did && ng_thread_count() > 1) ng_thread_yield();          // a busy thread must still let the others run
        if (did && !ng_cur_thread) { static u32 lastp = 0; u32 nowp = host_time_ms(); if (nowp - lastp >= 40) { lastp = nowp; ng_present_if_dirty(); } }      // a scheduler that is never idle still shows what was drawn
        if (!ng_cur_thread) ng_gfx_direct_tick();
        if (!did) {
            if (!ng_cur_thread) ng_present_if_dirty();
            { u32 a0 = ng_activity; if (ng_thread_yield() && ng_activity != a0) continue; }
            if (wait > 20) wait = 20;
            if (ng_thread_count() > 1 && wait > 2) wait = 2;
            host_wait_ms(wait ? wait : 1);
        }
    }
}

// ------------------------------------------------------------------------------------------------ game threads
// Threads the game creates run co-operatively on their own stacks inside the one host thread: a switch happens only
// where a thread waits (semaphore, timer, request, scheduler idle, frame presented). Each thread has what an EKA1 thread
// has of its own: trap frames, cleanup stack, active objects, timers/callbacks, DLL thread-local storage, request count.
#define NGT_MAX 12
#define NGT_STACK 0x40000
#define NGT_CLEAN 256
typedef struct {
    int state;                      // 0 free, 1 created (not resumed), 2 running, 3 suspended, 4 dead
    u32 sp; u8 *stack; void *fn; void *arg; char name[48]; int reason; int *logon; int logon_owner; int signals;
    TTrapOld *trap_top; int cleanup_n; CleanupItem cleanup[NGT_CLEAN]; CActiveOld *act[ACT_MAX]; int act_n; int sched_stop; u8 tls[200];
} NgThread;
static NgThread g_t[NGT_MAX];
static int g_t_live = 0;            // threads besides the first one that can run
extern void ng_ctx_switch(u32 *save_sp, u32 new_sp);
extern void ng_thread_boot(void);
extern void ng_tls_save(u8 *buf); extern void ng_tls_load(const u8 *buf);
void ng_threads_reset(void) { ng_memset(g_t, 0, sizeof(g_t)); g_t[0].state = 2; ng_cur_thread = 0; g_t_live = 0; }
int ng_thread_count(void) { return 1 + g_t_live; }
static void count_live(void) { int i; g_t_live = 0; for (i = 1; i < NGT_MAX; i++) if (g_t[i].state == 2) g_t_live++; }
static void switch_to(int n)
{
    NgThread *a = &g_t[ng_cur_thread], *b = &g_t[n];
    if (g_cleanup_n > NGT_CLEAN) ng_fatal("thread switch with %d cleanup items", g_cleanup_n);
    a->trap_top = g_trap_top; a->cleanup_n = g_cleanup_n; ng_memcpy(a->cleanup, g_cleanup, sizeof(CleanupItem) * (u32)g_cleanup_n);
    a->act_n = g_act_n; ng_memcpy(a->act, g_act, sizeof(CActiveOld *) * (u32)g_act_n); a->sched_stop = g_sched_stop; a->signals = ng_signals; ng_tls_save(a->tls);
    g_trap_top = b->trap_top; g_cleanup_n = b->cleanup_n; ng_memcpy(g_cleanup, b->cleanup, sizeof(CleanupItem) * (u32)b->cleanup_n);
    g_act_n = b->act_n; ng_memcpy(g_act, b->act, sizeof(CActiveOld *) * (u32)b->act_n); g_sched_stop = b->sched_stop; ng_signals = b->signals; ng_tls_load(b->tls);
    ng_cur_thread = n;
    ng_ctx_switch(&a->sp, b->sp);
}
// let the other threads run once; returns 0 when there is no other thread
int ng_thread_yield(void)
{
    int i, n;
    if (!g_t_live) return 0;
    for (i = 1; i < NGT_MAX; i++) { n = (ng_cur_thread + i) % NGT_MAX; if (g_t[n].state == 2) { switch_to(n); return 1; } }
    return 0;
}
// wait a little inside a blocking call (semaphore, mutex): other threads run meanwhile
void ng_thread_poll(void)
{
    if (ng_cur_thread && (host_quit() || ng_state >= 3)) ng_exit_all();
    u32 a0 = ng_activity;
    if (!ng_thread_yield() || ng_activity == a0) host_wait_ms(1);
}
void ng_sleep_ms(u32 ms)
{
    if (!g_t_live) { host_wait_ms(ms); return; }
    u32 end = host_time_ms() + ms;
    for (;;) {
        if (ng_cur_thread && (host_quit() || ng_state >= 3)) ng_exit_all();
        ng_thread_yield();
        s32 left = (s32)(end - host_time_ms());
        if (left <= 0) break;
        host_wait_ms(left > 2 ? 2 : (u32)left);
    }
}
void ng_thread_signal(int id) { ng_activity++; if (id == ng_cur_thread) ng_signals++; else if (id >= 0 && id < NGT_MAX) g_t[id].signals++; }
static void thread_end(int reason)
{
    NgThread *t = &g_t[ng_cur_thread]; int i;
    ng_log("thread %s ended, reason %d", t->name, reason);
    { extern int ng_keylog; if (ng_keylog) { dump_trace(); dump_trace_more(); } }
    t->reason = reason; t->state = 4; if (ng_cur_thread == ng_process_tid) ng_process_tid = 0;
    for (i = 0; i < POST_MAX; i++) if (g_posts[i].used && g_posts[i].owner == ng_cur_thread) g_posts[i].used = 0;
    g_act_n = 0; g_cleanup_n = 0; g_trap_top = 0;
    if (t->logon) { *t->logon = reason; ng_request_completed(t->logon); t->logon = 0; ng_thread_signal(t->logon_owner); }
    count_live();
    for (;;) { for (i = 1; i <= NGT_MAX; i++) { int n = (ng_cur_thread + i) % NGT_MAX; if (g_t[n].state == 2) switch_to(n); } }
}
void ng_thread_main(void)
{
    NgThread *t = &g_t[ng_cur_thread]; u32 r = 0;
    ng_log("thread %s started", t->name);
    int e = ng_call_trap(&r, t->fn, (u32)t->arg, 0, 0, 0);
    if (e == -9999) e = t->reason; else if (!e) e = (int)r;
    thread_end(e);
}
int ng_thread_create(void *fn, void *arg, const char *name)
{
    int i; u32 *sp;
    for (i = 1; i < NGT_MAX; i++) if (!g_t[i].state) break;
    if (i == NGT_MAX) for (i = 1; i < NGT_MAX; i++) if (g_t[i].state == 4) { ng_free(g_t[i].stack); break; }
    if (i == NGT_MAX) return 0;
    NgThread *t = &g_t[i];
    ng_memset(t, 0, sizeof(*t));
    t->stack = (u8 *)ng_allocz(NGT_STACK);      // zeroed: a fresh EKA1 stack is, and old code has uninitialised locals
    if (!t->stack) return 0;
    t->fn = fn; t->arg = arg; t->state = 1; ng_snprintf(t->name, sizeof(t->name), "%s", name);
    sp = (u32 *)((u32)(t->stack + NGT_STACK) & ~7u);
    sp -= 9; ng_memset(sp, 0, 36); sp[8] = (u32)&ng_thread_boot;      // r4-r11, lr as ng_ctx_switch pops them
    t->sp = (u32)sp;
    return i;
}
void ng_thread_set_arg(int id, void *arg) { if (id > 0 && id < NGT_MAX && g_t[id].state) g_t[id].arg = arg; }
void ng_thread_resume(int id) { if (id > 0 && id < NGT_MAX && (g_t[id].state == 1 || g_t[id].state == 3)) { g_t[id].state = 2; count_live(); } }
void ng_thread_suspend(int id) { if (id > 0 && id < NGT_MAX && g_t[id].state == 2 && id != ng_cur_thread) { g_t[id].state = 3; count_live(); } }
void ng_thread_kill(int id, int reason)
{
    if (id <= 0 || id >= NGT_MAX || !g_t[id].state || g_t[id].state == 4) return;
    if (id == ng_cur_thread) { g_t[id].reason = reason; ng_exit_all(); }
    g_t[id].state = 4; g_t[id].reason = reason; count_live();
    { int i; for (i = 0; i < POST_MAX; i++) if (g_posts[i].used && g_posts[i].owner == id) g_posts[i].used = 0; }
    if (g_t[id].logon) { *g_t[id].logon = reason; g_t[id].logon = 0; ng_thread_signal(g_t[id].logon_owner); }
}
int ng_thread_find(const char *name) { int i; for (i = 1; i < NGT_MAX; i++) if (g_t[i].state && g_t[i].state != 4 && !ng_stricmp(g_t[i].name, name)) return i; return 0; }
void ng_thread_set_reason(int r) { g_t[ng_cur_thread].reason = r; }
int ng_thread_state(int id) { return (id >= 0 && id < NGT_MAX) ? g_t[id].state : 0; }
int ng_thread_reason(int id) { return (id >= 0 && id < NGT_MAX) ? g_t[id].reason : 0; }
void ng_thread_logon(int id, int *status)
{
    if (id <= 0 || id >= NGT_MAX || !g_t[id].state || g_t[id].state == 4) { *status = (id > 0 && id < NGT_MAX) ? g_t[id].reason : 0; ng_request_completed(status); ng_signals++; return; }
    *status = KRequestPending; g_t[id].logon = status; g_t[id].logon_owner = ng_cur_thread;
}

// ------------------------------------------------------------------------------------------------ EKA1 image loader
// Several old images can be loaded: the game itself and old-ABI libraries shipped with it (or put into "_libs").
// Imports between old images are bound directly (old code calling old code needs no gate).
typedef struct { char dll[40]; u32 ord; const char *name; } ImpSlot;
#define SLOT_MAX 6144
#define IMG_MAX 12
typedef struct { char name[40]; u8 *code; u32 code_size, text_size, export_count; u32 *exports; u32 slot_base, nslots; u8 *file; u32 entry; u32 uid[3]; } Image;
static ImpSlot *g_slots = 0;
static u32 g_nslots = 0;
static Image g_img[IMG_MAX];
static int g_nimg = 0;
static char *g_names = 0;       // names database text (kept; slot names point into it)
static u32 names_len = 0;
static u32 g_dyn_unimpl = 0; static void **g_dyn_direct = 0; static u32 *g_dyn_slot = 0;
static u8 *g_chunk = 0;         // one executable chunk for all images
static u32 g_chunk_size = 0, g_chunk_used = 0;
int ng_load_libs = 1;

const char *ng_import_name(u32 idx)
{
    static char t[4][80]; static int k = 0;
    if (idx >= g_nslots) return 0;
    char *b = t[k++ & 3];
    ng_snprintf(b, 80, "%s@%u %s", g_slots[idx].dll, g_slots[idx].ord, g_slots[idx].name ? g_slots[idx].name : "?");
    return b;
}
u32 ng_code_off(u32 addr) { return (g_nimg && addr >= (u32)g_img[0].code && addr < (u32)g_img[0].code + g_img[0].code_size) ? addr - (u32)g_img[0].code : 0xffffffff; }

static u32 unimpl_seen[SLOT_MAX / 32];
static u32 unimpl_count[SLOT_MAX];
static u32 unimpl_common(u32 r0, int is_ctor)
{
    u32 idx = ng_cur_import;
    ng_unimpl_hits++;
    if (idx < SLOT_MAX) {
        unimpl_count[idx]++;
        if (!(unimpl_count[idx] & 255)) ng_sleep_ms(1);      // a game polling a missing function in a tight loop must not starve the interface thread
        if (!(unimpl_seen[idx >> 5] & (1u << (idx & 31)))) { unimpl_seen[idx >> 5] |= 1u << (idx & 31); ng_log("UNIMPL %s", ng_import_name(idx)); }
    }
    return is_ctor ? r0 : 0;
}
static u32 unimpl_stub(u32 r0) { return unimpl_common(r0, 0); }
static u32 unimpl_ctor(u32 r0) { return unimpl_common(r0, 1); }
// Unimplemented factories (X::NewL / NewLC): a null result crashes the game at the first use, so hand out an inert object
// whose virtuals all return 0. NewLC also leaves it on the cleanup stack, as the real one does.
void *ng_shim_new(int push);
static u32 unimpl_newl(u32 r0) { unimpl_common(r0, 0); return (u32)ng_shim_new(0); }
static u32 unimpl_newlc(u32 r0) { unimpl_common(r0, 0); return (u32)ng_shim_new(1); }
static void *unimpl_for(const char *n)
{
    if (n && n[0] == '_' && n[1] == '_' && n[2] >= '0' && n[2] <= '9') return (void *)unimpl_ctor;
    if (n && n[0] == 'N' && n[1] == 'e' && n[2] == 'w' && n[3] == 'L') {
        if (n[4] == '_' && n[5] == '_') return (void *)unimpl_newl;
        if (n[4] == 'C' && n[5] == '_' && n[6] == '_') return (void *)unimpl_newlc;
    }
    return (void *)unimpl_stub;
}
void ng_unimpl_report(void)
{
    u32 i, n = 0;
    for (i = 0; i < g_nslots && i < SLOT_MAX; i++) if (unimpl_seen[i >> 5] & (1u << (i & 31))) { n++; ng_log("  unimplemented: %s  x%u", ng_import_name(i), unimpl_count[i]); }
    ng_log("unimplemented imports hit: %u distinct, %u calls", n, ng_unimpl_hits);
}

static const NgImp *find_imp(const char *name)
{
    static const NgImp *tabs[8];
    int t; const NgImp *p;
    tabs[0] = ng_imps_euser; tabs[1] = ng_imps_fs; tabs[2] = ng_imps_fw; tabs[3] = ng_imps_gfx; tabs[4] = ng_imps_misc; tabs[5] = ng_imps_math; tabs[6] = ng_imps_zlib; tabs[7] = ng_imps_ws;
    for (t = 0; t < 8; t++) for (p = tabs[t]; p->name; p++) if (!ng_strcmp(p->name, name)) return p;
    return 0;
}

static u32 rd32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static u16 rd16(const u8 *p) { return (u16)(p[0] | (p[1] << 8)); }

static u8 *read_file(const char *path, u32 *size)
{
    int fd = host_fopen(path, 0);
    if (fd < 0) return 0;
    int n = host_fsize(fd);
    if (n < 0) { host_fclose(fd); return 0; }
    u8 *b = (u8 *)ng_alloc(n + 4);
    if (b) { int got = host_fread(fd, b, n); if (got != n) ng_log("short read of %s: %d of %d", path, got, n); b[n] = 0; }
    host_fclose(fd);
    if (size) *size = (u32)n;
    return b;
}
u8 *ng_read_file(const char *path, u32 *size) { return read_file(path, size); }

static void resolve_names(u32 from)
{
    // names db lines: "DLL ord name" (lines were split into C strings on the first pass)
    char *p = g_names, *end;
    if (!p) return;
    if (!names_len) { names_len = (u32)ng_strlen(p); { u32 k; for (k = 0; k < names_len; k++) if (p[k] == '\n' || p[k] == '\r') p[k] = 0; } }
    end = p + names_len;
    while (p < end) {
        char *dll = p; int ll = ng_strlen(p);
        char *e = p + ll;
        char *sp1 = dll; while (sp1 < e && *sp1 != ' ') sp1++;
        char *sp2 = sp1 + 1; while (sp2 < e && *sp2 != ' ') sp2++;
        if (sp1 < e && sp2 < e) {
            u32 ord = 0, i; char *q;
            for (q = sp1 + 1; q < sp2; q++) ord = ord * 10 + (u32)(*q - '0');
            u32 dl = (u32)(sp1 - dll);
            for (i = from; i < g_nslots; i++) {
                if (g_slots[i].ord == ord && !g_slots[i].name && (u32)ng_strlen(g_slots[i].dll) == dl) {
                    u32 k; int same = 1;
                    for (k = 0; k < dl; k++) if (g_slots[i].dll[k] != dll[k]) { same = 0; break; }
                    if (same) g_slots[i].name = sp2 + 1;
                }
            }
        }
        p = e + 1;
    }
}
// sorted line index of the names database, for single look-ups (libraries that bind their own imports at run time)
static char **g_lines = 0; static u32 g_nlines = 0;
static void build_line_index(void)
{
    char *p = g_names, *end; u32 n = 0;
    if (!p || g_lines) return;
    if (!names_len) resolve_names(g_nslots);
    end = p + names_len;
    while (p < end) { if (*p) n++; p += ng_strlen(p) + 1; }
    g_lines = (char **)ng_alloc(4 * (n + 1));
    if (!g_lines) return;
    p = g_names; n = 0;
    while (p < end) { if (*p) g_lines[n++] = p; p += ng_strlen(p) + 1; }
    g_nlines = n;
}
static int line_cmp(const char *line, const char *dll, u32 ord)
{
    u32 o = 0;
    while (*dll && *line == *dll) { line++; dll++; }
    if (*dll || *line != ' ') return (*dll ? ((u8)*line == ' ' ? -1 : (int)(u8)*line - (int)(u8)*dll) : 1);
    line++;
    while (*line >= '0' && *line <= '9') o = o * 10 + (u32)(*line++ - '0');
    return o < ord ? -1 : (o > ord ? 1 : 0);
}
static const char *find_name(const char *dll, u32 ord)
{
    int lo = 0, hi;
    build_line_index();
    hi = (int)g_nlines - 1;
    while (lo <= hi) {
        int mid = (lo + hi) / 2, c = line_cmp(g_lines[mid], dll, ord);
        if (c == 0) { const char *l = g_lines[mid]; while (*l && *l != ' ') l++; if (*l) l++; while (*l && *l != ' ') l++; return *l ? l + 1 : 0; }
        if (c < 0) lo = mid + 1; else hi = mid - 1;
    }
    return 0;
}
static Image *find_image(const char *dll) { int i; for (i = 0; i < g_nimg; i++) if (!ng_stricmp(g_img[i].name, dll)) return &g_img[i]; return 0; }
// DLL names we implement ourselves: never look for an old binary of these
static int is_system_dll(const char *n);
int ng_is_system_dll(const char *name) { return is_system_dll(name); }
static int is_system_dll(const char *n)
{
    static const char *sys[] = { "EUSER", "EFSRV", "CONE", "EIKCORE", "AVKON", "APPARC", "BAFL", "WS32", "FBSCLI", "BITGDI", "GDI", "ETEL", "HAL", "ESTLIB",
        "CHARCONV", "EIKCOCTL", "EIKDLG", "EIKCTL", "MEDIACLIENTAUDIOSTREAM", "MEDIACLIENTIMAGE", "MEDIACLIENTAUDIO", "MEDIACLIENT", "ESOCK", "SYSAGT", "ESTOR",
        "APGRFX", "COMMONUI", "BLUETOOTH", "BTDEVICE", "BTENG", "BTMANCLIENT", "SDPAGENT", "SDPDATABASE", "INSOCK", "C32", "EGUL", "FNTSTR", "ETEXT", "FORM",
        "SYSUTIL", "PLPVARIANT", "GAMECOMMS", "MSGS", "APMIME", "COMMONENGINE", "AKNNOTIFY", "EIKSRV", "GSMBAS", "FLOGGER", "EZLIB", "VIBRACTRL", 0 };
    int i;
    for (i = 0; sys[i]; i++) if (!ng_stricmp(sys[i], n)) return 1;
    return 0;
}

static Image *load_one(const char *path, const char *dllname, int depth)
{
    u32 fsize = 0, i;
    if (g_nimg >= IMG_MAX) { ng_log("too many images"); return 0; }
    u8 *f = read_file(path, &fsize);
    if (!f) return 0;
    if (fsize < 0x7c || rd32(f + 16) != 0x434f5045) { ng_log("%s: not an E32 image (size %u, words %x %x %x %x %x)", path, fsize, rd32(f), rd32(f + 4), rd32(f + 8), rd32(f + 12), rd32(f + 16)); ng_free(f); return 0; }
    u32 code_size = rd32(f + 0x30), data_size = rd32(f + 0x34), code_base = rd32(f + 0x4c);
    u32 dll_count = rd32(f + 0x54), export_off = rd32(f + 0x58), export_count = rd32(f + 0x5c), text_size = rd32(f + 0x60);
    u32 code_off = rd32(f + 0x64), import_off = rd32(f + 0x6c), reloc_off = rd32(f + 0x70);
    ng_log("image %s: code 0x%x text 0x%x data 0x%x base 0x%x dlls %u exports %u", path, code_size, text_size, data_size, code_base, dll_count, export_count);
    if (code_off != 0x7c || data_size) { ng_log("unsupported image layout (codeOffset 0x%x, dataSize 0x%x)", code_off, data_size); ng_free(f); return 0; }

    Image *im = &g_img[g_nimg++];
    ng_memset(im, 0, sizeof(*im));
    ng_snprintf(im->name, sizeof(im->name), "%s", dllname);
    im->file = f; im->code_size = code_size; im->text_size = text_size; im->export_count = export_count; im->entry = rd32(f + 0x48); im->uid[0] = rd32(f); im->uid[1] = rd32(f + 4); im->uid[2] = rd32(f + 8);
    im->exports = (u32 *)ng_alloc(4 * (export_count + 1));
    for (i = 0; i < export_count; i++) im->exports[i] = rd32(f + export_off + 4 * i);

    // imports
    u32 total = 0; const u8 *p = import_off ? f + import_off + 4 : 0;
    for (i = 0; p && i < dll_count; i++) { u32 n = rd32(p + 4); total += n; p += 8 + 4 * n; }
    if (g_nslots + total > SLOT_MAX) { ng_log("import table full"); return 0; }
    im->slot_base = g_nslots; im->nslots = total;
    p = import_off ? f + import_off + 4 : 0; total = 0;
    for (i = 0; p && i < dll_count; i++) {
        u32 name_off = rd32(p), n = rd32(p + 4), k, j;
        const char *nm = (const char *)(f + import_off + name_off);
        for (k = 0; k < n; k++) {
            ImpSlot *sl = &g_slots[im->slot_base + total++];
            ng_memset(sl, 0, sizeof(*sl));
            for (j = 0; j < 39 && nm[j] && nm[j] != '[' && nm[j] != '.' && nm[j] != '{'; j++) sl->dll[j] = (char)((nm[j] >= 'a' && nm[j] <= 'z') ? nm[j] - 32 : nm[j]);
            sl->dll[j] = 0;
            sl->ord = rd32(p + 8 + 4 * k);
        }
        p += 8 + 4 * n;
    }
    g_nslots += total;
    resolve_names(im->slot_base);

    // place: [code section][stubs 16 bytes per import]
    u32 need = ((code_size + 15) & ~15u) + 16 * im->nslots + 64;
    if (g_chunk_used + need > g_chunk_size) { ng_log("code chunk full (%u + %u > %u)", g_chunk_used, need, g_chunk_size); return 0; }
    u8 *code = g_chunk + g_chunk_used;
    g_chunk_used += (need + 0xfff) & ~0xfffu;
    ng_memcpy(code, f + code_off, code_size);
    im->code = code;
    u32 delta = (u32)code - code_base;
    u32 applied = 0, bad = 0;
    if (reloc_off) {
        u32 rsize = rd32(f + reloc_off);
        const u8 *r = f + reloc_off + 8, *rend = f + reloc_off + 8 + rsize;
        while (r + 8 <= rend) {
            u32 page = rd32(r), bsize = rd32(r + 4), k;
            if (bsize < 8) break;
            for (k = 8; k < bsize; k += 2) {
                u16 e = rd16(r + k); u32 type = e >> 12, off = page + (e & 0xfff);
                if (type == 0) continue;
                if (off + 4 > code_size) { bad++; continue; }
                u32 v = rd32(code + off);
                if (v >= code_base && v < code_base + code_size + 4) { v += delta; ng_memcpy(code + off, &v, 4); applied++; }
                else bad++;
            }
            r += bsize;
        }
    }
    ng_log("  loaded at %p, relocations applied %u skipped %u, %u imports", code, applied, bad, im->nslots);
    {   // The one game-specific patch allowed (owner decision, 19.12.2026), in memory only, the game files are not touched. Ashen, this
        // exact build (size and FNV-1a of the image): it clamps a table POINTER to 0x1000 (signed compare) where the index
        // was meant. On the phone the pointer is positive, the clamp fires and the third minute ends in a bad read.
        // Every further exception needs the owner's own approval.
        u32 h = 0x811c9dc5u, k;
        if (fsize == 999536) for (k = 0; k < fsize; k++) h = (h ^ f[k]) * 0x01000193u;
        u32 *w = (u32 *)(code + 0x8fec4);
        if (fsize == 999536 && h == 0x25041bu && code_size > 0x8fec8 && w[-1] == 0xe3590a01u && w[0] == 0xc3a09a01u) {
            w[0] = 0xe1a00000u;      // movgt sb, #0x1000 -> nop
            ng_log("  Ashen: table pointer clamp removed (in memory)");
        }
    }
    {   // "Arena" launcher (Civilization, Warhammer 40,000): maps its code chunk a second time at 0x52000000+ by writing the
        // kernel page directory through RDebug. We give it the chunk itself: the alias getter returns the address unchanged
        // and the 1 MB-offset mask is dropped, so the fake page-table walk (ng_euser.c, RDebug) yields the chunk address.
        u32 *w = (u32 *)code, n = code_size / 4, k, hits = 0;
        for (k = 0; k + 2 < n; k++) {
            if (w[k] == 0xe590000cu && w[k + 1] == 0xe2800452u && w[k + 2] == 0xe12fff1eu) { w[k + 1] = 0xe1a00000u; hits++; }
            if (w[k] == 0xe3c154ffu && w[k + 1] == 0xe3c5560fu) { w[k] = 0xe1a05001u; w[k + 1] = 0xe1a00000u; hits++; }
        }
        if (hits) ng_log("  Arena launcher: %u patches (code alias -> chunk itself)", hits);
    }

    // old-ABI libraries this image needs (the game's own folder first, then "_libs" next to the game folders)
    if (ng_load_libs && depth < 4) for (i = 0; i < im->nslots; i++) {
        const char *dn = g_slots[im->slot_base + i].dll;
        if (i && !ng_strcmp(dn, g_slots[im->slot_base + i - 1].dll)) continue;
        if (is_system_dll(dn) || find_image(dn)) continue;
        char lp[400];
        ng_snprintf(lp, sizeof(lp), "%s/%s.DLL", ng_gamedir, dn);
        if (!load_one(lp, dn, depth + 1)) { ng_snprintf(lp, sizeof(lp), "%s/bin/%s.DLL", ng_gamedir, dn); if (!load_one(lp, dn, depth + 1)) { ng_snprintf(lp, sizeof(lp), "%s/../_libs/%s.dll", ng_gamedir, dn); if (!load_one(lp, dn, depth + 1)) ng_log("  library %s: no old binary found - its imports are stubs", dn); } }
        im = &g_img[im - g_img];
    }
    return im;
}

static void bind_image(Image *im)
{
    u32 i, n_impl = 0, n_lib = 0;
    u32 *iat = (u32 *)(im->code + im->text_size);
    u32 *stubs = (u32 *)(im->code + ((im->code_size + 15) & ~15u));
    for (i = 0; i < im->nslots; i++) {
        u32 gi = im->slot_base + i;
        ImpSlot *sl = &g_slots[gi];
        char key[64];
        const NgImp *imp = 0;
        Image *lib = find_image(sl->dll);
        u32 *st = stubs + 4 * i;
        st[0] = 0xe59fc000;                 // ldr ip, [pc, #0]   -> index
        st[1] = 0xe59ff000;                 // ldr pc, [pc, #0]   -> gate
        st[2] = gi;
        st[3] = (u32)&ng_gate_common;
        if (lib && sl->ord >= 1 && sl->ord <= lib->export_count) { iat[i] = (u32)lib->code + lib->exports[sl->ord - 1]; n_lib++; continue; }
        ng_snprintf(key, sizeof(key), "%s@%u", sl->dll, sl->ord);
        imp = find_imp(key);
        if (!imp && sl->name) imp = find_imp(sl->name);
        if (imp) {
            n_impl++;
            ng_import_table[gi] = imp->fn;
            iat[i] = (imp->flags & 1) ? (u32)imp->fn : (u32)st;
        } else {
            int ctor = sl->name && sl->name[0] == '_' && sl->name[1] == '_' && sl->name[2] >= '0' && sl->name[2] <= '9';
            ng_import_table[gi] = unimpl_for(sl->name); (void)ctor;
            iat[i] = (u32)st;
        }
    }
    ng_log("imports of %s: %u slots, %u implemented, %u bound to old libraries, %u stubbed", im->name, im->nslots, n_impl, n_lib, im->nslots - n_impl - n_lib);
}

// executable memory for code the game loads by itself (RChunk::CreateLocalCode)
void *ng_exec_alloc(u32 size)
{
    size = (size + 0xfff) & ~0xfffu;
    if (!g_chunk || g_chunk_used + size > g_chunk_size) { ng_log("executable memory exhausted (%u + %u > %u)", g_chunk_used, size, g_chunk_size); return 0; }
    void *p = g_chunk + g_chunk_used;
    g_chunk_used += size;
    ng_memset(p, 0, size);
    return p;
}
// one import of a system DLL, bound at run time: returns the address old code may call
static u32 *g_dyn_stubs = 0; static u32 g_dyn_n = 0;
#define DYN_MAX 4096
void *ng_sys_import(const char *dll, u32 ord)
{
    u32 i; char key[64]; const NgImp *imp;
    for (i = 0; i < g_dyn_n; i++) { ImpSlot *d = &g_slots[g_dyn_slot[i]]; if (d->ord == ord && !ng_strcmp(d->dll, dll)) return g_dyn_direct[i] ? g_dyn_direct[i] : (void *)(g_dyn_stubs + 4 * i); }
    if (!g_dyn_stubs) {
        g_dyn_stubs = (u32 *)ng_exec_alloc(16 * DYN_MAX);
        g_dyn_direct = (void **)ng_allocz(4 * DYN_MAX);
        g_dyn_slot = (u32 *)ng_allocz(4 * DYN_MAX);
        if (!g_dyn_stubs || !g_dyn_direct || !g_dyn_slot) return 0;
    }
    if (g_dyn_n >= DYN_MAX || g_nslots >= SLOT_MAX) { ng_log("dynamic import table full"); return 0; }
    g_dyn_slot[g_dyn_n] = g_nslots;
    ImpSlot *sl = &g_slots[g_nslots];
    ng_memset(sl, 0, sizeof(*sl));
    ng_snprintf(sl->dll, sizeof(sl->dll), "%s", dll); sl->ord = ord; sl->name = find_name(dll, ord);
    ng_snprintf(key, sizeof(key), "%s@%u", dll, ord);
    imp = find_imp(key);
    if (!imp && sl->name) imp = find_imp(sl->name);
    u32 *st = g_dyn_stubs + 4 * g_dyn_n;
    st[0] = 0xe59fc000; st[1] = 0xe59ff000; st[2] = g_nslots; st[3] = (u32)&ng_gate_common;
    host_code_flush(st, 16);
    void *ret = st;
    if (imp) { ng_import_table[g_nslots] = imp->fn; if (imp->flags & 1) { g_dyn_direct[g_dyn_n] = imp->fn; ret = imp->fn; } }
    else {
        int ctor = sl->name && sl->name[0] == '_' && sl->name[1] == '_' && sl->name[2] >= '0' && sl->name[2] <= '9';
        ng_import_table[g_nslots] = unimpl_for(sl->name); (void)ctor;
        g_dyn_unimpl++;
        { extern int ng_keylog; if (ng_keylog) ng_log("  no code for %s@%u %s", dll, ord, sl->name ? sl->name : "?"); }
    }
    { extern int ng_keylog; if (ng_keylog) ng_log("DYN %p %s@%u %s", ret, dll, ord, sl->name ? sl->name : "?"); }
    g_nslots++; g_dyn_n++;
    return ret;
}
// called by the host from its exception handler: thread, last imports, and what on the stack looks like code addresses
void ng_fault_report(void *sp, int type)
{
    u32 *w = (u32 *)((u32)sp & ~3u); char b[400]; int n = 0, i, k;
    ng_log("FAULT type %d in game thread %d (%s); stack at %p", type, ng_cur_thread, ng_cur_thread ? g_t[ng_cur_thread].name : "first", sp);
    dump_trace();
    int lim = 400;
    if (ng_cur_thread && g_t[ng_cur_thread].stack) { u32 top = (u32)g_t[ng_cur_thread].stack + NGT_STACK; lim = ((u32)w < top) ? (int)((top - (u32)w) / 4) : 0; if (lim > 600) lim = 600; }
    else lim = 120;
    for (i = 0; i < lim && n < 340; i++) {
        u32 v = w[i];
        if (g_chunk && v >= (u32)g_chunk && v < (u32)g_chunk + g_chunk_used) {
            for (k = g_nimg - 1; k >= 0; k--) if (v >= (u32)g_img[k].code && v < (u32)g_img[k].code + g_img[k].code_size) break;
            if (k >= 0) n += ng_snprintf(b + n, sizeof(b) - (u32)n, "%s+%x ", g_img[k].name, v - (u32)g_img[k].code);
            else n += ng_snprintf(b + n, sizeof(b) - (u32)n, "code+%x ", v - (u32)g_chunk);
        }
    }
    b[n] = 0;
    ng_log("code addresses on the stack: %s", b);
    // raw words above the handler's frame: the kernel pushes the faulting context (TArmExcInfo: cpsr, fault address, r0..r15)
    // on this stack before it calls the user exception handler, so the faulting pc is among them even if it is in host code
    for (k = 0; k < 96; k += 8) ng_log("stack +%03x: %08x %08x %08x %08x %08x %08x %08x %08x", k * 4, w[k], w[k + 1], w[k + 2], w[k + 3], w[k + 4], w[k + 5], w[k + 6], w[k + 7]);
    ng_log("own code: ng_fault_report at %p, ng_log at %p (to map host-code addresses)", (void *)ng_fault_report, (void *)ng_log);
}
// called by the host with the dead game thread's registers (RThread::Context: r0..r15, then cpsr): each register that
// points into loaded code is printed as image+offset, so the faulting pc can be found in the game binary
void ng_fault_regs(const u32 *r, int n)
{
    char b[600]; int m = 0, i, k;
    for (i = 0; i < n && i < 17 && m < 560; i++) {
        u32 v = r[i];
        m += ng_snprintf(b + m, sizeof(b) - (u32)m, "%s%d=%08x", i == 16 ? "cpsr" : "r", i, v);
        if (g_chunk && v >= (u32)g_chunk && v < (u32)g_chunk + g_chunk_used) {
            for (k = g_nimg - 1; k >= 0; k--) if (v >= (u32)g_img[k].code && v < (u32)g_img[k].code + g_img[k].code_size) break;
            if (k >= 0) m += ng_snprintf(b + m, sizeof(b) - (u32)m, "(%s+%x)", g_img[k].name, v - (u32)g_img[k].code);
        }
        b[m++] = ' ';
    }
    b[m] = 0;
    ng_log("FAULT registers: %s", b);
}
void ng_dyn_report(void) { if (g_dyn_n) ng_log("imports bound at run time: %u, of them %u not implemented", g_dyn_n, g_dyn_unimpl); }

static int g_no_attach;
const u32 *ng_lib_uids(void *lib) { return ((Image *)lib)->uid; }
const char *ng_lib_name(void *lib) { return lib ? ((Image *)lib)->name : ""; }
void *ng_lib_load(const char *hostpath, const char *dllname)
{
    int first = g_nimg, i;
    Image *im = find_image(dllname);
    if (im) return im;
    im = load_one(hostpath, dllname, 1);
    if (!im) return 0;
    for (i = first; i < g_nimg; i++) bind_image(&g_img[i]);
    host_code_flush(g_chunk, g_chunk_used);
    // EKA1 calls E32Dll(EDllProcessAttach) of every library it loads, dependencies first. "Arena" games (Civilization,
    // Warhammer...) set up their globals (Dll::SetTls) there. Not for a program started as a thread (ng_exe_load).
    if (!g_no_attach) for (i = g_nimg - 1; i >= first; i--) if (g_img[i].file && rd32(g_img[i].file) == 0x10000079u) {
        u32 r = 0, r1 = 0; int e = ng_call_trap(&r, g_img[i].code + g_img[i].entry, 0, 0, 0, 0);       // EDllProcessAttach
        int e1 = ng_call_trap(&r1, g_img[i].code + g_img[i].entry, 1, 0, 0, 0);                        // EDllThreadAttach
        ng_log("E32Dll(attach) of %s -> %d/%d (leave %d/%d)", g_img[i].name, (int)r, (int)r1, e, e1);
    }
    for (i = first; i < g_nimg; i++) { ng_free(g_img[i].file); g_img[i].file = 0; }
    return im;
}
// a program (EXE) started by the game: returns its entry point
void *ng_exe_load(const char *hostpath, const char *name) { Image *im; g_no_attach = 1; im = (Image *)ng_lib_load(hostpath, name); g_no_attach = 0; return im ? (void *)(im->code + im->entry) : 0; }
void *ng_lib_lookup(void *lib, int ordinal)
{
    Image *im = (Image *)lib;
    if (!im || ordinal < 1 || (u32)ordinal > im->export_count) return 0;
    return im->code + im->exports[ordinal - 1];
}

static void *load_image(const char *path, const char *namesdb)
{
    int i;
    g_nimg = 0; g_nslots = 0; g_chunk_used = 0;
    // fresh tables for every run: the previous run's heap is gone
    g_slots = (ImpSlot *)ng_allocz(sizeof(ImpSlot) * SLOT_MAX);
    ng_import_table = (void **)ng_allocz(4 * SLOT_MAX);
    if (!g_slots || !ng_import_table) { ng_log("no memory for the import tables"); return 0; }
    g_names = (char *)read_file(namesdb, 0); names_len = 0;
    if (!g_names) ng_log("names db %s not found - imports will be anonymous", namesdb);
    g_chunk_size = 0xa00000; g_dyn_stubs = 0; g_dyn_n = 0; g_lines = 0; g_nlines = 0;
    g_chunk = (u8 *)host_code_alloc(g_chunk_size);
    if (!g_chunk) { ng_log("no executable memory (%u bytes)", g_chunk_size); return 0; }
    Image *im = load_one(path, "APP", 0);
    if (!im) { ng_log("cannot load %s", path); return 0; }
    for (i = 0; i < g_nimg; i++) bind_image(&g_img[i]);
    host_code_flush(g_chunk, g_chunk_used);
    for (i = 0; i < g_nimg; i++) { ng_free(g_img[i].file); g_img[i].file = 0; }
    if (!g_img[0].export_count) { ng_log("image has no exports"); return 0; }
    ng_log("NewApplication at code+0x%x", g_img[0].exports[0]);
    return g_img[0].code + g_img[0].exports[0];
}

char ng_next_app[200]; int ng_chained = 0;
extern void ng_map_utf8(const char *in, char *out, int outsize);
int ng_run(const char *gamedir, const char *appfile, const char *namesdb)
{
    volatile TTrapOld t; volatile int err = 0;
    char path[400];
    int i;
    ng_state = 1; ng_next_app[0] = 0; ng_chained = 0;
    ng_snprintf(ng_gamedir, sizeof(ng_gamedir), "%s", gamedir);
    // application name = file name without extension
    { const char *b = appfile; int n = 0; while (b[n] && b[n] != '.' && n < 60) { ng_appname[n] = b[n]; n++; } ng_appname[n] = 0; }
    ng_snprintf(path, sizeof(path), "%s/%s", gamedir, appfile);
    for (i = 0; i < POST_MAX; i++) g_posts[i].used = 0;
    { extern void ng_tls_reset(void); ng_tls_reset(); }      // a game started after another one in the same app process must not see its DLL TLS
    g_act_n = 0; g_cleanup_n = 0; g_trap_top = 0; ng_unimpl_hits = 0; ng_frames = 0;
    { void ng_euser_reset(void); ng_euser_reset(); ng_memset(unimpl_seen, 0, sizeof(unimpl_seen)); ng_memset(unimpl_count, 0, sizeof(unimpl_count)); }
    void *entry = load_image(path, namesdb);
    if (!entry) { ng_state = 4; return -1; }
    ng_gfx_init();
    if (ng_Trap((void *)&t, (int *)&err) == 0) {
        ng_state = 2;
        ng_fw_boot(entry);
        ng_UnTrap();
    }
    // a launcher application that started another application and left: the next one takes its place, the threads
    // (programs) it started keep running
    while (ng_next_app[0] && ng_state != 4 && !host_quit()) {
        char hp[400], nm[40]; int n = ng_strlen(ng_next_app), s0 = 0, k; Image *im;
        ng_map_utf8(ng_next_app, hp, sizeof(hp));
        for (i = 0; i < n; i++) if (ng_next_app[i] == 92 || ng_next_app[i] == '/') s0 = i + 1;
        for (k = 0; k < 39 && ng_next_app[s0 + k] && ng_next_app[s0 + k] != '.'; k++) nm[k] = ng_next_app[s0 + k];
        nm[k] = 0;
        ng_log("application %s takes over from the launcher", ng_next_app);
        ng_next_app[0] = 0;
        ng_snprintf(ng_appname, sizeof(ng_appname), "%s", nm);
        for (i = 0; i < POST_MAX; i++) if (g_posts[i].owner == 0) g_posts[i].used = 0;
        g_act_n = 0; g_cleanup_n = 0; g_trap_top = 0; g_sched_stop = 0; err = 0;
        im = (Image *)ng_lib_load(hp, "APP2");
        if (!im || !im->export_count) { ng_log("cannot load %s", hp); break; }
        ng_chained = 1;
        if (ng_Trap((void *)&t, (int *)&err) == 0) {
            ng_state = 2;
            ng_fw_boot(im->code + im->exports[0]);
            ng_UnTrap();
        }
    }
    ng_log("game ended, code %d", (int)err);
    { extern int ng_keylog; if (ng_keylog) { ng_log("last imports called (newest first):"); dump_trace(); dump_trace_more(); } }
    ng_unimpl_report();
    if (ng_state != 4) ng_state = 3;
    return err;
}
