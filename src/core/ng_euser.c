// EUSER of Symbian OS 6.1 as the old GCC 2.9x ABI saw it - our own implementation.
#include "ng.h"

void ng_cleanup_push(int kind, void *ptr, void *fn);
void ng_cleanup_pop(int n, int destroy);
void ng_active_add(void *a);
void ng_active_deque(void *a);
void ng_dump_trace(void);

typedef struct CActiveOld { void **vt; int iStatus; int iActive; void *next; void *prev; int prio; } CActiveOld;
typedef struct { CActiveOld a; int iTimer; } CTimerOld;
typedef struct { CTimerOld t; int iInterval; void *cbFn; void *cbPtr; } CPeriodicOld;

// ---------------------------------------------------------------- memory
static void *e_memset(void *p, int c, u32 n) { return ng_memset(p, c, n); }
static void *e_memcpy(void *d, const void *s, u32 n) { return ng_memmove(d, s, n); }
static void *e_newL(u32 size) { return ng_new_cbase(size); }
static void *e_nw_cbase(u32 size) { return ng_allocz(size); }
static void *e_AllocL(int size) { void *p = ng_alloc((u32)size); if (!p) ng_leave(KErrNoMemory); return p; }
static void *e_UserAllocLC(int n) { void *p = e_AllocL(n); ng_cleanup_push(2, p, 0); return p; }
static void *e_Alloc(int size) { return ng_alloc((u32)size); }
static void *e_AllocZL(int size) { return ng_new_cbase((u32)size); }
static void e_Free(void *p) { ng_free(p); }
static void *e_builtin_new(u32 size) { return ng_alloc(size); }
static void e_builtin_delete(void *p) { ng_free(p); }
static void *e_Mem_Copy(void *d, const void *s, int n) { ng_memmove(d, s, (u32)n); return (u8 *)d + n; }
static void e_Mem_FillZ(void *d, int n) { ng_memset(d, 0, (u32)n); }
static void e_Mem_Fill(void *d, int n, u32 ch) { ng_memset(d, (int)ch, (u32)n); }
static void *e_Mem_Move(void *d, const void *s, int n) { ng_memmove(d, s, (u32)n); return (u8 *)d + n; }
static int e_Mem_Compare8(const u8 *a, int al, const u8 *b, int bl)
{
    int n = al < bl ? al : bl, i;
    for (i = 0; i < n; i++) if (a[i] != b[i]) return (int)a[i] - (int)b[i];
    return al - bl;
}
static void *e_ReAlloc(void *p, int n) { u32 o = ng_msize(p); void *q = ng_alloc((u32)n); if (q && p) { ng_memcpy(q, p, o < (u32)n ? o : (u32)n); ng_free(p); } return q; }
static void *e_ReAllocL(void *p, int n) { void *q = e_ReAlloc(p, n); if (!q && n) ng_leave(KErrNoMemory); return q; }
// RHeap stand-in: every heap object maps to the one layer heap
static u32 g_fake_heap[32];
static void *e_UserHeap_ChunkHeap(const void *name, int mn, int mx, int grow) { (void)name; (void)mn; (void)mx; (void)grow; return g_fake_heap; }
static void *e_Heap_self(void) { return g_fake_heap; }
static void *e_RHeap_Alloc(void *h, int n) { (void)h; return ng_alloc((u32)n); }
static void e_RHeap_Free(void *h, void *p) { (void)h; ng_free(p); }
static void *e_RHeap_ReAlloc(void *h, void *p, int n, int mode) { (void)h; (void)mode; return e_ReAlloc(p, n); }
static int e_RHeap_zero(void *h) { (void)h; return 0; }
static void *e_RHeap_AllocL(void *h, int n) { (void)h; void *p = ng_alloc((u32)n); if (!p) ng_leave(KErrNoMemory); return p; }
static void *e_RHeap_AllocLC(void *h, int n) { void *p = e_RHeap_AllocL(h, n); ng_cleanup_push(2, p, 0); return p; }
static int e_RHeap_AllocLen(void *h, const void *p) { (void)h; return (int)ng_msize(p); }
static void *e_RHeap_Base(const void *h) { (void)h; return ng_heap_base(); }
static int e_User_AllocLen(const void *p) { return (int)ng_msize(p); }

// ---------------------------------------------------------------- arithmetic helpers of the old libgcc
static int e_divsi3(int a, int b) { if (!b) return 0; return a / b; }
static int e_modsi3(int a, int b) { if (!b) return 0; return a % b; }
static u32 e_udivsi3(u32 a, u32 b) { if (!b) return 0; return a / b; }
static long long e_divdi3(long long a, long long b) { return b ? a / b : 0; }
static long long e_moddi3(long long a, long long b) { return b ? a % b : 0; }
static unsigned long long e_udivdi3(unsigned long long a, unsigned long long b) { return b ? a / b : 0; }
static unsigned long long e_umoddi3(unsigned long long a, unsigned long long b) { return b ? a % b : 0; }
static u32 e_umodsi3(u32 a, u32 b) { if (!b) return 0; return a % b; }

// ---------------------------------------------------------------- leave / cleanup
static void e_Leave(int code) { ng_leave(code); }
static int e_LeaveIfError(int code) { if (code < 0) ng_leave(code); return code; }
static void *e_LeaveIfNull(void *p) { if (!p) ng_leave(KErrNoMemory); return p; }
static void e_LeaveNoMemory(void) { ng_leave(KErrNoMemory); }
static void e_PushL_CBase(void *p) { ng_cleanup_push(1, p, 0); }
static void e_PushL_TAny(void *p) { ng_cleanup_push(2, p, 0); }
static void e_PushL_Item(void *fn, void *ptr) { ng_cleanup_push(3, ptr, fn); }
static void e_Pop(void) { ng_cleanup_pop(1, 0); }
static void e_PopN(int n) { ng_cleanup_pop(n, 0); }
static void e_PopAndDestroy(void) { ng_cleanup_pop(1, 1); }
static void e_PopAndDestroyN(int n) { ng_cleanup_pop(n, 1); }
static void e_Panic(const void *cat, int reason) { ng_fatal("User::Panic %S %d", cat, reason); }
static void e_RThread_Panic(void *t, const void *cat, int reason) { (void)t; ng_fatal("RThread::Panic %S %d", cat, reason); }
static void e_pure_virtual(void) { ng_fatal("__pure_virtual called"); }
static void e_Invariant(void) { ng_fatal("User::Invariant"); }

// ---------------------------------------------------------------- CBase / CActive / timers
static void *e_CBase_ctor(void *t) { return t; }
static void *e_CBase_dtor(void *t, int flags) { if (flags & 1) ng_free(t); return t; }
static void *vt_CBase[] = { 0, 0, e_CBase_dtor };

static int e_RunError(void *t, int err) { (void)t; return err; }
static void *e_CActive_dtor(CActiveOld *a, int flags);
static void *vt_CActive[] = { 0, 0, e_CActive_dtor, e_pure_virtual, e_pure_virtual, e_RunError };
static void *e_CActive_ctor(CActiveOld *a, int prio)
{
    a->vt = vt_CActive; a->iStatus = 0; a->iActive = 0; a->next = 0; a->prev = 0; a->prio = prio;
    return a;
}
static void e_CActive_Cancel(CActiveOld *a)
{
    if (a->iActive) {
        ng_vcall(a, 1, 0, 0, 0);          // DoCancel
        if (a->iStatus == KRequestPending) a->iStatus = KErrCancel;
        a->iActive = 0;
    }
}
static void e_CActive_Deque(CActiveOld *a) { e_CActive_Cancel(a); ng_active_deque(a); }
static void *e_CActive_dtor(CActiveOld *a, int flags)
{
    a->vt = vt_CActive;
    ng_active_deque(a);
    if (flags & 1) ng_free(a);
    return a;
}
static void e_CActive_SetActive(CActiveOld *a) { extern void ng_active_armed(CActiveOld *a); a->iActive = 1; ng_active_armed(a); }
static void e_CActive_SetPriority(CActiveOld *a, int prio)
{
    a->prio = prio;
    if (a->next) { ng_active_deque(a); ng_active_add(a); }
}
static void e_Sched_Add(CActiveOld *a) { ng_active_add(a); }
static void e_Sched_Start(void) { ng_log("CActiveScheduler::Start (nested)"); ng_sched_loop(); }
static void e_Sched_Stop(void) { ng_sched_stop(); }
static void e_RequestComplete(int **status, int reason) { if (*status) { **status = reason; ng_request_completed(*status); *status = 0; ng_signals++; } }

// RTimer: handle = 0x54000000 | index
#define TMR_MAX 64
typedef struct { int used; int *status; int post; } Tmr;
static Tmr g_tmr[TMR_MAX];
void ng_euser_reset2(void);
void ng_euser_reset(void) { ng_memset(g_tmr, 0, sizeof(g_tmr)); ng_euser_reset2(); }
static void tmr_fire(void *arg) { Tmr *t = (Tmr *)arg; t->post = 0; if (t->status) { *t->status = KErrNone; ng_request_completed(t->status); t->status = 0; ng_signals++; } }
static int e_RTimer_CreateLocal(int *h)
{
    int i;
    for (i = 1; i < TMR_MAX; i++) if (!g_tmr[i].used) { g_tmr[i].used = 1; g_tmr[i].status = 0; g_tmr[i].post = 0; *h = 0x54000000 | i; return 0; }
    return KErrNoMemory;
}
static Tmr *tmr_of(int h) { int i = h & 0xffffff; if ((h >> 24) != 0x54 || i <= 0 || i >= TMR_MAX || !g_tmr[i].used) return 0; return &g_tmr[i]; }
static void e_RTimer_Cancel(int *h)
{
    Tmr *t = tmr_of(*h);
    if (!t) return;
    if (t->post) { ng_unpost(t->post); t->post = 0; }
    if (t->status) { *t->status = KErrCancel; ng_request_completed(t->status); t->status = 0; }
}
static void e_RTimer_After(int *h, int *status, int us)
{
    Tmr *t = tmr_of(*h);
    *status = KRequestPending;
    if (!t) { *status = KErrGeneral; ng_request_completed(status); return; }
    if (t->post) ng_unpost(t->post);
    t->status = status;
    if (us < 0) us = 0;
    t->post = ng_post(tmr_fire, t, (u32)((us + 999) / 1000));
}
static void e_RTimer_Lock(int *h, int *status, int lock) { (void)lock; e_RTimer_After(h, status, 1000000 / 12); }
static void e_RHandle_Close(int *h)
{
    Tmr *t = tmr_of(*h);
    if (t) { e_RTimer_Cancel(h); t->used = 0; }
    { void ng_chunk_close(int hh); ng_chunk_close(*h); { void ng_lock_close(int hh2); ng_lock_close(*h); } }
    *h = 0;
}

static void e_CTimer_DoCancel(CTimerOld *t) { e_RTimer_Cancel(&t->iTimer); }
static void *e_CTimer_dtor(CTimerOld *t, int flags);
static void *vt_CTimer[] = { 0, 0, e_CTimer_dtor, e_CTimer_DoCancel, e_pure_virtual, e_RunError };
static void *e_CTimer_ctor(CTimerOld *t, int prio) { e_CActive_ctor(&t->a, prio); t->a.vt = vt_CTimer; t->iTimer = 0; return t; }
static void e_CTimer_ConstructL(CTimerOld *t) { if (e_RTimer_CreateLocal(&t->iTimer)) ng_leave(KErrNoMemory); }
static void *e_CTimer_dtor(CTimerOld *t, int flags)
{
    t->a.vt = vt_CTimer;
    e_CActive_Cancel(&t->a);
    e_RHandle_Close(&t->iTimer);
    return e_CActive_dtor(&t->a, flags);
}
static void e_CTimer_After(CTimerOld *t, int us) { e_RTimer_After(&t->iTimer, &t->a.iStatus, us); t->a.iActive = 1; }

static void e_CPeriodic_RunL(CPeriodicOld *p)
{
    e_CTimer_After(&p->t, p->iInterval);
    if (p->cbFn) ((int (*)(void *))p->cbFn)(p->cbPtr);
}
static void *e_CPeriodic_dtor(CPeriodicOld *p, int flags) { return e_CTimer_dtor(&p->t, flags); }
static void *vt_CPeriodic[] = { 0, 0, e_CPeriodic_dtor, e_CTimer_DoCancel, e_CPeriodic_RunL, e_RunError };
static void *e_CPeriodic_NewL(int prio)
{
    CPeriodicOld *p = (CPeriodicOld *)ng_new_cbase(sizeof(CPeriodicOld));
    e_CTimer_ctor(&p->t, prio);
    p->t.a.vt = vt_CPeriodic;
    e_CTimer_ConstructL(&p->t);
    ng_active_add(&p->t.a);
    return p;
}
static void e_CPeriodic_Start(CPeriodicOld *p, int delay, int interval, void *fn, void *ptr)
{
    p->iInterval = interval; p->cbFn = fn; p->cbPtr = ptr;
    e_CTimer_After(&p->t, delay);
}

// CIdle: { CActive(24), TCallBack{fn, ptr} }: runs the callback whenever nothing else is ready, until it returns 0
typedef struct { CActiveOld a; void *cbFn; void *cbPtr; } CIdleOld;
static void e_CIdle_RunL(CIdleOld *p)
{
    if (p->cbFn && ((int (*)(void *))p->cbFn)(p->cbPtr)) { p->a.iStatus = KErrNone; p->a.iActive = 1; }
}
static void e_CIdle_DoCancel(CIdleOld *p) { (void)p; }
static void *e_CIdle_dtor(CIdleOld *p, int flags) { p->a.iActive = 0; return e_CActive_dtor(&p->a, flags); }
static void *vt_CIdle[] = { 0, 0, e_CIdle_dtor, e_CIdle_DoCancel, e_CIdle_RunL, e_RunError };
static void *e_CIdle_NewL(int prio)
{
    CIdleOld *p = (CIdleOld *)ng_new_cbase(sizeof(CIdleOld));
    e_CActive_ctor(&p->a, prio);
    p->a.vt = vt_CIdle;
    ng_active_add(&p->a);
    return p;
}
static void e_CIdle_Start(CIdleOld *p, void *fn, void *ptr) { p->cbFn = fn; p->cbPtr = ptr; p->a.iStatus = KErrNone; p->a.iActive = 1; }

// ---------------------------------------------------------------- time
static void e_After(int us) { if (!ng_cur_thread) ng_gfx_direct_tick(); if (us > 0) ng_sleep_ms((u32)((us + 999) / 1000)); else ng_thread_yield(); }
static u32 e_TickCount(void) { return (u32)(((u64)host_time_ms() * 64) / 1000); }
static void e_ResetInactivityTime(void) {}
static int e_InactivityTime(void) { return 0; }
#define EPOCH_1970_US 62168256000000000ULL      // microseconds from 0 AD (Symbian TTime origin) to 1970-01-01
static void e_HomeTime(u64 *t) { static u32 n = 0; u32 lo, hi; host_wall(&lo, &hi); *t = (((u64)hi << 32) | lo) + EPOCH_1970_US; if (!(++n & 63)) ng_sleep_ms(1); }      // a loop that only watches the clock must let time and the other threads move
static void e_MicroSecondsFrom(s64 *ret, const s64 *t, u32 lo, u32 hi) { *ret = *t - (s64)(((u64)hi << 32) | lo); }
static int e_SecondsFrom(const s64 *t, u32 lo, u32 hi, int *secs) { s64 d = *t - (s64)(((u64)hi << 32) | lo); *secs = (int)(d / 1000000); return 0; }
static s64 *e_TTime_apl64(s64 *t, u32 lo, u32 hi) { *t += (s64)(((u64)hi << 32) | lo); return t; }
static s64 *e_TTime_apl32(s64 *t, int us) { *t += us; return t; }
static s64 *e_TTime_ami32(s64 *t, int us) { *t -= us; return t; }
static void e_TTime_pl64(s64 *ret, const s64 *t, u32 lo, u32 hi) { *ret = *t + (s64)(((u64)hi << 32) | lo); }
static void e_TTime_pl32(s64 *ret, const s64 *t, int us) { *ret = *t + us; }

// ---------------------------------------------------------------- TInt64 (a class of two words in 6.1)
static s64 *e_TInt64_int(s64 *t, int v) { *t = v; return t; }
static s64 *e_TInt64_uint(s64 *t, u32 v) { *t = v; return t; }
static s64 *e_TInt64_def(s64 *t) { *t = 0; return t; }
static int e_TInt64_GetTInt(const s64 *t) { return (int)*t; }
static void e_TInt64_dv(s64 *ret, const s64 *a, const s64 *b) { *ret = *b ? *a / *b : 0; }
static void e_TInt64_ml(s64 *ret, const s64 *a, const s64 *b) { *ret = *a * *b; }
static void e_TInt64_ls(s64 *ret, const s64 *a, int n) { *ret = (s64)((unsigned long long)*a << (n & 63)); }
static void e_TInt64_pl(s64 *ret, const s64 *a, const s64 *b) { *ret = *a + *b; }
static void e_TInt64_mi(s64 *ret, const s64 *a, const s64 *b) { *ret = *a - *b; }
static void e_TInt64_md(s64 *ret, const s64 *a, const s64 *b) { *ret = *b ? *a % *b : 0; }
static s64 *e_TInt64_apl(s64 *a, const s64 *b) { *a += *b; return a; }
static s64 *e_TInt64_ami(s64 *a, const s64 *b) { *a -= *b; return a; }
static s64 *e_TInt64_aml(s64 *a, const s64 *b) { *a *= *b; return a; }
static s64 *e_TInt64_adv(s64 *a, const s64 *b) { if (*b) *a /= *b; return a; }
static int e_TInt64_eq(const s64 *a, const s64 *b) { return *a == *b; }
static int e_TInt64_ne(const s64 *a, const s64 *b) { return *a != *b; }
static int e_TInt64_ge(const s64 *a, const s64 *b) { return *a >= *b; }
static int e_TInt64_gt(const s64 *a, const s64 *b) { return *a > *b; }
static int e_TInt64_le(const s64 *a, const s64 *b) { return *a <= *b; }
static int e_TInt64_lt(const s64 *a, const s64 *b) { return *a < *b; }
static int e_Math_Rand(s64 *seed)
{
    u64 s = (u64)*seed;
    s = s * 214013ULL + 2531011ULL;
    *seed = (s64)s;
    return (int)((s >> 16) & 0x7fffffff);
}
static u32 e_Math_Random(void) { static u32 s = 0x12345; s = s * 1664525u + 1013904223u; return s; }
static int e_TUid_ne(const int *a, const int *b) { return *a != *b; }
static int e_TUid_eq(const int *a, const int *b) { return *a == *b; }

// ---------------------------------------------------------------- geometry
static TRect *e_TRect_def(TRect *r) { r->x0 = r->y0 = r->x1 = r->y1 = 0; return r; }
static TRect *e_TRect_size(TRect *r, const TSize *s) { r->x0 = r->y0 = 0; r->x1 = s->w; r->y1 = s->h; return r; }
static TRect *e_TRect_ps(TRect *r, const TPoint *p, const TSize *s) { r->x0 = p->x; r->y0 = p->y; r->x1 = p->x + s->w; r->y1 = p->y + s->h; return r; }
static TRect *e_TRect_pp(TRect *r, const TPoint *a, const TPoint *b) { r->x0 = a->x; r->y0 = a->y; r->x1 = b->x; r->y1 = b->y; return r; }
static TRect *e_TRect_4(TRect *r, int a, int b, int c, int d) { r->x0 = a; r->y0 = b; r->x1 = c; r->y1 = d; return r; }
static void e_TRect_SetRect_ps(TRect *r, const TPoint *p, const TSize *s) { e_TRect_ps(r, p, s); }
static void e_TRect_SetRect_pp(TRect *r, const TPoint *a, const TPoint *b) { e_TRect_pp(r, a, b); }
static void e_TRect_SetRect_4(TRect *r, int a, int b, int c, int d) { e_TRect_4(r, a, b, c, d); }
static void e_TRect_Move(TRect *r, int dx, int dy) { r->x0 += dx; r->x1 += dx; r->y0 += dy; r->y1 += dy; }
static void e_TRect_MoveP(TRect *r, const TPoint *p) { e_TRect_Move(r, p->x, p->y); }
static int e_TRect_IsEmpty(const TRect *r) { return r->x0 >= r->x1 || r->y0 >= r->y1; }
static int e_TRect_Intersects(const TRect *a, const TRect *b)
{
    if (e_TRect_IsEmpty(a) || e_TRect_IsEmpty(b)) return 0;
    return !(a->x1 <= b->x0 || a->y1 <= b->y0 || a->x0 >= b->x1 || a->y0 >= b->y1);
}
static void e_TRect_Intersection(TRect *a, const TRect *b)
{
    if (b->x0 > a->x0) a->x0 = b->x0; if (b->y0 > a->y0) a->y0 = b->y0;
    if (b->x1 < a->x1) a->x1 = b->x1; if (b->y1 < a->y1) a->y1 = b->y1;
    if (e_TRect_IsEmpty(a)) e_TRect_def(a);
}
static void e_TRect_BoundingRect(TRect *a, const TRect *b)
{
    if (b->x0 < a->x0) a->x0 = b->x0; if (b->y0 < a->y0) a->y0 = b->y0;
    if (b->x1 > a->x1) a->x1 = b->x1; if (b->y1 > a->y1) a->y1 = b->y1;
}
static void e_TRect_Size(TSize *ret, const TRect *r) { ret->w = r->x1 - r->x0; ret->h = r->y1 - r->y0; }
static int e_TRect_Width(const TRect *r) { return r->x1 - r->x0; }
static int e_TRect_Height(const TRect *r) { return r->y1 - r->y0; }
static int e_TRect_Contains(const TRect *r, const TPoint *p) { return p->x >= r->x0 && p->x < r->x1 && p->y >= r->y0 && p->y < r->y1; }
static void e_TRect_Shrink(TRect *r, int dx, int dy) { r->x0 += dx; r->x1 -= dx; r->y0 += dy; r->y1 -= dy; }
static void e_TRect_Grow(TRect *r, int dx, int dy) { e_TRect_Shrink(r, -dx, -dy); }
static void e_TPoint_SetXY(TPoint *p, int x, int y) { p->x = x; p->y = y; }
static TPoint *e_TPoint_apl(TPoint *p, const TPoint *q) { p->x += q->x; p->y += q->y; return p; }
static TPoint *e_TPoint_ami(TPoint *p, const TPoint *q) { p->x -= q->x; p->y -= q->y; return p; }
static void e_TPoint_pl(TPoint *ret, const TPoint *p, const TPoint *q) { ret->x = p->x + q->x; ret->y = p->y + q->y; }
static void e_TPoint_mi(TPoint *ret, const TPoint *p, const TPoint *q) { ret->x = p->x - q->x; ret->y = p->y - q->y; }
static int e_TPoint_eq(const TPoint *p, const TPoint *q) { return p->x == q->x && p->y == q->y; }
static int e_TPoint_ne(const TPoint *p, const TPoint *q) { return !(p->x == q->x && p->y == q->y); }
static void e_TSize_SetSize(TSize *s, int w, int h) { s->w = w; s->h = h; }
static int e_TSize_eq(const TSize *p, const TSize *q) { return p->w == q->w && p->h == q->h; }
static int e_TSize_ne(const TSize *p, const TSize *q) { return !(p->w == q->w && p->h == q->h); }

// ---------------------------------------------------------------- descriptors
static u32 *e_TPtrC16_def(u32 *t) { t[0] = 1u << 28; t[1] = 0; return t; }
static u32 *e_TPtrC16_z(u32 *t, const u16 *s) { int n = 0; while (s[n]) n++; t[0] = (1u << 28) | (u32)n; t[1] = (u32)s; return t; }
static u32 *e_TPtrC_pl(u32 *t, const void *s, int n) { t[0] = (1u << 28) | (u32)n; t[1] = (u32)s; return t; }
static u32 *e_TPtrC_des(u32 *t, const void *d) { t[0] = (1u << 28) | (u32)d_len(d); t[1] = (u32)d_ptr(d); return t; }
static u32 *e_TPtrC8_z(u32 *t, const u8 *s) { int n = 0; while (s[n]) n++; t[0] = (1u << 28) | (u32)n; t[1] = (u32)s; return t; }
static void e_TPtrC_Set_pl(u32 *t, const void *s, int n) { e_TPtrC_pl(t, s, n); }
static void e_TPtrC_Set_des(u32 *t, const void *d) { e_TPtrC_des(t, d); }
static u32 *e_TPtr_pm(u32 *t, void *p, int max) { t[0] = 2u << 28; t[1] = (u32)max; t[2] = (u32)p; return t; }
static u32 *e_TPtr_plm(u32 *t, void *p, int len, int max) { t[0] = (2u << 28) | (u32)len; t[1] = (u32)max; t[2] = (u32)p; return t; }
static void e_TPtr_Set_plm(u32 *t, void *p, int len, int max) { e_TPtr_plm(t, p, len, max); }
static void e_TPtr_Set_ptr(u32 *t, const u32 *o) { t[0] = o[0]; t[1] = o[1]; t[2] = o[2]; }
static u32 *e_TBufBase_max(u32 *t, int max) { t[0] = 3u << 28; t[1] = (u32)max; return t; }
static u32 *e_TBufBase_lenmax(u32 *t, int len, int max) { t[0] = (3u << 28) | (u32)len; t[1] = (u32)max; return t; }
static void copy8(void *t, const u8 *s, int n)
{
    if (n > d_max(t)) { ng_log("TDes8 overflow %d > %d", n, d_max(t)); n = d_max(t); }
    ng_memmove(d_ptr(t), s, (u32)n); d_setlen(t, n);
}
static void copy16(void *t, const u16 *s, int n)
{
    if (n > d_max(t)) { ng_log("TDes16 overflow %d > %d", n, d_max(t)); n = d_max(t); }
    ng_memmove(d_ptr(t), s, (u32)n * 2); d_setlen(t, n);
}
static u32 *e_TBufBase8_des(u32 *t, const void *d, int max) { e_TBufBase_max(t, max); copy8(t, (const u8 *)d_ptr(d), d_len(d)); return t; }
static u32 *e_TBufBase16_des(u32 *t, const void *d, int max) { e_TBufBase_max(t, max); copy16(t, (const u16 *)d_ptr(d), d_len(d)); return t; }
static u32 *e_TBufBase8_z(u32 *t, const u8 *s, int max) { int n = 0; while (s[n]) n++; e_TBufBase_max(t, max); copy8(t, s, n); return t; }
static u32 *e_TBufBase16_z(u32 *t, const u16 *s, int max) { int n = 0; while (s[n]) n++; e_TBufBase_max(t, max); copy16(t, s, n); return t; }
// TBufCBase (TBufC / HBufC): length word + inline data
static u32 *e_TBufCBase_def(u32 *t) { t[0] = 0; return t; }
static u32 *e_TBufCBase16_z(u32 *t, const u16 *s, int max) { int n = 0; while (s[n]) n++; if (n > max) n = max; t[0] = (u32)n; ng_memmove(t + 1, s, (u32)n * 2); return t; }
static u32 *e_TBufCBase16_des(u32 *t, const void *d, int max) { int n = d_len(d); if (n > max) n = max; ng_memmove(t + 1, d_ptr(d), (u32)n * 2); t[0] = (u32)n; return t; }
static u32 *e_TBufCBase8_des(u32 *t, const void *d, int max) { int n = d_len(d); if (n > max) n = max; ng_memmove(t + 1, d_ptr(d), (u32)n); t[0] = (u32)n; return t; }
static void e_TBufCBase16_Copy(u32 *t, const void *d, int max) { e_TBufCBase16_des(t, d, max); }
static void e_TBufCBase8_Copy(u32 *t, const void *d, int max) { e_TBufCBase8_des(t, d, max); }
static void e_TBufCBase_DoDes(u32 *ret, u32 *t, int max) { ret[0] = (4u << 28) | (t[0] & 0x0fffffff); ret[1] = (u32)max; ret[2] = (u32)t; }

static const void *e_Des_Ptr(const void *d) { return d_ptr(d); }
static int e_Des_Length_dummy(const void *d) { return d_len(d); }
static const u8 *e_AtC8(const void *d, int i) { if (i < 0 || i >= d_len(d)) ng_fatal("TDesC8::AtC index %d of %d", i, d_len(d)); return (const u8 *)d_ptr(d) + i; }
static const u16 *e_AtC16(const void *d, int i) { if (i < 0 || i >= d_len(d)) ng_fatal("TDesC16::AtC index %d of %d", i, d_len(d)); return (const u16 *)d_ptr(d) + i; }
static int e_Compare8(const void *a, const void *b) { return e_Mem_Compare8((const u8 *)d_ptr(a), d_len(a), (const u8 *)d_ptr(b), d_len(b)); }
static int cmp16(const u16 *a, int al, const u16 *b, int bl, int fold)
{
    int n = al < bl ? al : bl, i;
    for (i = 0; i < n; i++) {
        int x = a[i], y = b[i];
        if (fold) { if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; }
        if (x != y) return x - y;
    }
    return al - bl;
}
static int e_Compare16(const void *a, const void *b) { return cmp16((const u16 *)d_ptr(a), d_len(a), (const u16 *)d_ptr(b), d_len(b), 0); }
static int e_CompareF16(const void *a, const void *b) { return cmp16((const u16 *)d_ptr(a), d_len(a), (const u16 *)d_ptr(b), d_len(b), 1); }
static int e_Find8(const void *a, const void *b)
{
    const u8 *s = (const u8 *)d_ptr(a), *p = (const u8 *)d_ptr(b); int n = d_len(a), m = d_len(b), i, j;
    for (i = 0; i + m <= n; i++) { for (j = 0; j < m && s[i + j] == p[j]; j++) {} if (j == m) return i; }
    return KErrNotFound;
}
static int find16(const void *a, const void *b, int fold)
{
    const u16 *s = (const u16 *)d_ptr(a), *p = (const u16 *)d_ptr(b); int n = d_len(a), m = d_len(b), i;
    for (i = 0; i + m <= n; i++) if (!cmp16(s + i, m, p, m, fold)) return i;
    return KErrNotFound;
}
static int e_Find16(const void *a, const void *b) { return find16(a, b, 0); }
static int e_FindF16(const void *a, const void *b) { return find16(a, b, 1); }
static int e_Locate16(const void *a, u32 ch) { const u16 *s = (const u16 *)d_ptr(a); int n = d_len(a), i; for (i = 0; i < n; i++) if (s[i] == ch) return i; return KErrNotFound; }
static int e_LocateReverse16(const void *a, u32 ch) { const u16 *s = (const u16 *)d_ptr(a); int i; for (i = d_len(a) - 1; i >= 0; i--) if (s[i] == ch) return i; return KErrNotFound; }
static int e_Locate8(const void *a, u32 ch) { const u8 *s = (const u8 *)d_ptr(a); int n = d_len(a), i; for (i = 0; i < n; i++) if (s[i] == ch) return i; return KErrNotFound; }
#define PTRC(p, n) ((u64)((1u << 28) | (u32)(n)) | ((u64)(u32)(p) << 32))      /* TPtrC is returned in r0:r1 by the old compiler */
static u64 e_Left8(const void *d, int n) { if (n > d_len(d)) n = d_len(d); return PTRC(d_ptr(d), n); }
static u64 e_Left16(const void *d, int n) { if (n > d_len(d)) n = d_len(d); return PTRC(d_ptr(d), n); }
static u64 e_Right8(const void *d, int n) { int l = d_len(d); if (n > l) n = l; return PTRC((u8 *)d_ptr(d) + (l - n), n); }
static u64 e_Right16(const void *d, int n) { int l = d_len(d); if (n > l) n = l; return PTRC((u16 *)d_ptr(d) + (l - n), n); }
static u64 e_Mid8(const void *d, int pos) { int l = d_len(d); if (pos > l) pos = l; return PTRC((u8 *)d_ptr(d) + pos, l - pos); }
static u64 e_Mid16(const void *d, int pos) { int l = d_len(d); if (pos > l) pos = l; return PTRC((u16 *)d_ptr(d) + pos, l - pos); }
static u64 e_Mid8n(const void *d, int pos, int n) { int l = d_len(d); if (pos > l) pos = l; if (n > l - pos) n = l - pos; return PTRC((u8 *)d_ptr(d) + pos, n); }
static u64 e_Mid16n(const void *d, int pos, int n) { int l = d_len(d); if (pos > l) pos = l; if (n > l - pos) n = l - pos; return PTRC((u16 *)d_ptr(d) + pos, n); }
static void *hbuf_new(int max, int width) { u32 *h = (u32 *)ng_alloc(4 + (u32)max * width + 4); if (h) h[0] = 0; return h; }
static void *e_HBufC16_New(int max) { return hbuf_new(max, 2); }
static void *e_HBufC16_NewL(int max) { void *h = hbuf_new(max, 2); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_HBufC16_NewLC(int max) { void *h = e_HBufC16_NewL(max); ng_cleanup_push(2, h, 0); return h; }
static void *e_HBufC8_New(int max) { return hbuf_new(max, 1); }
static void *e_HBufC8_NewL(int max) { void *h = hbuf_new(max, 1); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_HBufC8_NewLC(int max) { void *h = e_HBufC8_NewL(max); ng_cleanup_push(2, h, 0); return h; }
static void e_HBufC16_Des(u32 *ret, u32 *h) { ret[0] = (4u << 28) | (h[0] & 0x0fffffff); ret[1] = 0x7fffff; ret[2] = (u32)h; }
static void *e_Alloc16(const void *d) { int n = d_len(d); u32 *h = (u32 *)hbuf_new(n, 2); if (h) { h[0] = (u32)n; ng_memcpy(h + 1, d_ptr(d), (u32)n * 2); } return h; }
static void *e_AllocL16(const void *d) { void *h = e_Alloc16(d); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_AllocLC16(const void *d) { void *h = e_AllocL16(d); ng_cleanup_push(2, h, 0); return h; }
static void *e_Alloc8(const void *d) { int n = d_len(d); u32 *h = (u32 *)hbuf_new(n, 1); if (h) { h[0] = (u32)n; ng_memcpy(h + 1, d_ptr(d), (u32)n); } return h; }
static void *e_AllocL8(const void *d) { void *h = e_Alloc8(d); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_AllocLC8(const void *d) { void *h = e_AllocL8(d); ng_cleanup_push(2, h, 0); return h; }
static u32 *e_HBufC16_assign(u32 *h, const void *d) { int n = d_len(d); ng_memmove(h + 1, d_ptr(d), (u32)n * 2); h[0] = (u32)n; return h; }
static u32 *e_HBufC16_assign_z(u32 *h, const u16 *z) { int n = 0; while (z[n]) n++; ng_memmove(h + 1, z, (u32)n * 2); h[0] = (u32)n; return h; }

static void e_Copy8_8(void *t, const void *s) { copy8(t, (const u8 *)d_ptr(s), d_len(s)); }
static void e_Copy8_16(void *t, const void *s)
{
    const u16 *p = (const u16 *)d_ptr(s); int n = d_len(s), i; u8 *o = (u8 *)d_ptr(t);
    if (n > d_max(t)) n = d_max(t);
    for (i = 0; i < n; i++) o[i] = (u8)(p[i] > 255 ? 1 : p[i]);
    d_setlen(t, n);
}
static void e_Copy8_pl(void *t, const u8 *s, int n) { copy8(t, s, n); }
static void e_Copy8_z(void *t, const u8 *s) { int n = 0; while (s[n]) n++; copy8(t, s, n); }
static void e_Copy16_16(void *t, const void *s) { copy16(t, (const u16 *)d_ptr(s), d_len(s)); }
static void e_Copy16_8(void *t, const void *s)
{
    const u8 *p = (const u8 *)d_ptr(s); int n = d_len(s), i; u16 *o = (u16 *)d_ptr(t);
    if (n > d_max(t)) n = d_max(t);
    for (i = n - 1; i >= 0; i--) o[i] = p[i];
    d_setlen(t, n);
}
static void e_Copy16_pl(void *t, const u16 *s, int n) { copy16(t, s, n); }
static void e_Copy16_z(void *t, const u16 *s) { int n = 0; while (s[n]) n++; copy16(t, s, n); }
static void append8(void *t, const u8 *s, int n)
{
    int l = d_len(t);
    if (l + n > d_max(t)) { ng_log("TDes8 append overflow"); n = d_max(t) - l; if (n < 0) n = 0; }
    ng_memmove((u8 *)d_ptr(t) + l, s, (u32)n); d_setlen(t, l + n);
}
static void append16(void *t, const u16 *s, int n)
{
    int l = d_len(t);
    if (l + n > d_max(t)) { ng_log("TDes16 append overflow"); n = d_max(t) - l; if (n < 0) n = 0; }
    ng_memmove((u16 *)d_ptr(t) + l, s, (u32)n * 2); d_setlen(t, l + n);
}
static void e_Append8_ch(void *t, u32 ch) { u8 c = (u8)ch; append8(t, &c, 1); }
static void e_Append8_pl(void *t, const u8 *s, int n) { append8(t, s, n); }
static void e_Append8_des(void *t, const void *s) { append8(t, (const u8 *)d_ptr(s), d_len(s)); }
static void e_Append16_ch(void *t, u32 ch) { u16 c = (u16)ch; append16(t, &c, 1); }
static void e_Append16_pl(void *t, const u16 *s, int n) { append16(t, s, n); }
static void e_Append16_des(void *t, const void *s) { append16(t, (const u16 *)d_ptr(s), d_len(s)); }
static int fmtnum(char *o, u32 v, int base, int neg, int upper)
{
    char t[40]; int n = 0, k = 0;
    do { int dg = v % base; t[n++] = (char)(dg < 10 ? '0' + dg : (upper ? 'A' : 'a') + dg - 10); v /= base; } while (v);
    if (neg) o[k++] = '-';
    while (n) o[k++] = t[--n];
    o[k] = 0;
    return k;
}
static void e_AppendNum8_radix(void *t, u32 v, int radix) { char b[40]; int n = fmtnum(b, v, radix ? radix : 10, 0, 0); append8(t, (u8 *)b, n); }
static void e_AppendNum8(void *t, int v) { char b[40]; int n = fmtnum(b, v < 0 ? (u32)-v : (u32)v, 10, v < 0, 0); append8(t, (u8 *)b, n); }
static void e_Num8(void *t, int v) { d_setlen(t, 0); e_AppendNum8(t, v); }
static void e_Num8_radix(void *t, u32 v, int radix) { d_setlen(t, 0); e_AppendNum8_radix(t, v, radix); }
static void e_AppendNum16(void *t, int v)
{
    char b[40]; u16 w[40]; int n = fmtnum(b, v < 0 ? (u32)-v : (u32)v, 10, v < 0, 0), i;
    for (i = 0; i < n; i++) w[i] = (u16)b[i];
    append16(t, w, n);
}
static void e_AppendNum16_radix(void *t, u32 v, int radix)
{
    char b[40]; u16 w[40]; int n = fmtnum(b, v, radix ? radix : 10, 0, 0), i;
    for (i = 0; i < n; i++) w[i] = (u16)b[i];
    append16(t, w, n);
}
static void e_Num16(void *t, int v) { d_setlen(t, 0); e_AppendNum16(t, v); }
static void e_Num16_radix(void *t, u32 v, int radix) { d_setlen(t, 0); e_AppendNum16_radix(t, v, radix); }
static void e_SetLength(void *t, int n) { if (n > d_max(t)) { ng_log("SetLength %d > max %d", n, d_max(t)); n = d_max(t); } d_setlen(t, n); }
static void e_SetMax(void *t) { d_setlen(t, d_max(t)); }
static void e_Zero(void *t) { d_setlen(t, 0); }
static void e_Delete8(void *t, int pos, int n)
{
    int l = d_len(t); u8 *p = (u8 *)d_ptr(t);
    if (pos > l) return; if (n > l - pos) n = l - pos;
    ng_memmove(p + pos, p + pos + n, (u32)(l - pos - n)); d_setlen(t, l - n);
}
static void e_Delete16(void *t, int pos, int n)
{
    int l = d_len(t); u16 *p = (u16 *)d_ptr(t);
    if (pos > l) return; if (n > l - pos) n = l - pos;
    ng_memmove(p + pos, p + pos + n, (u32)(l - pos - n) * 2); d_setlen(t, l - n);
}
static void e_Insert8(void *t, int pos, const void *s)
{
    int l = d_len(t), n = d_len(s); u8 *p = (u8 *)d_ptr(t);
    if (l + n > d_max(t) || pos > l) { ng_log("TDes8::Insert overflow"); return; }
    ng_memmove(p + pos + n, p + pos, (u32)(l - pos)); ng_memmove(p + pos, d_ptr(s), (u32)n); d_setlen(t, l + n);
}
static void e_Insert16(void *t, int pos, const void *s)
{
    int l = d_len(t), n = d_len(s); u16 *p = (u16 *)d_ptr(t);
    if (l + n > d_max(t) || pos > l) { ng_log("TDes16::Insert overflow"); return; }
    ng_memmove(p + pos + n, p + pos, (u32)(l - pos) * 2); ng_memmove(p + pos, d_ptr(s), (u32)n * 2); d_setlen(t, l + n);
}
static void e_LowerCase8(void *t) { u8 *p = (u8 *)d_ptr(t); int n = d_len(t), i; for (i = 0; i < n; i++) if (p[i] >= 'A' && p[i] <= 'Z') p[i] += 32; }
static void e_UpperCase8(void *t) { u8 *p = (u8 *)d_ptr(t); int n = d_len(t), i; for (i = 0; i < n; i++) if (p[i] >= 'a' && p[i] <= 'z') p[i] -= 32; }
static void e_LowerCase16(void *t) { u16 *p = (u16 *)d_ptr(t); int n = d_len(t), i; for (i = 0; i < n; i++) if (p[i] >= 'A' && p[i] <= 'Z') p[i] += 32; }
static void e_UpperCase16(void *t) { u16 *p = (u16 *)d_ptr(t); int n = d_len(t), i; for (i = 0; i < n; i++) if (p[i] >= 'a' && p[i] <= 'z') p[i] -= 32; }
static const u8 *e_PtrZ8(void *t) { int l = d_len(t); u8 *p = (u8 *)d_ptr(t); if (l < d_max(t)) p[l] = 0; return p; }
static const u16 *e_PtrZ16(void *t) { int l = d_len(t); u16 *p = (u16 *)d_ptr(t); if (l < d_max(t)) p[l] = 0; return p; }
static void e_ZeroTerminate8(void *t) { e_PtrZ8(t); }
static void e_ZeroTerminate16(void *t) { e_PtrZ16(t); }
static void e_Trim16(void *t)
{
    u16 *p = (u16 *)d_ptr(t); int l = d_len(t), a = 0;
    while (l > 0 && (p[l - 1] == ' ' || p[l - 1] == '\t' || p[l - 1] == '\n' || p[l - 1] == '\r')) l--;
    while (a < l && (p[a] == ' ' || p[a] == '\t' || p[a] == '\n' || p[a] == '\r')) a++;
    ng_memmove(p, p + a, (u32)(l - a) * 2); d_setlen(t, l - a);
}
static void e_Trim8(void *t)
{
    u8 *p = (u8 *)d_ptr(t); int l = d_len(t), a = 0;
    while (l > 0 && (p[l - 1] == ' ' || p[l - 1] == '\t' || p[l - 1] == '\n' || p[l - 1] == '\r')) l--;
    while (a < l && (p[a] == ' ' || p[a] == '\t' || p[a] == '\n' || p[a] == '\r')) a++;
    ng_memmove(p, p + a, (u32)(l - a)); d_setlen(t, l - a);
}
static void e_Fill16(void *t, u32 ch) { u16 *p = (u16 *)d_ptr(t); int n = d_len(t), i; for (i = 0; i < n; i++) p[i] = (u16)ch; }
static void e_Fill8(void *t, u32 ch) { ng_memset(d_ptr(t), (int)ch, (u32)d_len(t)); }
static void e_FillZ8(void *t) { ng_memset(d_ptr(t), 0, (u32)d_len(t)); }
static void e_FillZ8n(void *t, int n) { if (n > d_max(t)) n = d_max(t); d_setlen(t, n); ng_memset(d_ptr(t), 0, (u32)n); }
static void e_FillZ16(void *t) { ng_memset(d_ptr(t), 0, (u32)d_len(t) * 2); }
static void e_FillZ16n(void *t, int n) { if (n > d_max(t)) n = d_max(t); d_setlen(t, n); ng_memset(d_ptr(t), 0, (u32)n * 2); }
static void e_Fill16n(void *t, u32 ch, int n) { u16 *p = (u16 *)d_ptr(t); int i; if (n > d_max(t)) n = d_max(t); d_setlen(t, n); for (i = 0; i < n; i++) p[i] = (u16)ch; }
static void e_Fill8n(void *t, u32 ch, int n) { if (n > d_max(t)) n = d_max(t); d_setlen(t, n); ng_memset(d_ptr(t), (int)ch, (u32)n); }
static int e_TChar_IsSpace(const u32 *c) { return *c == ' ' || (*c >= 9 && *c <= 13); }
static int e_TChar_IsDigit(const u32 *c) { return *c >= '0' && *c <= '9'; }
static int e_TChar_IsAlpha(const u32 *c) { return (*c >= 'a' && *c <= 'z') || (*c >= 'A' && *c <= 'Z') || *c > 127; }
static u32 e_TChar_GetUpperCase(const u32 *c) { return (*c >= 'a' && *c <= 'z') ? *c - 32 : *c; }
static u32 e_TChar_GetLowerCase(const u32 *c) { return (*c >= 'A' && *c <= 'Z') ? *c + 32 : *c; }
static u32 e_User_UpperCase(u32 c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static u32 e_User_LowerCase(u32 c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static u32 e_User_Fold(u32 c) { return e_User_LowerCase(c); }

// printf-style formatting shared by TDes8/TDes16 Format/AppendFormat. Output is built as 16-bit.
static int do_format(u16 *out, int max, const void *fmtdes, int wide, __builtin_va_list ap)
{
    int fl = d_len(fmtdes), i = 0, o = 0;
    const u8 *f8 = (const u8 *)d_ptr(fmtdes); const u16 *f16 = (const u16 *)f8;
#define FC(k) (wide ? (u32)f16[k] : (u32)f8[k])
#define PUT(c) do { if (o < max) out[o++] = (u16)(c); } while (0)
    while (i < fl) {
        u32 c = FC(i++);
        if (c != '%') { PUT(c); continue; }
        if (i >= fl) break;
        int left = 0, zero = 0, width = -1, center = 0; u32 pad = ' ';
        c = FC(i++);
        if (c == '%') { PUT('%'); continue; }
        for (;;) {
            if (c == '-') left = 1; else if (c == '+') left = 0; else if (c == '=') center = 1; else if (c == '0') { zero = 1; pad = '0'; }
            else break;
            if (i >= fl) break;
            c = FC(i++);
        }
        (void)center;
        if (c == '*') { width = __builtin_va_arg(ap, int); if (i < fl) c = FC(i++); }
        else if (c >= '0' && c <= '9') { width = 0; while (c >= '0' && c <= '9') { width = width * 10 + (int)(c - '0'); if (i >= fl) { c = 0; break; } c = FC(i++); } }
        int prec = -1;      // '.N' / '.*': minimum digits for integers, maximum length for strings
        if (c == '.') { prec = 0; c = i < fl ? FC(i++) : 0; if (c == '*') { prec = __builtin_va_arg(ap, int); c = i < fl ? FC(i++) : 0; } else while (c >= '0' && c <= '9') { prec = prec * 10 + (int)(c - '0'); c = i < fl ? FC(i++) : 0; } }
        while (c == 'l' || c == 'L' || c == 'h') { if (i < fl) c = FC(i++); else break; }
        u16 tmp[80]; const u16 *src = tmp; int n = 0;
        char nb[40];
        switch (c) {
        case 'd': case 'i': { int v = __builtin_va_arg(ap, int); n = fmtnum(nb, v < 0 ? (u32)-v : (u32)v, 10, v < 0, 0); int k; for (k = 0; k < n; k++) tmp[k] = (u16)nb[k]; break; }
        case 'u': { u32 v = __builtin_va_arg(ap, u32); n = fmtnum(nb, v, 10, 0, 0); int k; for (k = 0; k < n; k++) tmp[k] = (u16)nb[k]; break; }
        case 'x': case 'X': { u32 v = __builtin_va_arg(ap, u32); n = fmtnum(nb, v, 16, 0, c == 'X'); int k; for (k = 0; k < n; k++) tmp[k] = (u16)nb[k]; break; }
        case 'o': { u32 v = __builtin_va_arg(ap, u32); n = fmtnum(nb, v, 8, 0, 0); int k; for (k = 0; k < n; k++) tmp[k] = (u16)nb[k]; break; }
        case 'b': { u32 v = __builtin_va_arg(ap, u32); n = fmtnum(nb, v, 2, 0, 0); int k; for (k = 0; k < n; k++) tmp[k] = (u16)nb[k]; break; }
        case 'c': { tmp[0] = (u16)__builtin_va_arg(ap, int); n = 1; break; }
        case 's': {
            const void *s = __builtin_va_arg(ap, const void *);
            if (!s) { n = 0; break; }
            if (wide) { src = (const u16 *)s; while (src[n]) n++; }
            else { const u8 *s8 = (const u8 *)s; while (s8[n] && n < 79) { tmp[n] = s8[n]; n++; } }
            break; }
        case 'S': {
            const void *d = __builtin_va_arg(ap, const void *);
            if (!d) { n = 0; break; }
            n = d_len(d);
            if (wide) src = (const u16 *)d_ptr(d);
            else { const u8 *s8 = (const u8 *)d_ptr(d); int k; if (n > 79) n = 79; for (k = 0; k < n; k++) tmp[k] = s8[k]; }
            break; }
        default: tmp[0] = '?'; n = 1; break;
        }
        if (prec >= 0) {
            if (c == 's' || c == 'S') { if (n > prec) n = prec; }
            else if (src == tmp && c != 'c' && n < prec && prec < 79) {
                int neg = n && tmp[0] == '-', dg = n - neg, add = prec - dg, k;
                for (k = n - 1; k >= neg; k--) tmp[k + add] = tmp[k];
                for (k = 0; k < add; k++) tmp[neg + k] = '0';
                n += add;
            }
        }
        int padn = (width > n) ? width - n : 0, k;
        if (!left) { if (zero && n && src[0] == '-') { PUT('-'); src++; n--; } for (k = 0; k < padn; k++) PUT(pad); }
        for (k = 0; k < n; k++) PUT(src[k]);
        if (left) for (k = 0; k < padn; k++) PUT(' ');
    }
    return o;
#undef FC
#undef PUT
}
static void fmt16(void *t, const void *fmt, __builtin_va_list ap, int append)
{
    u16 buf[600]; int n = do_format(buf, 600, fmt, 1, ap);
    if (!append) d_setlen(t, 0);
    append16(t, buf, n);
}
static void fmt8(void *t, const void *fmt, __builtin_va_list ap, int append)
{
    u16 buf[600]; u8 b8[600]; int n = do_format(buf, 600, fmt, 0, ap), i;
    for (i = 0; i < n; i++) b8[i] = (u8)buf[i];
    if (!append) d_setlen(t, 0);
    append8(t, b8, n);
}
static void e_Format16(void *t, const void *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); fmt16(t, fmt, ap, 0); __builtin_va_end(ap); }
static void e_AppendFormat16(void *t, const void *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); fmt16(t, fmt, ap, 1); __builtin_va_end(ap); }
static void e_Format8(void *t, const void *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); fmt8(t, fmt, ap, 0); __builtin_va_end(ap); }
static void e_AppendFormat8(void *t, const void *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); fmt8(t, fmt, ap, 1); __builtin_va_end(ap); }
// FormatList(const TDesC&, VA_LIST): the old va_list is a plain pointer to the argument words
static void e_FormatList16(void *t, const void *fmt, void *args) { __builtin_va_list ap; *(void **)&ap = args; fmt16(t, fmt, ap, 0); }
static void e_AppendFormatList16(void *t, const void *fmt, void *args) { __builtin_va_list ap; *(void **)&ap = args; fmt16(t, fmt, ap, 1); }
static void e_FormatList8(void *t, const void *fmt, void *args) { __builtin_va_list ap; *(void **)&ap = args; fmt8(t, fmt, ap, 0); }
static void e_AppendFormatList8(void *t, const void *fmt, void *args) { __builtin_va_list ap; *(void **)&ap = args; fmt8(t, fmt, ap, 1); }

// CnvUtfConverter: UTF-8 both ways; the result is the number of input units that did not fit
static int e_Utf8_from16(void *t, const void *src)
{
    const u16 *p = (const u16 *)d_ptr(src); int n = d_len(src), max = d_max(t), i, o = 0; u8 *q = (u8 *)d_ptr(t);
    for (i = 0; i < n; i++) {
        u32 c = p[i]; int k = c < 0x80 ? 1 : c < 0x800 ? 2 : 3;
        if (o + k > max) break;
        if (k == 1) q[o++] = (u8)c; else if (k == 2) { q[o++] = (u8)(0xc0 | c >> 6); q[o++] = (u8)(0x80 | (c & 63)); }
        else { q[o++] = (u8)(0xe0 | c >> 12); q[o++] = (u8)(0x80 | ((c >> 6) & 63)); q[o++] = (u8)(0x80 | (c & 63)); }
    }
    d_setlen(t, o); return n - i;
}
static int e_Utf8_to16(void *t, const void *src)
{
    const u8 *p = (const u8 *)d_ptr(src); int n = d_len(src), max = d_max(t), i = 0, o = 0; u16 *q = (u16 *)d_ptr(t);
    while (i < n && o < max) {
        u32 c = p[i]; int k = c < 0x80 ? 1 : c < 0xe0 ? 2 : 3;
        if (i + k > n) break;
        if (k == 2) c = (c & 31) << 6 | (p[i + 1] & 63); else if (k == 3) c = (c & 15) << 12 | (p[i + 1] & 63) << 6 | (p[i + 2] & 63);
        q[o++] = (u16)c; i += k;
    }
    d_setlen(t, o); return n - i;
}
// TDesC16::MatchF: case-blind wildcard match, returns where the matched text begins
static int ng_wild16(const u16 *p, int np, const u16 *s, int ns)
{
    for (; np; p++, np--, s++, ns--) {
        if (*p == '*') { int k; for (k = 0; k <= ns; k++) if (ng_wild16(p + 1, np - 1, s + k, ns - k)) return 1; return 0; }
        if (!ns) return 0;
        if (*p != '?') { int a = *p, b = *s; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) return 0; }
    }
    return !ns;
}
static int e_MatchF16(const void *d, const void *pat)
{
    const u16 *s = (const u16 *)d_ptr(d), *p = (const u16 *)d_ptr(pat); int ns = d_len(d), np = d_len(pat), i;
    if (!np || p[0] != '*') return ng_wild16(p, np, s, ns) ? 0 : -1;
    while (np && *p == '*') { p++; np--; }
    for (i = 0; i <= ns; i++) if (ng_wild16(p, np, s + i, ns - i)) return i;
    return -1;
}
// TLex (minimal): { const T* iNext; const T* iBuf; const T* iEnd; }
static u32 *e_TLex16_des(u32 *t, const void *d) { u16 *p = (u16 *)d_ptr(d); t[0] = (u32)p; t[1] = (u32)p; t[2] = (u32)(p + d_len(d)); return t; }
static u32 *e_TLex8_des(u32 *t, const void *d) { u8 *p = (u8 *)d_ptr(d); t[0] = (u32)p; t[1] = (u32)p; t[2] = (u32)(p + d_len(d)); return t; }
static int e_TLex16_ValInt(u32 *t, int *out)
{
    const u16 *p = (const u16 *)t[0], *e = (const u16 *)t[2]; int neg = 0, v = 0, any = 0;
    if (p < e && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
    while (p < e && *p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
    if (!any) return KErrGeneral;
    t[0] = (u32)p; *out = neg ? -v : v; return 0;
}
static int e_TLex8_ValInt(u32 *t, int *out)
{
    const u8 *p = (const u8 *)t[0], *e = (const u8 *)t[2]; int neg = 0, v = 0, any = 0;
    if (p < e && (*p == '-' || *p == '+')) { neg = *p == '-'; p++; }
    while (p < e && *p >= '0' && *p <= '9') { v = v * 10 + (*p - '0'); p++; any = 1; }
    if (!any) return KErrGeneral;
    t[0] = (u32)p; *out = neg ? -v : v; return 0;
}

// TLex cursor: t[0] next, t[2] end; TLex8 counts bytes, TLex16 characters
static int lx_space(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int e_TLex8_Peek(const u32 *t) { return t[0] < t[2] ? *(const u8 *)t[0] : 0; }
static int e_TLex8_Get(u32 *t) { if (t[0] >= t[2]) return 0; int c = *(const u8 *)t[0]; t[0]++; return c; }
static void e_TLex8_Inc(u32 *t) { if (t[0] < t[2]) t[0]++; }
static void e_TLex8_UnGet(u32 *t) { if (t[0] > t[1]) t[0]--; }
static void e_TLex8_SkipSpace(u32 *t) { while (t[0] < t[2] && lx_space(*(const u8 *)t[0])) t[0]++; }
static void e_TLex8_SkipChars(u32 *t) { while (t[0] < t[2] && !lx_space(*(const u8 *)t[0])) t[0]++; }
static int e_TLex16_Peek(const u32 *t) { return t[0] < t[2] ? *(const u16 *)t[0] : 0; }
static int e_TLex16_Get(u32 *t) { if (t[0] >= t[2]) return 0; int c = *(const u16 *)t[0]; t[0] += 2; return c; }
static void e_TLex16_Inc(u32 *t) { if (t[0] < t[2]) t[0] += 2; }
static void e_TLex16_UnGet(u32 *t) { if (t[0] > t[1]) t[0] -= 2; }
static void e_TLex16_SkipSpace(u32 *t) { while (t[0] < t[2] && lx_space(*(const u16 *)t[0])) t[0] += 2; }
static void e_TLex16_SkipChars(u32 *t) { while (t[0] < t[2] && !lx_space(*(const u16 *)t[0])) t[0] += 2; }

// NextToken / MarkedToken return a TPtrC8 in r0:r1 (seen in the callers: "stm sl, {r0, r1}"); t[3] is the mark
static unsigned long long e_TLex8_Marked(const u32 *t) { return (unsigned long long)t[3] << 32 | (1u << 28) | (t[0] - t[3]); }
static unsigned long long e_TLex8_NextToken(u32 *t) { e_TLex8_SkipSpace(t); t[3] = t[0]; e_TLex8_SkipChars(t); return e_TLex8_Marked(t); }
static unsigned long long e_TLex16_Marked(const u32 *t) { return (unsigned long long)t[3] << 32 | (1u << 28) | ((t[0] - t[3]) / 2); }
static unsigned long long e_TLex16_NextToken(u32 *t) { e_TLex16_SkipSpace(t); t[3] = t[0]; e_TLex16_SkipChars(t); return e_TLex16_Marked(t); }

// NumFixedWidth: the lowest "width" digits of val, zero padded (radix is the TRadix value itself)
static void fixed8(void *t, u32 v, int radix, int width, int append, int upper)
{
    int l = append ? d_len(t) : 0, i; u8 *o = (u8 *)d_ptr(t);
    if (width < 0 || l + width > d_max(t)) return;
    if (radix < 2 || radix > 16) radix = 10;
    for (i = width - 1; i >= 0; i--) { o[l + i] = (u8)(upper ? "0123456789ABCDEF" : "0123456789abcdef")[v % (u32)radix]; v /= (u32)radix; }
    d_setlen(t, l + width);
}
static void e_NumFW8(void *t, u32 v, int r, int n) { fixed8(t, v, r, n, 0, 0); }
static void e_AppFW8(void *t, u32 v, int r, int n) { fixed8(t, v, r, n, 1, 0); }
static void e_NumFWUC8(void *t, u32 v, int r, int n) { fixed8(t, v, r, n, 0, 1); }
static void e_AppFWUC8(void *t, u32 v, int r, int n) { fixed8(t, v, r, n, 1, 1); }
static void fixed16(void *t, u32 v, int radix, int width, int append, int upper)
{
    int l = append ? d_len(t) : 0, i; u16 *o = (u16 *)d_ptr(t);
    if (width < 0 || l + width > d_max(t)) return;
    if (radix < 2 || radix > 16) radix = 10;
    for (i = width - 1; i >= 0; i--) { o[l + i] = (u8)(upper ? "0123456789ABCDEF" : "0123456789abcdef")[v % (u32)radix]; v /= (u32)radix; }
    d_setlen(t, l + width);
}
static void e_NumFW16(void *t, u32 v, int r, int n) { fixed16(t, v, r, n, 0, 0); }
static void e_AppFW16(void *t, u32 v, int r, int n) { fixed16(t, v, r, n, 1, 0); }
static void e_NumFWUC16(void *t, u32 v, int r, int n) { fixed16(t, v, r, n, 0, 1); }
static void e_AppFWUC16(void *t, u32 v, int r, int n) { fixed16(t, v, r, n, 1, 1); }

// ---------------------------------------------------------------- RPointerArrayBase { iCount, iEntries, iAllocated, iGranularity }
typedef struct { int count; void **entries; int allocated; int gran; } RPtrArr;
static RPtrArr *e_RPA_ctor(RPtrArr *a) { a->count = 0; a->entries = 0; a->allocated = 0; a->gran = 8; return a; }
static RPtrArr *e_RPA_ctor_g(RPtrArr *a, int g) { e_RPA_ctor(a); a->gran = g > 0 ? g : 8; return a; }
static int rpa_grow(RPtrArr *a)
{
    if (a->count < a->allocated) return 0;
    int na = a->allocated + (a->gran > 0 ? a->gran : 8);
    void **n = (void **)ng_alloc((u32)na * 4);
    if (!n) return KErrNoMemory;
    if (a->entries) { ng_memcpy(n, a->entries, (u32)a->count * 4); ng_free(a->entries); }
    a->entries = n; a->allocated = na;
    return 0;
}
// ordered access with the game's comparison function (TLinearOrder)
typedef int (*RpaOrder)(const void *, const void *);
static int e_RPA_FindIsq(const RPtrArr *a, const void *key, RpaOrder order) { int i; for (i = 0; i < a->count; i++) if (!order(key, a->entries[i])) return i; return -1; }
static int e_RPA_InsertIsq(RPtrArr *a, const void *ptr, RpaOrder order, int repeats)
{
    int i, k, c = 1;
    for (i = 0; i < a->count; i++) { c = order(ptr, a->entries[i]); if (c < 0 || (!c && !repeats)) break; }
    if (i < a->count && !c && !repeats) return KErrAlreadyExists;
    if (rpa_grow(a)) return KErrNoMemory;
    for (k = a->count; k > i; k--) a->entries[k] = a->entries[k - 1];
    a->entries[i] = (void *)ptr; a->count++;
    return 0;
}
static int e_RPA_Append(RPtrArr *a, void *p) { int r = rpa_grow(a); if (r) return r; a->entries[a->count++] = p; return 0; }
static int e_RPA_Insert(RPtrArr *a, void *p, int pos)
{
    int r = rpa_grow(a), i; if (r) return r;
    if (pos < 0 || pos > a->count) pos = a->count;
    for (i = a->count; i > pos; i--) a->entries[i] = a->entries[i - 1];
    a->entries[pos] = p; a->count++;
    return 0;
}
static void **e_RPA_At(const RPtrArr *a, int i) { if (i < 0 || i >= a->count) ng_fatal("RPointerArray index %d of %d", i, a->count); return &a->entries[i]; }
static int e_RPA_Count(const RPtrArr *a) { return a->count; }
static void e_RPA_Remove(RPtrArr *a, int i) { int k; if (i < 0 || i >= a->count) return; for (k = i; k < a->count - 1; k++) a->entries[k] = a->entries[k + 1]; a->count--; }
static void e_RPA_Reset(RPtrArr *a) { ng_free(a->entries); a->entries = 0; a->count = 0; a->allocated = 0; }
static void e_RPA_Close(RPtrArr *a) { e_RPA_Reset(a); }
static int e_RPA_Find(const RPtrArr *a, const void *p) { int i; for (i = 0; i < a->count; i++) if (a->entries[i] == p) return i; return KErrNotFound; }
static void e_RPA_Compress(RPtrArr *a) { (void)a; }

// ---------------------------------------------------------------- CArrayFixBase { vptr, iCount, iGranularity, iLength, iCreateRep, iBase }
// (Count() and Length() are inline in the games, so those offsets are fixed; iBase points to our flat storage)
typedef struct { void **vt; int count; int gran; int length; int allocated; u8 *data; } CArrFix;      /* exactly the original 24 bytes; iCreateRep holds our capacity */
static void *e_CAF_dtor(CArrFix *a, int flags) { ng_free(a->data); a->data = 0; a->count = 0; if (flags & 1) ng_free(a); return a; }
static void *vt_CArrFix[] = { 0, 0, e_CAF_dtor };
static CArrFix *e_CAF_ctor(CArrFix *a, void *rep, int length, int gran) { a->vt = vt_CArrFix; a->count = 0; a->gran = gran > 0 ? gran : 4; a->length = length; (void)rep; a->data = 0; a->allocated = 0; return a; }
static void caf_reserve(CArrFix *a, int n)
{
    if (n <= a->allocated) return;
    int na = a->allocated; while (na < n) na += a->gran;
    u8 *d = (u8 *)ng_alloc((u32)(na * a->length) + 4);
    if (!d) ng_leave(KErrNoMemory);
    if (a->data) { ng_memcpy(d, a->data, (u32)(a->count * a->length)); ng_free(a->data); }
    a->data = d; a->allocated = na;
}
static void *e_CAF_At(const CArrFix *a, int i) { if (i < 0 || i >= a->count) ng_fatal("CArrayFix index %d of %d", i, a->count); return a->data + i * a->length; }
static void *e_CAF_End(const CArrFix *a, int i) { return a->data + i * a->length; }
static void e_CAF_InsertLn(CArrFix *a, int index, const void *ptr, int n)
{
    if (index < 0 || index > a->count) index = a->count;
    caf_reserve(a, a->count + n);
    ng_memmove(a->data + (index + n) * a->length, a->data + index * a->length, (u32)((a->count - index) * a->length));
    if (ptr) ng_memcpy(a->data + index * a->length, ptr, (u32)(n * a->length));
    a->count += n;
}
static void e_CAF_InsertL(CArrFix *a, int index, const void *ptr) { e_CAF_InsertLn(a, index, ptr, 1); }
static void *e_CAF_ExpandL(CArrFix *a, int index) { e_CAF_InsertLn(a, index, 0, 1); ng_memset(a->data + index * a->length, 0, (u32)a->length); return a->data + index * a->length; }
static void e_CAF_ResizeL(CArrFix *a, int n, const void *fill)
{
    int i;
    if (n <= a->count) { a->count = n; return; }
    caf_reserve(a, n);
    for (i = a->count; i < n; i++) { if (fill) ng_memcpy(a->data + i * a->length, fill, (u32)a->length); else ng_memset(a->data + i * a->length, 0, (u32)a->length); }
    a->count = n;
}
static void e_CAF_DeleteN(CArrFix *a, int index, int n)
{
    if (index < 0 || index >= a->count) return;
    if (n > a->count - index) n = a->count - index;
    ng_memmove(a->data + index * a->length, a->data + (index + n) * a->length, (u32)((a->count - index - n) * a->length));
    a->count -= n;
}
static void e_CAF_Delete(CArrFix *a, int index) { e_CAF_DeleteN(a, index, 1); }
static void e_CAF_Reset(CArrFix *a) { ng_free(a->data); a->data = 0; a->count = 0; a->allocated = 0; }
static void e_CAF_Compress(CArrFix *a) { (void)a; }
static void e_CAF_SetReserveFlatL(CArrFix *a, int n) { caf_reserve(a, n); }
void ng_caf_append_int(void *arr, int v) { e_CAF_InsertLn((CArrFix *)arr, -1, &v, 1); }
static void *e_BufRep(int gran) { (void)gran; return 0; }

// ---------------------------------------------------------------- misc
static int e_UserHal_MemoryInfo(void *des)
{
    int *m = (int *)d_ptr(des);
    // TMemoryInfoV1: total RAM, total ROM, max free RAM, free RAM, internal disk RAM, ROM reprogrammable. Fill what fits:
    // some games pass a smaller buffer (Worms World Party) and read zeros as "out of memory"
    int v[6] = { 64 << 20, 16 << 20, 32 << 20, 32 << 20, 0, 0 }, n = d_max(des) / 4, i;      // free = roughly what the host heap (48 MB) still has; Worms wants more than 8 MB
    if (n > 6) n = 6;
    for (i = 0; i < n; i++) m[i] = v[i];
    d_setlen(des, n * 4);
    return 0;
}
static int e_User_Language(void) { return 1; }
static void e_Exit(int r) { if (ng_cur_thread) { ng_thread_set_reason(r); ng_exit_all(); } ng_log("User::Exit(%d)", r); ng_state = 3; ng_sched_stop(); ng_exit_all(); }
static int e_Dll_Tls(void) { return 0; }

// DLL thread-local storage: keyed by the DLL handle the old stub passes
static struct { int h; void *p; } g_tls[24];
static int e_DllSetTls(int h, void *p)
{
    int i;
    for (i = 0; i < 24; i++) if (g_tls[i].h == h) { g_tls[i].p = p; return 0; }
    for (i = 0; i < 24; i++) if (!g_tls[i].h || g_tls[i].h == -1) { g_tls[i].h = h; g_tls[i].p = p; return 0; }     // -1: freed, reusable
    return KErrNoMemory;
}
static void *e_DllTls(int h)
{
    int i; void *r = 0; static int nlog;
    for (i = 0; i < 24; i++) if (g_tls[i].h == h) { r = g_tls[i].p; break; }
    (void)nlog;
    return r;
}
static void e_DllFreeTls(int h) { int i; for (i = 0; i < 24; i++) if (g_tls[i].h == h) { g_tls[i].h = -1; g_tls[i].p = 0; } }
// the phone app runs game after game in one process: Dll::Tls of the previous game (freed memory, same stub handle) was
// handed to the next one - Virtua Cop then took its TLS block as already built (field +0x5c) and crashed at MAIN+6dd8c
void ng_tls_reset(void) { ng_memset(g_tls, 0, sizeof(g_tls)); }
void ng_tls_save(u8 *buf) { ng_memcpy(buf, g_tls, sizeof(g_tls)); }
void ng_tls_load(const u8 *buf) { ng_memcpy(g_tls, buf, sizeof(g_tls)); }
// Threads: see ng_core.c. Handle = 0x48000000 | index; 0 and 0xffff8001 mean the calling thread.
char ng_process_file[200]; int ng_process_tid = 0;
static int thr_of(const int *h) { u32 v = (u32)*h; if (!v || v == 0xffff8001u) return ng_cur_thread; return ((v & 0xff000000) == 0x48000000) ? (int)(v & 0xff) : -1; }
static int e_RThread_Create(int *h, const void *name, void *fn, int stack, void *heap, void *arg, int owner)
{
    char nm[48]; int id; (void)stack; (void)heap; (void)owner;
    d_to_utf8(name, nm, sizeof(nm));
    id = ng_thread_create(fn, arg, nm);
    if (!id) { ng_log("thread %s could not be created", nm); *h = 0; return KErrNoMemory; }
    ng_log("thread %s created", nm);
    *h = 0x48000000 | id;
    return 0;
}
static int e_RThread_Create2(int *h, const void *name, void *fn, int stack, int hmin, int hmax, void *arg, int owner) { (void)hmin; (void)hmax; return e_RThread_Create(h, name, fn, stack, 0, arg, owner); }
static void e_RThread_SetInitialParameter(const int *h, void *arg) { ng_thread_set_arg(thr_of(h), arg); }
static void e_RThread_Resume(const int *h) { ng_thread_resume(thr_of(h)); }
static void e_RThread_Suspend(const int *h) { ng_thread_suspend(thr_of(h)); }
static void e_RThread_Logon(const int *h, int *status) { ng_thread_logon(thr_of(h), status); }
static int e_RThread_ExitReason(const int *h) { return ng_thread_reason(thr_of(h)); }
static int e_RThread_ExitType(const int *h) { return ng_thread_state(thr_of(h)) == 4 ? 0 : 3; }      // EExitKill / EExitPending
static void e_RThread_Kill(int *h, int reason) { ng_thread_kill(thr_of(h), reason); }
static void e_RThread_nop(const int *h) { (void)h; }
static int e_QueryVersion(const void *cur, const void *req) { (void)cur; (void)req; return 1; }
static int e_RThread_Open(int *h, const void *name, int owner) { char nm[48]; int id; (void)owner; d_to_utf8(name, nm, sizeof(nm)); id = ng_thread_find(nm); if (!id) return KErrNotFound; *h = 0x48000000 | id; return 0; }

// ---------------------------------------------------------------- client/server inside the game (CServer, CSession, RSessionBase)
// A game may run its own server in a second thread (Crash Nitro Kart: the sound server). Messages are queued to the
// server object, whose active object runs in the server's thread; the client waits until RMessage::Complete.
// Old RMessage { TInt iFunction; TInt iArgs[4]; RThread iClient; const TAny* iSessionPtr; TInt iHandle }.
typedef struct { int fn; int args[4]; u32 client; void *session; int handle; } RMsgOld;
#define MSG_MAX 32
#define SRV_MAX 4
#define SES_MAX 8
static struct { RMsgOld m; int used, done, result, kind, ses; int *status; int client_thread; const void *version; } g_msg[MSG_MAX];
static struct { CActiveOld *srv; int thread; char name[64]; int q[MSG_MAX]; int qn; } g_srv[SRV_MAX];
static struct { int used, srv; void *obj; } g_ses[SES_MAX];
static void ipc_reset(void) { ng_memset(g_msg, 0, sizeof(g_msg)); ng_memset(g_srv, 0, sizeof(g_srv)); ng_memset(g_ses, 0, sizeof(g_ses)); }
static int srv_find_obj(const void *o) { int i; for (i = 0; i < SRV_MAX; i++) if (g_srv[i].srv == o) return i; return -1; }
static void *e_CServer_dtor(CActiveOld *a, int flags) { int i = srv_find_obj(a); if (i >= 0) g_srv[i].srv = 0; return e_CActive_dtor(a, flags); }
static void e_CServer_DoCancel(CActiveOld *a) { (void)a; }
static void msg_complete(int k, int reason)
{
    if (k < 0 || k >= MSG_MAX || !g_msg[k].used || g_msg[k].done) return;
    g_msg[k].done = 1; g_msg[k].result = reason;
    if (g_msg[k].status) { *g_msg[k].status = reason; ng_request_completed(g_msg[k].status); g_msg[k].used = 0; }
    ng_thread_signal(g_msg[k].client_thread);
}
static void e_RMessage_Complete(const RMsgOld *m, int reason) { msg_complete(m->handle, reason); }
static void e_CServer_RunL(CActiveOld *a)
{
    int i = srv_find_obj(a), k, j; u32 r = 0;
    if (i < 0) return;
    if (g_srv[i].qn > 0) {
        k = g_srv[i].q[0];
        for (j = 0; j < g_srv[i].qn - 1; j++) g_srv[i].q[j] = g_srv[i].q[j + 1];
        g_srv[i].qn--;
        if (g_msg[k].kind == 1) {                                   // connect: NewSessionL(version), session->CreateL(server)
            int e = ng_call_trap(&r, VFN(a, 4), (u32)a, (u32)g_msg[k].version, 0, 0);
            if (!e && r) { u32 r2; g_ses[g_msg[k].ses].obj = (void *)r; ((u32 *)r)[4] = (u32)a;      // CSharableSession::iServer (old code reads it inline)
                e = ng_call_trap(&r2, VFN((void *)r, 1), r, (u32)a, 0, 0); }
            if (e) ng_log("server %s: new session failed (%d)", g_srv[i].name, e);
            msg_complete(k, e);
        } else {
            void *ses = g_ses[g_msg[k].ses].obj;
            g_msg[k].m.session = ses;
            ng_memcpy((u8 *)a + 0x20, &g_msg[k].m, sizeof(RMsgOld));       // CServer::iServer.iMessage: old code reads the current message from the server object
            int e = ses ? ng_call_trap(&r, VFN(ses, 3), (u32)ses, (u32)((u8 *)a + 0x20), 0, 0) : KErrGeneral;      // ServiceL(const RMessage&)
            if (e) msg_complete(k, e);
        }
    }
    a->iStatus = g_srv[i].qn > 0 ? 0 : KRequestPending; a->iActive = 1;
}
static void *vt_CServer[] = { 0, 0, e_CServer_dtor, e_CServer_DoCancel, e_CServer_RunL, e_RunError, e_pure_virtual };
static void *e_CServer_ctor(CActiveOld *a, int prio, int type) { (void)type; e_CActive_ctor(a, prio); a->vt = vt_CServer; return a; }
static void e_CServer_StartL(CActiveOld *a, const void *name)
{
    int i;
    for (i = 0; i < SRV_MAX; i++) if (!g_srv[i].srv) break;
    if (i == SRV_MAX) ng_leave(KErrNoMemory);
    g_srv[i].srv = a; g_srv[i].thread = ng_cur_thread; g_srv[i].qn = 0; d_to_utf8(name, g_srv[i].name, sizeof(g_srv[i].name));
    ng_active_add(a); a->iStatus = KRequestPending; a->iActive = 1;
    ng_log("server '%s' started in thread %d", g_srv[i].name, ng_cur_thread);
}
static int e_CServer_Start(CActiveOld *a, const void *name) { e_CServer_StartL(a, name); return 0; }
static void *e_CSession_dtor(void *t, int flags) { int i; for (i = 0; i < SES_MAX; i++) if (g_ses[i].obj == t) g_ses[i].obj = 0; if (flags & 1) ng_free(t); return t; }
static void e_CSession_CreateL(u32 *t, const void *server) { t[4] = (u32)server; }
static int e_CSession_CountResources(void *t) { (void)t; return 0; }
static void *vt_CSession[] = { 0, 0, e_CSession_dtor, e_CSession_CreateL, e_CSession_CountResources, e_pure_virtual };
static void *e_CSession_ctor(u32 *t, u32 client) { t[0] = (u32)vt_CSession; t[5] = client; return t; }
static void e_CSession_Panic(void *t, const void *cat, int reason) { (void)t; ng_log("CSession::Panic %S %d", cat, reason); }
static int msg_new(int kind, int ses, int fn, const int *args, int *status)
{
    int k;
    for (k = 0; k < MSG_MAX; k++) if (!g_msg[k].used) break;
    if (k == MSG_MAX) { ng_log("message table full"); return -1; }
    ng_memset(&g_msg[k], 0, sizeof(g_msg[k]));
    g_msg[k].used = 1; g_msg[k].kind = kind; g_msg[k].ses = ses; g_msg[k].status = status; g_msg[k].client_thread = ng_cur_thread;
    g_msg[k].m.fn = fn; if (args) ng_memcpy(g_msg[k].m.args, args, 16); g_msg[k].m.client = 0x48000000 | (u32)ng_cur_thread; g_msg[k].m.handle = k;
    return k;
}
static int msg_send(int k, int wait)
{
    int i = g_ses[g_msg[k].ses].srv, r;
    CActiveOld *a = g_srv[i].srv;
    if (!a || g_srv[i].qn >= MSG_MAX) { g_msg[k].used = 0; return KErrGeneral; }
    g_srv[i].q[g_srv[i].qn++] = k;
    if (a->iStatus == KRequestPending) a->iStatus = 0;
    ng_thread_signal(g_srv[i].thread);
    if (!wait) return 0;
    while (!g_msg[k].done) {
        if (ng_thread_count() < 2 || ng_thread_state(g_srv[i].thread) != 2) { ng_log("server '%s' is gone - message dropped", g_srv[i].name); g_msg[k].used = 0; return KErrGeneral; }
        ng_thread_poll();
    }
    r = g_msg[k].result; g_msg[k].used = 0;
    return r;
}
static int e_Session_Create(u32 *t, const void *name, const void *version, int slots)
{
    char nm[64]; int i, j, k; (void)slots;
    d_to_utf8(name, nm, sizeof(nm));
    for (i = 0; i < SRV_MAX; i++) if (g_srv[i].srv && !ng_stricmp(g_srv[i].name, nm)) break;
    if (i == SRV_MAX) { ng_log("RSessionBase::CreateSession(%s) -> no such server", nm); t[0] = 0; return KErrNotFound; }
    for (j = 1; j < SES_MAX; j++) if (!g_ses[j].used) break;
    if (j == SES_MAX) return KErrNoMemory;
    g_ses[j].used = 1; g_ses[j].srv = i; g_ses[j].obj = 0;
    k = msg_new(1, j, 0, 0, 0);
    if (k < 0) return KErrNoMemory;
    g_msg[k].version = version;
    int r = msg_send(k, 1);
    ng_log("RSessionBase::CreateSession(%s) -> %d", nm, r);
    if (r) { g_ses[j].used = 0; t[0] = 0; return r; }
    t[0] = 0x53000000 | (u32)j;
    return 0;
}
static int ses_of(const u32 *t) { u32 v = t[0]; return ((v & 0xff000000) == 0x53000000 && (v & 0xff) < SES_MAX && g_ses[v & 0xff].used) ? (int)(v & 0xff) : 0; }
static int e_Session_SendReceive(const u32 *t, int fn, const int *args)
{
    int j = ses_of(t), k;
    if (!j) return 0;                       // no server (as before threads existed): the call does nothing
    k = msg_new(0, j, fn, args, 0);
    return k < 0 ? KErrNoMemory : msg_send(k, 1);
}
static void e_Session_SendReceiveA(const u32 *t, int fn, const int *args, int *status)
{
    int j = ses_of(t), k;
    *status = KRequestPending;
    if (!j || (k = msg_new(0, j, fn, args, status)) < 0) { *status = 0; ng_request_completed(status); ng_thread_signal(ng_cur_thread); return; }
    if (msg_send(k, 0)) { *status = KErrGeneral; ng_request_completed(status); ng_thread_signal(ng_cur_thread); }
}
static int e_Session_Send(const u32 *t, int fn, const int *args) { int j = ses_of(t), k; static int dummy; if (!j) return 0; k = msg_new(0, j, fn, args, &dummy); return k < 0 ? KErrNoMemory : msg_send(k, 0); }
// TFindHandleBase { TInt iFindHandle; TFullName iMatch }
int ng_noserver = 0;
static u32 *e_Find_ctor(u32 *t, const void *pattern)
{
    int n = d_len(pattern), i; const u16 *sp = (const u16 *)d_ptr(pattern);
    if (n > 255) n = 255;
    t[0] = 0; t[1] = 0x30000000u | (u32)n; t[2] = 256;
    for (i = 0; i < n; i++) ((u16 *)(t + 3))[i] = sp[i];
    return t;
}
static int e_FindServer_Next(u32 *t, u32 *full)
{
    char pat[64], q[64]; int i, n = 0, k;
    d_to_utf8(t + 1, pat, sizeof(pat));
    if (ng_noserver) return 0;
    for (i = 0; pat[i]; i++) if (pat[i] != '*') q[n++] = pat[i];
    q[n] = 0;
    for (i = (int)t[0]; i < SRV_MAX; i++) if (g_srv[i].srv && !ng_stricmp(g_srv[i].name, q)) {
        t[0] = (u32)i + 1;
        for (k = 0; g_srv[i].name[k]; k++) ((u16 *)(full + 2))[k] = (u8)g_srv[i].name[k];
        full[0] = (full[0] & 0xf0000000u) | (u32)k;
        return 0;
    }
    return KErrNotFound;
}
static int e_FindThread_Next(u32 *t, u32 *full)
{
    char pat[64], q[64]; int i, n = 0, k;
    d_to_utf8(t + 1, pat, sizeof(pat));
    for (i = 0; pat[i]; i++) if (pat[i] != '*') q[n++] = pat[i];
    q[n] = 0;
    if (!t[0] && !ng_stricmp(q, "ekern[100000b9]::supervisor")) { t[0] = 0x4b524e4cu; ((u16 *)(full + 2))[0] = 'k'; full[0] = (full[0] & 0xf0000000u) | 1u; return 0; }
    if (t[0] || !n || !ng_thread_find(q)) return KErrNotFound;
    t[0] = 1;
    for (k = 0; q[k]; k++) ((u16 *)(full + 2))[k] = (u8)q[k];
    full[0] = (full[0] & 0xf0000000u) | (u32)k;
    return 0;
}
static int e_Handle_OpenFind(u32 *h, const u32 *find, int owner);
// RChunk: plain memory from our heap; handle = 0x43000000 | index
#define CHK_MAX 16
static struct { void *p; int size, max, code; } g_chk[CHK_MAX];
static int g_low_used = 0;
static int e_Handle_OpenFind(u32 *h, const u32 *find, int owner)
{   // only the kernel thread the "Arena" launcher looks for is found (see e_FindThread_Next); give it a dummy handle
    (void)owner; if (find[0] != 0x4b524e4cu) return KErrNotFound;
    h[0] = 0x4b000001u; return 0;
}
// RDebug: the "Arena" launcher reads the MMU tables through it (0x41000000 page directory, 0x42000000 page tables) to
// find the physical page of its code chunk. We answer with a coarse-table descriptor and then the chunk's own address.
static int e_RDebug_Open(int a, int b, int c, unsigned d) { (void)a; (void)b; (void)c; (void)d; return 0; }
static void e_RDebug_Close(void) {}
static int e_RDebug_ReadMemory(u32 id, u32 addr, void *des, int len)
{
    u32 v = 0; int i; (void)id;
    if (addr >= 0x42000000u && addr < 0x43000000u) { for (i = CHK_MAX - 1; i > 0; i--) if (g_chk[i].p && g_chk[i].code == 1) { v = (u32)g_chk[i].p & ~0xfffu; break; } }
    else if (addr >= 0x41000000u && addr < 0x42000000u) v = 1;
    else { if (len > 0) { ng_memcpy(d_ptr(des), (const void *)addr, (u32)len); d_setlen(des, len); } return 0; }   // the game reads its own memory
    if (len > 4) len = 4;
    ng_memcpy(d_ptr(des), &v, (u32)len); d_setlen(des, len);

    return 0;
}
static int e_RDebug_WriteMemory(u32 id, u32 addr, const void *des, int len)
{   // games patch their own (read-only on the phone) code this way: Glimmerati, Asphalt 2, the "Arena" games. MMU tables: ignored.
    int n = d_len(des); (void)id; (void)len;
    if (addr >= 0x41000000u && addr < 0x43000000u) return 0;
    if (n <= 0) return 0;
    ng_memcpy((void *)addr, d_ptr(des), (u32)n);
    host_code_flush((void *)addr, (u32)n);
    if (n > 4) ng_log("RDebug::WriteMemory(%x, %d bytes)", addr, n);
    return 0;
}
static int e_RChunk_CreateLocal(int *h, int size, int max, int owner)
{
    int i; (void)owner;
    if (max < size) max = size;
    if (max > (24 << 20)) { ng_log("RChunk::CreateLocal: max %d cut to 24 MB", max); max = 24 << 20; if (size > max) size = max; }
    for (i = 1; i < CHK_MAX; i++) if (!g_chk[i].p) {
        g_chk[i].p = 0; g_chk[i].code = 0;
        if (max >= 0x100000 && ng_cur_thread && !g_low_used) {        // the data of a program started as a thread: such programs keep 24-bit pointers
            g_chk[i].p = host_low_alloc((u32)max);
            if (g_chk[i].p) { g_low_used = 1; g_chk[i].code = 2; ng_memset(g_chk[i].p, 0, (u32)max); }
            else ng_log("no memory below 16 MB for this program's data - it may fail");
        }
        if (!g_chk[i].p) g_chk[i].p = ng_allocz((u32)max);
        if (!g_chk[i].p) return KErrNoMemory;
        g_chk[i].size = size; g_chk[i].max = max; *h = 0x43000000 | i;
        ng_log("RChunk::CreateLocal(%d, max %d) -> %p", size, max, g_chk[i].p);
        return 0;
    }
    return KErrNoMemory;
}
static struct { char name[48]; int h; } g_gchunk[4];
static int e_RChunk_CreateGlobal(int *h, const void *name, int size, int max, int owner)
{
    int r = e_RChunk_CreateLocal(h, size, max, owner), i;
    if (!r) for (i = 0; i < 4; i++) if (!g_gchunk[i].h) { d_to_utf8(name, g_gchunk[i].name, sizeof(g_gchunk[i].name)); g_gchunk[i].h = *h; break; }
    return r;
}
int ng_chunk_find(const void *name) { char t[48]; int i; d_to_utf8(name, t, sizeof(t)); for (i = 0; i < 4; i++) if (g_gchunk[i].h && !ng_stricmp(g_gchunk[i].name, t)) return g_gchunk[i].h; return 0; }
static int e_RChunk_CreateLocalCode(int *h, int size, int max, int owner)
{
    int i; (void)owner;
    if (max < size) max = size;
    for (i = 1; i < CHK_MAX; i++) if (!g_chk[i].p) {
        g_chk[i].p = ng_exec_alloc((u32)max);
        if (!g_chk[i].p) return KErrNoMemory;
        g_chk[i].size = size; g_chk[i].max = max; g_chk[i].code = 1; *h = 0x43000000 | i;
        ng_log("RChunk::CreateLocalCode(%d, max %d) -> %p", size, max, g_chk[i].p);
        return 0;
    }
    return KErrNoMemory;
}
static void e_IMB_Range(void *a, void *b) { host_code_flush(a, (u32)((u8 *)b - (u8 *)a)); }
static int chk_of(int h) { int i = h & 0xffffff; return ((h >> 24) == 0x43 && i > 0 && i < CHK_MAX && g_chk[i].p) ? i : 0; }
static void *e_RChunk_Base(const int *h) { int i = chk_of(*h); return i ? g_chk[i].p : 0; }
static int e_RChunk_Size(const int *h) { int i = chk_of(*h); return i ? g_chk[i].size : 0; }
static int e_RChunk_MaxSize(const int *h) { int i = chk_of(*h); return i ? g_chk[i].max : 0; }
static int e_RChunk_Adjust(const int *h, int size) { int i = chk_of(*h); if (!i || size > g_chk[i].max) return KErrNoMemory; g_chk[i].size = size; return 0; }
void ng_chunk_close(int h) { int i = chk_of(h); if (i) { if (g_chk[i].code == 2) g_low_used = 0; if (!g_chk[i].code) ng_free(g_chk[i].p); g_chk[i].p = 0; g_chk[i].code = 0; } }
static void e_WaitForRequest(int *status) { ng_wait_request(status); }
static void e_WaitForRequest2(int *s1, int *s2) { int guard = 0; while (*s1 == KRequestPending && *s2 == KRequestPending && guard++ < 100000) { int t = KRequestPending; int id = 0; (void)id; ng_wait_request(*s1 == KRequestPending && *s2 == KRequestPending ? &t : s1); if (t == KRequestPending) break; } }
// RNotifier: dialogs are answered at once (first button)
static u32 *e_RNotifier_ctor(u32 *t) { t[0] = 0; return t; }
static int e_RNotifier_Connect(u32 *t) { t[0] = 0x4e000001; return 0; }
static void e_RNotifier_Notify(u32 *t, const void *l1, const void *l2, const void *b1, const void *b2, int *button, int *status)
{ (void)t; (void)b1; (void)b2; ng_log("RNotifier::Notify: %S / %S", l1, l2); if (button) *button = 0; *status = 0; ng_request_completed(status); }
// single game thread: locks always succeed
// Locks. Handle = 0x4d000100 | index. A mutex / critical section may be taken again by its owner; a wait that could
// never end (no other thread exists to release it) is passed through, as it was when there was one thread only.
#define LK_MAX 96
static struct { int kind; int count; int owner; } g_lk[LK_MAX];       // kind 1 mutex, 2 semaphore
static int lk_new(int kind, int count) { int i; for (i = 1; i < LK_MAX; i++) if (!g_lk[i].kind) { g_lk[i].kind = kind; g_lk[i].count = count; g_lk[i].owner = -1; return 0x4d000100 | i; } return 0x4d000001; }
static int lk_of(const int *h) { u32 v = (u32)*h; return ((v & 0xffffff00) == 0x4d000100 && (v & 0xff) < LK_MAX) ? (int)(v & 0xff) : 0; }
void ng_lock_close(int h) { int i = lk_of(&h); if (i) g_lk[i].kind = 0; }
static int e_Lock_CreateLocal(int *h, int a) { (void)a; *h = lk_new(1, 0); return 0; }
static int e_Sem_CreateLocal(int *h, int count, int owner) { (void)owner; *h = lk_new(2, count); return 0; }
static void e_Mutex_Wait(int *h)
{
    int i = lk_of(h); if (!i) return;
    while (g_lk[i].count > 0 && g_lk[i].owner != ng_cur_thread) {
        if (ng_thread_count() < 2) break;
        ng_thread_poll();
    }
    g_lk[i].owner = ng_cur_thread; g_lk[i].count++;
}
static void e_Mutex_Signal(int *h) { int i = lk_of(h); ng_activity++; if (i && g_lk[i].count > 0) { if (!--g_lk[i].count) g_lk[i].owner = -1; } }
static void e_Sem_Wait(int *h)
{
    int i = lk_of(h); if (!i) return;
    while (g_lk[i].count <= 0) {
        if (ng_thread_count() < 2) { g_lk[i].count = 1; break; }
        ng_thread_poll();
    }
    g_lk[i].count--;
}
static void e_Sem_Signal(int *h) { int i = lk_of(h); ng_activity++; if (i) g_lk[i].count++; }
static int e_Sem_CreateGlobal(int *h, const void *name, int count, int owner) { (void)name; (void)owner; *h = lk_new(2, count); return 0; }
static void e_Sem_SignalN(int *h, int n) { int i = lk_of(h); if (i) g_lk[i].count += n; }
static u32 *e_Handle_ctor(u32 *t) { t[0] = 0; return t; }
static u32 e_RThread_Id(const int *h) { int i = thr_of(h); return (u32)(i < 0 ? 0 : i) + 1; }
static int e_UserHal_TickPeriod(int *us) { *us = 15625; return 0; }
static int e_UserHal_MachineInfo(void *des) { int n = d_max(des); u32 *m = (u32 *)d_ptr(des); ng_memset(m, 0, (u32)n); if (n > 0x50) n = 0x50; if (n >= 0x50) { m[1] = 1; m[2] = 1; m[3] = 1; m[4] = 176; m[5] = 208; m[6] = 176; m[7] = 208; m[8] = 35; m[9] = 41; m[17] = 104000; m[18] = 100; m[19] = 4096; } d_setlen(des, n); return 0; }   // TMachineInfoV1
static u32 *e_TVersion_def(u32 *t) { t[0] = 0; return t; }
static u32 *e_TVersion_3(u32 *t, int maj, int min, int build) { t[0] = (u32)(maj & 255) | ((u32)(min & 255) << 8) | ((u32)(build & 0xffff) << 16); return t; }
static void e_RProcess_CommandLine(const int *h, void *des) { (void)h; d_setlen(des, 0); }
static void e_RProcess_FileName(u16 *ret, const int *h) { int i; (void)h; ret[0] = 0; ret[1] = 0; ((u32 *)ret)[0] = 0; for (i = 0; ng_process_file[i] && i < 255; i++) ((u16 *)ret)[2 + i] = (u8)ng_process_file[i]; ((u32 *)ret)[0] = (u32)i; ng_log("RProcess::FileName -> %s", ng_process_file); }   // TFileName = TBuf<256>: length word (type 0), then text
static int e_zero0(void) { return 0; }
static CArrFix *e_CAF_int_ctor(CArrFix *a, int gran) { return e_CAF_ctor(a, 0, 4, gran); }
static u32 g_trapcleanup[8];
static void *e_TrapCleanup_dtor(void *t, int flags) { (void)flags; return t; }
static void *vt_TrapCleanup[] = { 0, 0, e_TrapCleanup_dtor };
static void *e_TrapCleanup_New(void) { g_trapcleanup[0] = (u32)vt_TrapCleanup; return g_trapcleanup; }      // a cleanup stack always exists here
static int e_User_StringLength8(const u8 *s) { int n = 0; while (s[n]) n++; return n; }
static int e_User_StringLength16(const u16 *s) { int n = 0; while (s[n]) n++; return n; }
static u32 *e_TUidType_3(u32 *t, u32 a, u32 b, u32 c) { t[0] = a; t[1] = b; t[2] = c; return t; }
static u32 *e_TUidType_def(u32 *t) { t[0] = t[1] = t[2] = 0; return t; }
static int e_LockedInc(int *v) { int o = *v; *v = o + 1; return o; }
static int e_LockedDec(int *v) { int o = *v; *v = o - 1; return o; }
static s64 *e_TInt64_as_int(s64 *t, int v) { *t = v; return t; }
static void e_nop0(void) {}
// RLibrary: old-ABI libraries from the game's folder
typedef struct { u32 magic; char dll[40]; } SysLib;
static int e_RLibrary_Load(int *h, const void *name, const void *path)
{
    char p[400], dn[40], u8[300]; int i, n, s0;
    void *lib = 0;
    (void)path;
    d_to_utf8(name, u8, sizeof(u8));
    n = ng_strlen(u8); s0 = 0;
    for (i = 0; i < n; i++) if (u8[i] == '\\' || u8[i] == '/' || u8[i] == ':') s0 = i + 1;
    for (i = 0; i < 39 && u8[s0 + i] && u8[s0 + i] != '.' && u8[s0 + i] != '[' && u8[s0 + i] != '{'; i++) dn[i] = (char)((u8[s0 + i] >= 'a' && u8[s0 + i] <= 'z') ? u8[s0 + i] - 32 : u8[s0 + i]);
    dn[i] = 0;
    if (!ng_is_system_dll(dn)) {
        ng_snprintf(p, sizeof(p), "%s/%s", ng_gamedir, u8 + s0);
        lib = ng_lib_load(p, dn);
        if (!lib) { ng_snprintf(p, sizeof(p), "%s/bin/%s", ng_gamedir, u8 + s0); lib = ng_lib_load(p, dn); }
        if (!lib) { ng_snprintf(p, sizeof(p), "%s/../_libs/%s", ng_gamedir, u8 + s0); lib = ng_lib_load(p, dn); }
    }
    if (!lib && !ng_is_system_dll(dn) && n > 2 && u8[1] == ':' && (u8[0] | 32) != 'z') {
        // asked by full path on C:/E: and not shipped with the game: EKA1 fails the load. Games probe optional DLLs this way
        // (c:\system\cwdynlog.dll in Gameloft and "Arena" games) and call into them only when it succeeds. Bare names
        // (BIGINT.DLL, BTEXTNOTIFIERS.DLL...) are phone ROM libraries: those keep the stub handle below.
        ng_log("RLibrary::Load(%s) -> not found", u8);
        *h = 0; return KErrNotFound;
    }
    if (!lib) {
        // a system library (ours) or one we do not have: hand out a handle whose functions are bound one by one on Lookup
        SysLib *sl = (SysLib *)ng_allocz(sizeof(SysLib));
        if (!sl) { *h = 0; return KErrNoMemory; }
        sl->magic = 0x4c535953; ng_snprintf(sl->dll, sizeof(sl->dll), "%s", dn);
        ng_log("RLibrary::Load(%s) -> %s", u8, ng_is_system_dll(dn) ? "system library (ours)" : "not found, all its functions are stubs");
        *h = (int)sl;
        return 0;
    }
    ng_log("RLibrary::Load(%s) -> old library loaded", u8);
    *h = (int)lib;
    return 0;
}
static void *e_RLibrary_Lookup(const int *h, int ord)
{
    SysLib *sl = (SysLib *)*h;
    if ((u32)sl < 0x10000 || (u32)sl >= 0xf0000000u) { ng_log("RLibrary::Lookup(%d) on handle %p we never gave out", ord, (void *)sl); return 0; }
    if (sl->magic == 0x4c535953) return ng_sys_import(sl->dll, (u32)ord);
    return ng_lib_lookup((void *)*h, ord);
}
static void e_RLibrary_Close(int *h) { *h = 0; }
// RLibrary::Type: the three UIDs from the library's header; launchers check the second one before using a DLL
static void e_RLibrary_Type(u32 *ret, const int *h) { u32 v = (u32)*h; const u32 *u = (v < 0x10000 || v >= 0xf0000000u || ((SysLib *)v)->magic == 0x4c535953) ? 0 : ng_lib_uids((void *)v); int i; for (i = 0; i < 3; i++) ret[i] = u ? u[i] : 0; }
static u32 *e_TUidType_at(u32 *t, int i) { return t + i; }
// BaflUtils::DriveAndPathFromFullName: everything up to and including the last backslash
static void e_Bafl_DriveAndPath(u32 *ret, const void *d) { const u16 *p = (const u16 *)d_ptr(d); int n = d_len(d); while (n > 0 && p[n - 1] != '\\') n--; if (n > 256) n = 256; ng_memcpy(ret + 2, p, (u32)n * 2); ret[1] = 256; ret[0] = (3u << 28) | (u32)n; }   // returns a TFileName: the caller appends to it
static u32 *e_TPtr16_hbuf(u32 *t, u32 *h, int max) { t[0] = (4u << 28) | (h[0] & 0x0fffffffu); t[1] = (u32)max; t[2] = (u32)h; return t; }
// TDateTime { year, month 0-11, day 0-30, hour, minute, second, microsecond } <-> TTime
static u32 *e_TDateTime_ctor(u32 *t, int y, int mo, int d, int h, int mi, int sec, int us) { t[0] = (u32)y; t[1] = (u32)mo; t[2] = (u32)d; t[3] = (u32)h; t[4] = (u32)mi; t[5] = (u32)sec; t[6] = (u32)us; return t; }
static s64 ng_civil_us(const int *t)
{
    int m = t[1] + 1, y = t[0] - (m <= 2), era = (y >= 0 ? y : y - 399) / 400;
    u32 yoe = (u32)(y - era * 400), doy = (153u * (u32)(m > 2 ? m - 3 : m + 9) + 2) / 5 + (u32)t[2], doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    s64 days = (s64)era * 146097 + doe + 60;
    return ((days * 24 + t[3]) * 3600 + (s64)t[4] * 60 + t[5]) * 1000000 + t[6];
}
static s64 *e_TTime_fromDT(s64 *t, const int *dt) { *t = ng_civil_us(dt); return t; }
// TTime::Set("YYYYMMDD:HHMMSS.MMMMMM"), month and day count from 0
static int e_TTime_Set(s64 *t, const void *d)
{
    const u16 *p = (const u16 *)d_ptr(d); int n = d_len(d), i, v[7] = { 0 }; static const u8 w[7] = { 4, 2, 2, 2, 2, 2, 6 };
    int k, at = 0;
    for (k = 0; k < 7 && at < n; k++) {
        if (p[at] == ':' || p[at] == '.') at++;
        for (i = 0; i < w[k] && at < n && p[at] >= '0' && p[at] <= '9'; i++, at++) v[k] = v[k] * 10 + (p[at] - '0');
    }
    if (k < 3) return KErrGeneral;
    *t = ng_civil_us(v); return 0;
}
static void e_UserSvr_DllFileName(int h, void *des) { int t = 0; (void)h; void e_RLibrary_FileName(const int *, void *); e_RLibrary_FileName(&t, des); }
// RLibrary::FileName: games take DriveAndPath() of it to find their data. Ours live next to the app, system ones on Z:
void e_RLibrary_FileName(const int *h, void *des)
{
    char b[200]; SysLib *sl = (SysLib *)*h; u16 w[200]; int i;
    b[0] = 0;
    if ((u32)sl < 0x10000 || (u32)sl >= 0xf0000000u) ng_snprintf(b, sizeof(b), "C:\\system\\apps\\%s\\%s.APP", ng_appname, ng_appname);     // not a handle we gave out: the app itself
    else if (sl->magic == 0x4c535953) ng_snprintf(b, sizeof(b), "Z:\\system\\libs\\%s.DLL", sl->dll);
    else ng_snprintf(b, sizeof(b), "C:\\system\\apps\\%s\\%s.DLL", ng_appname, ng_lib_name((void *)*h));
    for (i = 0; b[i] && i < 199; i++) w[i] = (u8)b[i];
    d_setlen(des, 0); append16(des, w, i);
}
static void *e_RLibrary_EntryPoint(const int *h) { return e_RLibrary_Lookup(h, 1); }


// ---------------------------------------------------------------- compat batch 08.12 (Civilization / Warhammer and others)
// RArrayBase { iCount, iEntries, iEntrySize, iKeyOffset, iAllocated, iGranularity } (EKA1, 24 bytes; Count() is inline)
typedef struct { int count; u8 *entries; int esize; int keyoff; int allocated; int gran; } RArr;
static RArr *e_RA_ctor(RArr *a, int esize) { a->count = 0; a->entries = 0; a->esize = esize > 0 ? esize : 4; a->keyoff = 0; a->allocated = 0; a->gran = 8; return a; }
static RArr *e_RA_ctor_g(RArr *a, int esize, int gran) { e_RA_ctor(a, esize); a->gran = gran > 0 ? gran : 8; return a; }
static int ra_grow(RArr *a)
{
    if (a->count < a->allocated) return 0;
    int na = a->allocated + (a->gran > 0 ? a->gran : 8);
    u8 *n = (u8 *)ng_alloc((u32)(na * a->esize));
    if (!n) return KErrNoMemory;
    if (a->entries) { ng_memcpy(n, a->entries, (u32)(a->count * a->esize)); ng_free(a->entries); }
    a->entries = n; a->allocated = na;
    return 0;
}
static int e_RA_Append(RArr *a, const void *p) { int r = ra_grow(a); if (r) return r; ng_memcpy(a->entries + a->count * a->esize, p, (u32)a->esize); a->count++; return 0; }
static int e_RA_Insert(RArr *a, const void *p, int pos)
{
    int r = ra_grow(a); if (r) return r;
    if (pos < 0 || pos > a->count) pos = a->count;
    ng_memmove(a->entries + (pos + 1) * a->esize, a->entries + pos * a->esize, (u32)((a->count - pos) * a->esize));
    ng_memcpy(a->entries + pos * a->esize, p, (u32)a->esize); a->count++;
    return 0;
}
static void *e_RA_At(const RArr *a, int i) { if (i < 0 || i >= a->count) ng_fatal("RArray index %d of %d", i, a->count); return a->entries + i * a->esize; }
static int e_RA_Count(const RArr *a) { return a->count; }
static void e_RA_Remove(RArr *a, int i) { if (i < 0 || i >= a->count) return; ng_memmove(a->entries + i * a->esize, a->entries + (i + 1) * a->esize, (u32)((a->count - i - 1) * a->esize)); a->count--; }
static void e_RA_Reset(RArr *a) { ng_free(a->entries); a->entries = 0; a->count = 0; a->allocated = 0; }
static int e_RA_Find(const RArr *a, const void *p)
{
    int i, k; const u8 *q = (const u8 *)p + a->keyoff;
    for (i = 0; i < a->count; i++) { const u8 *e = a->entries + i * a->esize + a->keyoff; for (k = 0; k < 4 && e[k] == q[k]; k++) ; if (k == 4) return i; }
    return KErrNotFound;
}
static void e_RA_Compress(RArr *a) { (void)a; }
// HBufC8 = { length word, data }
static u32 *e_HBufC8_assign_z(u32 *h, const u8 *z) { int n = 0; while (z[n]) n++; ng_memmove(h + 1, z, (u32)n); h[0] = (u32)n; return h; }
static u32 *e_HBufC8_assign(u32 *h, const void *d) { int n = d_len(d); ng_memmove(h + 1, d_ptr(d), (u32)n); h[0] = (u32)n; return h; }
#define NG_WS(c) ((c) == ' ' || (c) == '\t' || (c) == '\n' || (c) == '\r')
static void e_TrimRight16(void *t) { u16 *p = (u16 *)d_ptr(t); int l = d_len(t); while (l > 0 && NG_WS(p[l - 1])) l--; d_setlen(t, l); }
static void e_TrimRight8(void *t) { u8 *p = (u8 *)d_ptr(t); int l = d_len(t); while (l > 0 && NG_WS(p[l - 1])) l--; d_setlen(t, l); }
static void e_TrimLeft16(void *t) { u16 *p = (u16 *)d_ptr(t); int l = d_len(t), a = 0; while (a < l && NG_WS(p[a])) a++; ng_memmove(p, p + a, (u32)(l - a) * 2); d_setlen(t, l - a); }
static void e_Append8_d16(void *t, const void *s)
{
    int n = d_len(s), l = d_len(t), m = d_max(t), i; const u16 *q = (const u16 *)d_ptr(s); u8 *p = (u8 *)d_ptr(t);
    if (l + n > m) n = m - l;
    for (i = 0; i < n; i++) p[l + i] = (u8)q[i];
    d_setlen(t, l + n);
}
// CDesC16Array(Flat): CArrayFixBase of HBufC16* (24 bytes) + MDesC16Array vptr at +24
typedef struct { CArrFix a; void **mvt; } CDesArr;
static int dca_count(const void *m) { return ((const CDesArr *)((const u8 *)m - 24))->a.count; }
static u32 *dca_point(u32 *ret, const void *m, int i)
{
    const CDesArr *d = (const CDesArr *)((const u8 *)m - 24); u32 *h;
    if (i < 0 || i >= d->a.count) ng_fatal("CDesC16Array index %d of %d", i, d->a.count);
    h = ((u32 **)d->a.data)[i];
    ret[0] = (1u << 28) | h[0]; ret[1] = (u32)(h + 1);
    return ret;
}
static void dca_freeall(CDesArr *d) { int i; for (i = 0; i < d->a.count; i++) ng_free(((void **)d->a.data)[i]); }
static void *dca_dtor(CDesArr *d, int flags) { dca_freeall(d); return e_CAF_dtor(&d->a, flags); }
static void *vt_DesArr[] = { 0, 0, dca_dtor };
static void *vt_DesArrM[] = { (void *)-24, 0, dca_count, dca_point };
static CDesArr *e_DesArr_ctor(CDesArr *d, int gran) { e_CAF_ctor(&d->a, 0, 4, gran); d->a.vt = vt_DesArr; d->mvt = vt_DesArrM; return d; }
static void e_DesArr_InsertL(CDesArr *d, int pos, const void *des)
{
    int n = d_len(des); u32 *h = (u32 *)hbuf_new(n, 2);
    if (!h) ng_leave(KErrNoMemory);
    ng_memmove(h + 1, d_ptr(des), (u32)n * 2); h[0] = (u32)n;
    e_CAF_InsertL(&d->a, pos, &h);
}
static void e_DesArr_AppendL(CDesArr *d, const void *des) { e_DesArr_InsertL(d, d->a.count, des); }
// CCoeEnv::ReadDesC16/8ArrayResourceL. Resource: WORD count, then LTEXTs (length byte; 16-bit text is padded to an even offset).
static u32 *dca8_point(u32 *ret, const void *m, int i)
{
    const CDesArr *d = (const CDesArr *)((const u8 *)m - 24); u32 *h;
    if (i < 0 || i >= d->a.count) ng_fatal("CDesC8Array index %d of %d", i, d->a.count);
    h = ((u32 **)d->a.data)[i];
    ret[0] = (1u << 28) | h[0]; ret[1] = (u32)(h + 1);
    return ret;
}
static void *vt_DesArr8M[] = { (void *)-24, 0, dca_count, dca8_point };
void *ng_desarray_from_resource(const u8 *p, int len, int wide)
{
    CDesArr *d = (CDesArr *)ng_allocz(sizeof(CDesArr)); int i, n, off = 2;
    if (!d) return 0;
    e_DesArr_ctor(d, 8);
    if (!wide) d->mvt = vt_DesArr8M;
    n = len >= 2 ? p[0] | (p[1] << 8) : 0;
    for (i = 0; i < n && off < len; i++) {
        int c = p[off++], bytes = c * (wide ? 2 : 1); u32 *h;
        if (wide && c && (off & 1)) off++;
        if (off + bytes > len) break;
        h = (u32 *)ng_alloc(4 + (u32)bytes + 2);
        if (!h) break;
        h[0] = (u32)c; ng_memcpy(h + 1, p + off, (u32)bytes); off += bytes;
        e_CAF_InsertL(&d->a, d->a.count, &h);
    }
    return d;
}
static void e_DesArr_Reset(CDesArr *d) { dca_freeall(d); e_CAF_Reset(&d->a); }
static void e_DesArr_DeleteN(CDesArr *d, int i, int n) { int k; for (k = i; k < i + n && k < d->a.count; k++) ng_free(((void **)d->a.data)[k]); e_CAF_DeleteN(&d->a, i, n); }
static void e_DesArr_Delete(CDesArr *d, int i) { e_DesArr_DeleteN(d, i, 1); }
static int e_DesArr_MdcaCount(const CDesArr *d) { return d->a.count; }
static u32 *e_DesArr_MdcaPoint(u32 *ret, const CDesArr *d, int i) { return dca_point(ret, &d->mvt, i); }
static int e_DesArr_Find(const CDesArr *d, const void *des, int *pos, int cmp)
{
    int i, n = d_len(des); const u16 *q = (const u16 *)d_ptr(des);
    for (i = 0; i < d->a.count; i++) {
        const u32 *h = ((u32 **)d->a.data)[i]; const u16 *p = (const u16 *)(h + 1); int k;
        if ((int)h[0] != n) continue;
        for (k = 0; k < n; k++) { u16 x = p[k], y = q[k]; if (cmp) { if (x >= 'a' && x <= 'z') x -= 32; if (y >= 'a' && y <= 'z') y -= 32; } if (x != y) break; }
        if (k == n) { *pos = i; return 0; }
    }
    *pos = d->a.count; return 1;
}
static void *hbuf_newmax(int max, int width) { u32 *h = (u32 *)hbuf_new(max, width); if (h) { h[0] = (u32)max; ng_memset(h + 1, 0, (u32)max * width); } return h; }
static void *e_HBufC8_NewMax(int max) { return hbuf_newmax(max, 1); }
static void *e_HBufC8_NewMaxL(int max) { void *h = hbuf_newmax(max, 1); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_HBufC8_NewMaxLC(int max) { void *h = e_HBufC8_NewMaxL(max); ng_cleanup_push(2, h, 0); return h; }
static void *e_HBufC16_NewMax(int max) { return hbuf_newmax(max, 2); }
static void *e_HBufC16_NewMaxL(int max) { void *h = hbuf_newmax(max, 2); if (!h) ng_leave(KErrNoMemory); return h; }
static void *e_HBufC16_NewMaxLC(int max) { void *h = e_HBufC16_NewMaxL(max); ng_cleanup_push(2, h, 0); return h; }
// TTime (microseconds since 1 Jan 0 AD, proleptic Gregorian) -> TDateTime { iYear, iMonth 0-11, iDay 0-30, iHour, iMinute, iSecond, iMicroSecond }
int *e_TTime_DateTime(int *dt, const s64 *t)
{
    s64 us = *t; s64 days = us / 86400000000LL; s64 rem = us - days * 86400000000LL;
    if (rem < 0) { rem += 86400000000LL; days--; }
    // days since 0000-03-01 based civil algorithm (Howard Hinnant), shifted: 0000-01-01 is day 0 here
    s64 z = days - 60;   // 0000-01-01 -> 0000-03-01 is 31+29 days (year 0 is leap)
    s64 era = (z >= 0 ? z : z - 146096) / 146097;
    u32 doe = (u32)(z - era * 146097);
    u32 yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    s64 y = (s64)yoe + era * 400;
    u32 doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    u32 mp = (5 * doy + 2) / 153;
    u32 d = doy - (153 * mp + 2) / 5;          // 0-based
    u32 m = mp < 10 ? mp + 3 : mp - 9;         // 1..12
    if (m <= 2) y++;
    dt[0] = (int)y; dt[1] = (int)m - 1; dt[2] = (int)d;
    dt[3] = (int)(rem / 3600000000LL); rem %= 3600000000LL;
    dt[4] = (int)(rem / 60000000); rem %= 60000000;
    dt[5] = (int)(rem / 1000000); dt[6] = (int)(rem % 1000000);
    return dt;
}
#define I(n, f) { n, (void *)f, 0 }
const NgImp ng_imps_euser[] = {
    I("DateTime__C5TTime", e_TTime_DateTime),
    I("NewMax__6HBufC8i", e_HBufC8_NewMax), I("NewMaxL__6HBufC8i", e_HBufC8_NewMaxL), I("NewMaxLC__6HBufC8i", e_HBufC8_NewMaxLC),
    I("NewMax__7HBufC16i", e_HBufC16_NewMax), I("NewMaxL__7HBufC16i", e_HBufC16_NewMaxL), I("NewMaxLC__7HBufC16i", e_HBufC16_NewMaxLC),
    I("__10RArrayBasei", e_RA_ctor), I("__10RArrayBaseii", e_RA_ctor_g), I("Append__10RArrayBasePCv", e_RA_Append), I("Insert__10RArrayBasePCvi", e_RA_Insert),
    I("At__C10RArrayBasei", e_RA_At), I("Count__C10RArrayBase", e_RA_Count), I("Remove__10RArrayBasei", e_RA_Remove), I("Reset__10RArrayBase", e_RA_Reset), I("Close__10RArrayBase", e_RA_Reset),
    I("Find__C10RArrayBasePCv", e_RA_Find), I("Compress__10RArrayBase", e_RA_Compress),
    I("__as__6HBufC8PCUc", e_HBufC8_assign_z), I("__as__6HBufC8RC6TDesC8", e_HBufC8_assign), I("TrimRight__6TDes16", e_TrimRight16), I("TrimRight__5TDes8", e_TrimRight8), I("TrimLeft__6TDes16", e_TrimLeft16),
    I("Append__5TDes8RC7TDesC16", e_Append8_d16),
    I("__16CDesC16ArrayFlati", e_DesArr_ctor), I("__15CDesC16ArraySegi", e_DesArr_ctor), I("AppendL__12CDesC16ArrayRC7TDesC16", e_DesArr_AppendL), I("InsertL__12CDesC16ArrayiRC7TDesC16", e_DesArr_InsertL),
    I("Reset__12CDesC16Array", e_DesArr_Reset), I("Delete__12CDesC16Arrayi", e_DesArr_Delete), I("Delete__12CDesC16Arrayii", e_DesArr_DeleteN),
    I("MdcaCount__C12CDesC16Array", e_DesArr_MdcaCount), I("MdcaPoint__C12CDesC16Arrayi", e_DesArr_MdcaPoint), I("__vc__C12CDesC16Arrayi", e_DesArr_MdcaPoint),
    I("Find__C12CDesC16ArrayRC7TDesC16Ri11TKeyCmpText", e_DesArr_Find),
    I("DllSetTls__7UserSvriPv", e_DllSetTls), I("DllTls__7UserSvri", e_DllTls), I("DllFreeTls__7UserSvri", e_DllFreeTls),
    I("CreateLocal__6RChunkii10TOwnerType", e_RChunk_CreateLocal), I("CreateGlobal__6RChunkRC7TDesC16ii10TOwnerType", e_RChunk_CreateGlobal), I("CreateLocalCode__6RChunkii10TOwnerType", e_RChunk_CreateLocalCode),
    I("Base__C6RChunk", e_RChunk_Base), I("Size__C6RChunk", e_RChunk_Size), I("MaxSize__C6RChunk", e_RChunk_MaxSize), I("Adjust__C6RChunki", e_RChunk_Adjust),
    I("WaitForRequest__4UserR14TRequestStatus", e_WaitForRequest), I("WaitForRequest__4UserR14TRequestStatusT1", e_WaitForRequest2),
    I("__9RNotifier", e_RNotifier_ctor), I("Connect__9RNotifier", e_RNotifier_Connect), I("Notify__9RNotifierRC7TDesC16N31RiR14TRequestStatus", e_RNotifier_Notify),
    I("CreateLocal__6RMutex10TOwnerType", e_Lock_CreateLocal), I("Wait__6RMutex", e_Mutex_Wait), I("Signal__6RMutex", e_Mutex_Signal),
    I("CreateLocal__10RSemaphorei10TOwnerType", e_Sem_CreateLocal), I("Wait__10RSemaphore", e_Sem_Wait), I("Signal__10RSemaphore", e_Sem_Signal), I("Signal__10RSemaphorei", e_Sem_SignalN),
    I("__16RCriticalSection", e_Handle_ctor), I("CreateLocal__16RCriticalSection10TOwnerType", e_Lock_CreateLocal), I("Wait__16RCriticalSection", e_Mutex_Wait),
    I("Signal__16RCriticalSection", e_Mutex_Signal), I("__7RThread", e_Handle_ctor), I("Create__7RThreadRC7TDesC16PFPv_iiP5RHeapPv10TOwnerType", e_RThread_Create), I("SetInitialParameter__7RThreadPv", e_RThread_SetInitialParameter), I("Resume__C7RThread", e_RThread_Resume), I("QueryVersionSupported__4UserRC8TVersionT1", e_QueryVersion), I("Open__7RThreadRC7TDesC1610TOwnerType", e_RThread_Open),
    I("CreateGlobal__10RSemaphoreRC7TDesC16i10TOwnerType", e_Sem_CreateGlobal), I("Complete__C8RMessagei", e_RMessage_Complete),
    I("__7CServeriQ27CServer11TServerType", e_CServer_ctor), I("_._7CServer", e_CServer_dtor), I("DoCancel__7CServer", e_CServer_DoCancel), I("RunL__7CServer", e_CServer_RunL),
    I("StartL__7CServerRC7TDesC16", e_CServer_StartL), I("Start__7CServerRC7TDesC16", e_CServer_Start),
    I("__8CSessionG7RThread", e_CSession_ctor), I("__16CSharableSession", e_CSession_ctor), I("_._8CSession", e_CSession_dtor), I("_._16CSharableSession", e_CSession_dtor),
    I("CreateL__16CSharableSessionRC7CServer", e_CSession_CreateL), I("CreateL__8CSessionRC7CServer", e_CSession_CreateL), I("CountResources__16CSharableSession", e_CSession_CountResources),
    I("Panic__C8CSessionRC7TDesC16i", e_CSession_Panic), I("CreateSession__12RSessionBaseRC7TDesC16RC8TVersioni", e_Session_Create),
    I("SendReceive__C12RSessionBaseiPv", e_Session_SendReceive), I("SendReceive__C12RSessionBaseiPvR14TRequestStatus", e_Session_SendReceiveA), I("Send__C12RSessionBaseiPv", e_Session_Send),
    I("__15TFindHandleBaseRC7TDesC16", e_Find_ctor), I("Next__11TFindServerRt4TBuf1i256", e_FindServer_Next), I("Next__11TFindThreadRt4TBuf1i256", e_FindThread_Next), I("Open__11RHandleBaseRC15TFindHandleBase10TOwnerType", e_Handle_OpenFind), I("Open__6RDebugiiiUi", e_RDebug_Open), I("Close__6RDebug", e_RDebug_Close), I("ReadMemory__6RDebugG9TThreadIdUiR5TDes8i", e_RDebug_ReadMemory), I("WriteMemory__6RDebugG9TThreadIdUiR6TDesC8i", e_RDebug_WriteMemory), I("Create__7RThreadRC7TDesC16PFPv_iiiiPv10TOwnerType", e_RThread_Create2),
    I("SetPriority__C7RThread15TThreadPriority", e_RThread_nop), I("Logon__C7RThreadR14TRequestStatus", e_RThread_Logon), I("ExitReason__C7RThread", e_RThread_ExitReason),
    I("ExitType__C7RThread", e_RThread_ExitType), I("Kill__7RThreadi", e_RThread_Kill), I("Terminate__7RThreadi", e_RThread_Kill), I("Suspend__C7RThread", e_RThread_Suspend), I("Id__C7RThread", e_RThread_Id), I("__8RProcess", e_Handle_ctor),
    I("TickPeriod__7UserHalR27TTimeIntervalMicroSeconds32", e_UserHal_TickPeriod), I("MachineInfo__7UserHalR5TDes8", e_UserHal_MachineInfo),
    I("__8TVersion", e_TVersion_def), I("__8TVersioniii", e_TVersion_3), I("CommandLine__C8RProcessR6TDes16", e_RProcess_CommandLine), I("FileName__C8RProcess", e_RProcess_FileName),
    I("LoadPhysicalDevice__4UserRC7TDesC16", e_zero0), I("LoadLogicalDevice__4UserRC7TDesC16", e_zero0), I("StartC32__Fv", e_zero0),
    I("__t13CArrayFixFlat1Zii", e_CAF_int_ctor), I("__t13CArrayFixFlat1ZG4TUidi", e_CAF_int_ctor),
    I("StringLength__4UserPCUc", e_User_StringLength8), I("StringLength__4UserPCUs", e_User_StringLength16),
    I("__8TUidTypeG4TUidN21", e_TUidType_3), I("__8TUidType", e_TUidType_def),
    I("LockedInc__4UserRi", e_LockedInc), I("LockedDec__4UserRi", e_LockedDec), I("__as__6TInt64i", e_TInt64_as_int),
    I("CompressAllHeaps__4User", e_nop0), I("Check__12CleanupStackPv", e_nop0), I("Heap__4User", e_Heap_self), I("Heap__7RThread", e_Heap_self), I("SwitchHeap__4UserP5RHeap", e_Heap_self), I("ChunkHeap__8UserHeapPC7TDesC16iii", e_UserHeap_ChunkHeap), I("Alloc__5RHeapi", e_RHeap_Alloc), I("AllocL__5RHeapi", e_RHeap_AllocL), I("AllocLC__5RHeapi", e_RHeap_AllocLC), I("AllocLen__C5RHeapPCv", e_RHeap_AllocLen), I("AllocLen__4UserPCv", e_User_AllocLen), I("Base__C5RHeap", e_RHeap_Base), I("Free__5RHeapPv", e_RHeap_Free), I("ReAlloc__5RHeapPvii", e_RHeap_ReAlloc), I("Open__5RHeap", e_RHeap_zero), I("Close__5RHeap", e_RHeap_zero), I("Compress__5RHeap", e_RHeap_zero),
    I("EntryPoint__C8RLibrary", e_RLibrary_EntryPoint), I("FileName__C8RLibrary", e_RLibrary_FileName), I("DllFileName__7UserSvriR6TDes16", e_UserSvr_DllFileName), I("Load__8RLibraryRC7TDesC16T1", e_RLibrary_Load), I("Load__8RLibraryRC7TDesC16RC8TUidType", e_RLibrary_Load), I("IMB_Range__4UserPvT1", e_IMB_Range), I("Lookup__C8RLibraryi", e_RLibrary_Lookup), I("EntryPoint__C8RLibrary", e_RLibrary_EntryPoint), I("Close__8RLibrary", e_RLibrary_Close),
    I("memset", e_memset), I("memcpy", e_memcpy), I("memmove", e_memcpy),
    I("newL__5CBaseUi", e_newL), I("__nw__5CBaseUi", e_nw_cbase), I("__nw__5CBaseUi6TLeave", e_newL),
    I("AllocL__4Useri", e_AllocL), I("Alloc__4Useri", e_Alloc), I("AllocLC__4Useri", e_UserAllocLC), I("AllocZL__4Useri", e_AllocZL),
    I("Free__4UserPv", e_Free), I("ReAllocL__4UserPvi", e_ReAllocL), I("ReAlloc__4UserPvi", e_ReAlloc),
    I("__builtin_new", e_builtin_new), I("__builtin_delete", e_builtin_delete), I("__builtin_vec_new", e_builtin_new), I("__builtin_vec_delete", e_builtin_delete),
    I("Copy__3MemPvPCvi", e_Mem_Copy), I("Move__3MemPvPCvi", e_Mem_Move), I("FillZ__3MemPvi", e_Mem_FillZ), I("Fill__3MemPviG5TChar", e_Mem_Fill),
    I("Compare__3MemPCUciT1i", e_Mem_Compare8),
    I("__divsi3", e_divsi3), I("__divdi3", e_divdi3), I("__moddi3", e_moddi3), I("__udivdi3", e_udivdi3), I("__umoddi3", e_umoddi3), I("__modsi3", e_modsi3), I("__udivsi3", e_udivsi3), I("__umodsi3", e_umodsi3),
    I("Leave__4Useri", e_Leave), I("LeaveIfError__4Useri", e_LeaveIfError), I("LeaveIfNull__4UserPv", e_LeaveIfNull), I("LeaveNoMemory__4User", e_LeaveNoMemory),
    { "Trap__5TTrapRi", (void *)ng_Trap, 1 }, I("UnTrap__5TTrap", ng_UnTrap),
    I("PushL__12CleanupStackP5CBase", e_PushL_CBase), I("PushL__12CleanupStackPv", e_PushL_TAny), I("PushL__12CleanupStackG12TCleanupItem", e_PushL_Item),
    I("Pop__12CleanupStack", e_Pop), I("Pop__12CleanupStacki", e_PopN), I("PopAndDestroy__12CleanupStack", e_PopAndDestroy), I("PopAndDestroy__12CleanupStacki", e_PopAndDestroyN),
    I("Panic__4UserRC7TDesC16i", e_Panic), I("Panic__7RThreadRC7TDesC16i", e_RThread_Panic), I("__pure_virtual", e_pure_virtual), I("Invariant__4User", e_Invariant),
    I("__5CBase", e_CBase_ctor), I("_._5CBase", e_CBase_dtor),
    I("__7CActivei", e_CActive_ctor), I("_._7CActive", e_CActive_dtor), I("Cancel__7CActive", e_CActive_Cancel), I("Deque__7CActive", e_CActive_Deque),
    I("SetActive__7CActive", e_CActive_SetActive), I("SetPriority__7CActivei", e_CActive_SetPriority), I("RunError__7CActivei", e_RunError),
    I("Add__16CActiveSchedulerP7CActive", e_Sched_Add), I("New__12CTrapCleanup", e_TrapCleanup_New), I("_._12CTrapCleanup", e_TrapCleanup_dtor), I("Start__16CActiveScheduler", e_Sched_Start), I("Stop__16CActiveScheduler", e_Sched_Stop),
    I("RequestComplete__4UserRP14TRequestStatusi", e_RequestComplete),
    I("CreateLocal__6RTimer", e_RTimer_CreateLocal), I("Cancel__6RTimer", e_RTimer_Cancel), I("After__6RTimerR14TRequestStatusG27TTimeIntervalMicroSeconds32", e_RTimer_After),
    I("Lock__6RTimerR14TRequestStatus12TTimerLockSpec", e_RTimer_Lock),
    I("Close__11RHandleBase", e_RHandle_Close),
    I("__6CTimeri", e_CTimer_ctor), I("_._6CTimer", e_CTimer_dtor), I("ConstructL__6CTimer", e_CTimer_ConstructL), I("DoCancel__6CTimer", e_CTimer_DoCancel),
    I("After__6CTimerG27TTimeIntervalMicroSeconds32", e_CTimer_After),
    I("NewL__5CIdlei", e_CIdle_NewL), I("New__5CIdlei", e_CIdle_NewL), I("Start__5CIdleG9TCallBack", e_CIdle_Start), I("_._5CIdle", e_CIdle_dtor),
    I("NewL__9CPeriodici", e_CPeriodic_NewL), I("New__9CPeriodici", e_CPeriodic_NewL), I("Start__9CPeriodicG27TTimeIntervalMicroSeconds32T1G9TCallBack", e_CPeriodic_Start),
    I("After__4UserG27TTimeIntervalMicroSeconds32", e_After), I("TickCount__4User", e_TickCount), I("ResetInactivityTime__4User", e_ResetInactivityTime),
    I("InactivityTime__4User", e_InactivityTime),
    I("HomeTime__5TTime", e_HomeTime), I("UniversalTime__5TTime", e_HomeTime), I("MicroSecondsFrom__C5TTimeG5TTime", e_MicroSecondsFrom),
    I("SecondsFrom__C5TTimeG5TTimeR20TTimeIntervalSeconds", e_SecondsFrom),
    I("__apl__5TTimeG25TTimeIntervalMicroSeconds", e_TTime_apl64), I("__apl__5TTimeG27TTimeIntervalMicroSeconds32", e_TTime_apl32),
    I("__ami__5TTimeG27TTimeIntervalMicroSeconds32", e_TTime_ami32),
    I("__pl__C5TTimeG25TTimeIntervalMicroSeconds", e_TTime_pl64), I("__pl__C5TTimeG27TTimeIntervalMicroSeconds32", e_TTime_pl32),
    I("__6TInt64i", e_TInt64_int), I("__6TInt64Ui", e_TInt64_uint), I("__6TInt64", e_TInt64_def), I("GetTInt__C6TInt64", e_TInt64_GetTInt),
    I("__dv__C6TInt64RC6TInt64", e_TInt64_dv), I("__ml__C6TInt64RC6TInt64", e_TInt64_ml), I("__pl__C6TInt64RC6TInt64", e_TInt64_pl), I("__ls__C6TInt64i", e_TInt64_ls),
    I("__mi__C6TInt64RC6TInt64", e_TInt64_mi), I("__md__C6TInt64RC6TInt64", e_TInt64_md),
    I("__apl__6TInt64RC6TInt64", e_TInt64_apl), I("__ami__6TInt64RC6TInt64", e_TInt64_ami), I("__aml__6TInt64RC6TInt64", e_TInt64_aml), I("__adv__6TInt64RC6TInt64", e_TInt64_adv),
    I("__eq__C6TInt64RC6TInt64", e_TInt64_eq), I("__ne__C6TInt64RC6TInt64", e_TInt64_ne), I("__ge__C6TInt64RC6TInt64", e_TInt64_ge),
    I("__gt__C6TInt64RC6TInt64", e_TInt64_gt), I("__le__C6TInt64RC6TInt64", e_TInt64_le), I("__lt__C6TInt64RC6TInt64", e_TInt64_lt),
    I("Rand__4MathR6TInt64", e_Math_Rand), I("Random__4Math", e_Math_Random),
    I("__ne__C4TUidRC4TUid", e_TUid_ne), I("__eq__C4TUidRC4TUid", e_TUid_eq),
    I("__5TRect", e_TRect_def), I("__5TRectRC5TSize", e_TRect_size), I("__5TRectRC6TPointRC5TSize", e_TRect_ps), I("__5TRectRC6TPointT1", e_TRect_pp), I("__5TRectiiii", e_TRect_4),
    I("SetRect__5TRectRC6TPointRC5TSize", e_TRect_SetRect_ps), I("SetRect__5TRectRC6TPointT1", e_TRect_SetRect_pp), I("SetRect__5TRectiiii", e_TRect_SetRect_4),
    I("Move__5TRectii", e_TRect_Move), I("Move__5TRectRC6TPoint", e_TRect_MoveP), I("IsEmpty__C5TRect", e_TRect_IsEmpty), I("Intersects__C5TRectRC5TRect", e_TRect_Intersects),
    I("Intersection__5TRectRC5TRect", e_TRect_Intersection), I("BoundingRect__5TRectRC5TRect", e_TRect_BoundingRect), I("Size__C5TRect", e_TRect_Size),
    I("Width__C5TRect", e_TRect_Width), I("Height__C5TRect", e_TRect_Height), I("Contains__C5TRectRC6TPoint", e_TRect_Contains),
    I("Shrink__5TRectii", e_TRect_Shrink), I("Grow__5TRectii", e_TRect_Grow),
    I("SetXY__6TPointii", e_TPoint_SetXY), I("__apl__6TPointRC6TPoint", e_TPoint_apl), I("__ami__6TPointRC6TPoint", e_TPoint_ami),
    I("__pl__C6TPointRC6TPoint", e_TPoint_pl), I("__mi__C6TPointRC6TPoint", e_TPoint_mi), I("__eq__C6TPointRC6TPoint", e_TPoint_eq), I("__ne__C6TPointRC6TPoint", e_TPoint_ne),
    I("SetSize__5TSizeii", e_TSize_SetSize), I("__eq__C5TSizeRC5TSize", e_TSize_eq), I("__ne__C5TSizeRC5TSize", e_TSize_ne),
    I("__7TPtrC16", e_TPtrC16_def), I("__6TPtrC8", e_TPtrC16_def), I("__7TPtrC16PCUs", e_TPtrC16_z), I("__7TPtrC16PCUsi", e_TPtrC_pl), I("__7TPtrC16RC7TDesC16", e_TPtrC_des),
    I("__6TPtrC8PCUc", e_TPtrC8_z), I("__6TPtrC8PCUci", e_TPtrC_pl), I("__6TPtrC8RC6TDesC8", e_TPtrC_des),
    I("Set__7TPtrC16PCUsi", e_TPtrC_Set_pl), I("Set__7TPtrC16RC7TDesC16", e_TPtrC_Set_des), I("Set__6TPtrC8PCUci", e_TPtrC_Set_pl), I("Set__6TPtrC8RC6TDesC8", e_TPtrC_Set_des),
    I("__5TPtr8PUci", e_TPtr_pm), I("__5TPtr8PUcii", e_TPtr_plm), I("__6TPtr16PUsi", e_TPtr_pm), I("__6TPtr16PUsii", e_TPtr_plm),
    I("Set__5TPtr8PUcii", e_TPtr_Set_plm), I("Set__6TPtr16PUsii", e_TPtr_Set_plm), I("Set__5TPtr8RC5TPtr8", e_TPtr_Set_ptr), I("Set__6TPtr16RC6TPtr16", e_TPtr_Set_ptr),
    I("__10TBufBase16i", e_TBufBase_max), I("__10TBufBase16ii", e_TBufBase_lenmax), I("__10TBufBase16RC7TDesC16i", e_TBufBase16_des), I("__10TBufBase16PCUsi", e_TBufBase16_z),
    I("__9TBufBase8i", e_TBufBase_max), I("__9TBufBase8ii", e_TBufBase_lenmax), I("__9TBufBase8RC6TDesC8i", e_TBufBase8_des), I("__9TBufBase8PCUci", e_TBufBase8_z),
    I("__11TBufCBase16", e_TBufCBase_def), I("__10TBufCBase8", e_TBufCBase_def), I("__11TBufCBase16PCUsi", e_TBufCBase16_z), I("__11TBufCBase16RC7TDesC16i", e_TBufCBase16_des),
    I("__10TBufCBase8RC6TDesC8i", e_TBufCBase8_des), I("Copy__11TBufCBase16RC7TDesC16i", e_TBufCBase16_Copy), I("Copy__10TBufCBase8RC6TDesC8i", e_TBufCBase8_Copy),
    I("DoDes__11TBufCBase16i", e_TBufCBase_DoDes), I("DoDes__10TBufCBase8i", e_TBufCBase_DoDes),
    I("Ptr__C6TDesC8", e_Des_Ptr), I("Ptr__C7TDesC16", e_Des_Ptr), I("AtC__C6TDesC8i", e_AtC8), I("AtC__C7TDesC16i", e_AtC16),
    I("Compare__C6TDesC8RC6TDesC8", e_Compare8), I("Compare__C7TDesC16RC7TDesC16", e_Compare16), I("CompareF__C7TDesC16RC7TDesC16", e_CompareF16), I("CompareC__C7TDesC16RC7TDesC16", e_CompareF16),
    I("CompareF__C6TDesC8RC6TDesC8", e_Compare8),
    I("Find__C6TDesC8RC6TDesC8", e_Find8), I("Find__C7TDesC16RC7TDesC16", e_Find16), I("FindF__C7TDesC16RC7TDesC16", e_FindF16),
    I("Locate__C7TDesC16G5TChar", e_Locate16), I("LocateReverse__C7TDesC16G5TChar", e_LocateReverse16), I("Locate__C6TDesC8G5TChar", e_Locate8),
    I("Left__C6TDesC8i", e_Left8), I("Left__C7TDesC16i", e_Left16), I("Right__C6TDesC8i", e_Right8), I("Right__C7TDesC16i", e_Right16),
    I("Mid__C6TDesC8i", e_Mid8), I("Mid__C7TDesC16i", e_Mid16), I("Mid__C6TDesC8ii", e_Mid8n), I("Mid__C7TDesC16ii", e_Mid16n),
    I("New__7HBufC16i", e_HBufC16_New), I("NewL__7HBufC16i", e_HBufC16_NewL), I("NewLC__7HBufC16i", e_HBufC16_NewLC),
    I("New__6HBufC8i", e_HBufC8_New), I("NewL__6HBufC8i", e_HBufC8_NewL), I("NewLC__6HBufC8i", e_HBufC8_NewLC),
    I("Des__7HBufC16", e_HBufC16_Des), I("Des__6HBufC8", e_HBufC16_Des), I("__as__7HBufC16PCUs", e_HBufC16_assign_z), I("ConvertFromUnicodeToUtf8__15CnvUtfConverterR5TDes8RC7TDesC16", e_Utf8_from16), I("ConvertToUnicodeFromUtf8__15CnvUtfConverterR6TDes16RC6TDesC8", e_Utf8_to16), I("MatchF__C7TDesC16RC7TDesC16", e_MatchF16), I("Type__C8RLibrary", e_RLibrary_Type), I("__vc__C8TUidTypei", e_TUidType_at), I("DriveAndPathFromFullName__9BaflUtilsRC7TDesC16", e_Bafl_DriveAndPath), I("__10TBufCBase8PCUci", e_HBufC8_assign_z), I("__6TPtr16R11TBufCBase16i", e_TPtr16_hbuf), I("__9TDateTimei6TMonthiiiii", e_TDateTime_ctor), I("__5TTimeRC9TDateTime", e_TTime_fromDT), I("Set__5TTimeRC7TDesC16", e_TTime_Set), I("Assign__6TLex16RC7TDesC16", e_TLex16_des), I("Val__6TLex16Rl", e_TLex16_ValInt), I("__as__7HBufC16RC7TDesC16", e_HBufC16_assign),
    I("Alloc__C7TDesC16", e_Alloc16), I("AllocL__C7TDesC16", e_AllocL16), I("AllocLC__C7TDesC16", e_AllocLC16),
    I("Alloc__C6TDesC8", e_Alloc8), I("AllocL__C6TDesC8", e_AllocL8), I("AllocLC__C6TDesC8", e_AllocLC8),
    I("Copy__5TDes8RC6TDesC8", e_Copy8_8), I("Copy__5TDes8RC7TDesC16", e_Copy8_16), I("Copy__5TDes8PCUci", e_Copy8_pl), I("Copy__5TDes8PCUc", e_Copy8_z),
    I("Copy__6TDes16RC7TDesC16", e_Copy16_16), I("Copy__6TDes16RC6TDesC8", e_Copy16_8), I("Copy__6TDes16PCUsi", e_Copy16_pl), I("Copy__6TDes16PCUs", e_Copy16_z),
    I("Append__5TDes8G5TChar", e_Append8_ch), I("Append__5TDes8PCUci", e_Append8_pl), I("Append__5TDes8RC6TDesC8", e_Append8_des),
    I("Append__6TDes16G5TChar", e_Append16_ch), I("Append__6TDes16PCUsi", e_Append16_pl), I("Append__6TDes16RC7TDesC16", e_Append16_des),
    I("AppendNum__5TDes8Ui6TRadix", e_AppendNum8_radix), I("AppendNum__5TDes8i", e_AppendNum8), I("Num__5TDes8i", e_Num8), I("Num__5TDes8Ui6TRadix", e_Num8_radix),
    I("AppendNum__6TDes16i", e_AppendNum16), I("AppendNum__6TDes16Ui6TRadix", e_AppendNum16_radix), I("Num__6TDes16i", e_Num16), I("Num__6TDes16Ui6TRadix", e_Num16_radix),
    I("SetLength__5TDes8i", e_SetLength), I("SetLength__6TDes16i", e_SetLength), I("SetMax__5TDes8", e_SetMax), I("SetMax__6TDes16", e_SetMax),
    I("Zero__5TDes8", e_Zero), I("Zero__6TDes16", e_Zero),
    I("Delete__5TDes8ii", e_Delete8), I("Delete__6TDes16ii", e_Delete16), I("Insert__5TDes8iRC6TDesC8", e_Insert8), I("Insert__6TDes16iRC7TDesC16", e_Insert16),
    I("LowerCase__5TDes8", e_LowerCase8), I("UpperCase__5TDes8", e_UpperCase8), I("LowerCase__6TDes16", e_LowerCase16), I("UpperCase__6TDes16", e_UpperCase16),
    I("Fold__6TDes16", e_LowerCase16), I("Fold__5TDes8", e_LowerCase8),
    I("PtrZ__5TDes8", e_PtrZ8), I("PtrZ__6TDes16", e_PtrZ16), I("ZeroTerminate__5TDes8", e_ZeroTerminate8), I("ZeroTerminate__6TDes16", e_ZeroTerminate16),
    I("Trim__6TDes16", e_Trim16), I("Trim__5TDes8", e_Trim8), I("TrimAll__6TDes16", e_Trim16),
    I("Fill__6TDes16G5TChar", e_Fill16), I("Fill__5TDes8G5TChar", e_Fill8), I("FillZ__6TDes16", e_FillZ16), I("FillZ__6TDes16i", e_FillZ16n), I("Fill__6TDes16G5TChari", e_Fill16n), I("Fill__5TDes8G5TChari", e_Fill8n), I("FillZ__5TDes8", e_FillZ8), I("FillZ__5TDes8i", e_FillZ8n),
    I("IsSpace__C5TChar", e_TChar_IsSpace), I("IsDigit__C5TChar", e_TChar_IsDigit), I("IsAlpha__C5TChar", e_TChar_IsAlpha),
    I("GetUpperCase__C5TChar", e_TChar_GetUpperCase), I("GetLowerCase__C5TChar", e_TChar_GetLowerCase),
    I("UpperCase__4UserUi", e_User_UpperCase), I("LowerCase__4UserUi", e_User_LowerCase), I("Fold__4UserUi", e_User_Fold),
    I("Format__6TDes16Gt11TRefByValue1ZC7TDesC16e", e_Format16), I("AppendFormat__6TDes16Gt11TRefByValue1ZC7TDesC16e", e_AppendFormat16),
    I("Format__5TDes8Gt11TRefByValue1ZC6TDesC8e", e_Format8), I("AppendFormat__5TDes8Gt11TRefByValue1ZC6TDesC8e", e_AppendFormat8),
    I("FormatList__6TDes16RC7TDesC16PPSc", e_FormatList16), I("AppendFormatList__6TDes16RC7TDesC16PPSc", e_AppendFormatList16),
    I("FormatList__5TDes8RC6TDesC8PPSc", e_FormatList8), I("AppendFormatList__5TDes8RC6TDesC8PPSc", e_AppendFormatList8),
    I("__6TLex16RC7TDesC16", e_TLex16_des), I("__5TLex8RC6TDesC8", e_TLex8_des), I("Val__6TLex16Ri", e_TLex16_ValInt), I("Val__5TLex8Ri", e_TLex8_ValInt), I("Assign__5TLex8RC6TDesC8", e_TLex8_des), I("FindIsq__C17RPointerArrayBasePCvPFPCvPCv_i", e_RPA_FindIsq), I("InsertIsq__17RPointerArrayBasePCvPFPCvPCv_ii", e_RPA_InsertIsq), I("NumFixedWidth__5TDes8Ui6TRadixi", e_NumFW8), I("AppendNumFixedWidth__5TDes8Ui6TRadixi", e_AppFW8), I("NumFixedWidthUC__5TDes8Ui6TRadixi", e_NumFWUC8), I("AppendNumFixedWidthUC__5TDes8Ui6TRadixi", e_AppFWUC8), I("NumFixedWidth__6TDes16Ui6TRadixi", e_NumFW16), I("AppendNumFixedWidth__6TDes16Ui6TRadixi", e_AppFW16), I("NumFixedWidthUC__6TDes16Ui6TRadixi", e_NumFWUC16), I("AppendNumFixedWidthUC__6TDes16Ui6TRadixi", e_AppFWUC16), I("NextToken__6TLex16", e_TLex16_NextToken), I("MarkedToken__C6TLex16", e_TLex16_Marked), I("NextToken__5TLex8", e_TLex8_NextToken), I("MarkedToken__C5TLex8", e_TLex8_Marked), I("Peek__C5TLex8", e_TLex8_Peek), I("Get__5TLex8", e_TLex8_Get), I("Inc__5TLex8", e_TLex8_Inc), I("UnGet__5TLex8", e_TLex8_UnGet), I("SkipSpace__5TLex8", e_TLex8_SkipSpace), I("SkipCharacters__5TLex8", e_TLex8_SkipChars), I("Peek__C6TLex16", e_TLex16_Peek), I("Get__6TLex16", e_TLex16_Get), I("Inc__6TLex16", e_TLex16_Inc), I("UnGet__6TLex16", e_TLex16_UnGet), I("SkipSpace__6TLex16", e_TLex16_SkipSpace), I("SkipCharacters__6TLex16", e_TLex16_SkipChars), I("Val__5TLex8Rl", e_TLex8_ValInt),
    I("__17RPointerArrayBase", e_RPA_ctor), I("__17RPointerArrayBasei", e_RPA_ctor_g), I("Append__17RPointerArrayBasePCv", e_RPA_Append),
    I("Insert__17RPointerArrayBasePCvi", e_RPA_Insert), I("At__C17RPointerArrayBasei", e_RPA_At), I("Count__C17RPointerArrayBase", e_RPA_Count),
    I("Remove__17RPointerArrayBasei", e_RPA_Remove), I("Reset__17RPointerArrayBase", e_RPA_Reset), I("Close__17RPointerArrayBase", e_RPA_Close),
    I("Find__C17RPointerArrayBasePCv", e_RPA_Find), I("Compress__17RPointerArrayBase", e_RPA_Compress),
    I("__13CArrayFixBasePFi_P8CBufBaseii", e_CAF_ctor), I("_._13CArrayFixBase", e_CAF_dtor), I("At__C13CArrayFixBasei", e_CAF_At), I("End__C13CArrayFixBasei", e_CAF_End),
    I("Back__C13CArrayFixBasei", e_CAF_End), I("InsertL__13CArrayFixBaseiPCv", e_CAF_InsertL), I("InsertL__13CArrayFixBaseiPCvi", e_CAF_InsertLn),
    I("ExpandL__13CArrayFixBasei", e_CAF_ExpandL), I("ResizeL__13CArrayFixBaseiPCv", e_CAF_ResizeL), I("Delete__13CArrayFixBasei", e_CAF_Delete),
    I("Delete__13CArrayFixBaseii", e_CAF_DeleteN), I("Reset__13CArrayFixBase", e_CAF_Reset), I("Compress__13CArrayFixBase", e_CAF_Compress),
    I("SetReserveFlatL__13CArrayFixBasei", e_CAF_SetReserveFlatL), I("NewL__8CBufFlati", e_BufRep), I("NewL__7CBufSegi", e_BufRep),
    I("MemoryInfo__7UserHalR5TDes8", e_UserHal_MemoryInfo), I("Language__4User", e_User_Language), I("Exit__4Useri", e_Exit), I("Tls__3Dll", e_Dll_Tls),
    { 0, 0, 0 }
};

void ng_euser_reset2(void) { g_low_used = 0; ng_await_reset(); ipc_reset(); ng_memset(g_lk, 0, sizeof(g_lk)); ng_threads_reset(); ng_memset(g_gchunk, 0, sizeof(g_gchunk)); ng_process_file[0] = 0; ng_process_tid = 0; ng_memset(g_tls, 0, sizeof(g_tls)); ng_memset(g_chk, 0, sizeof(g_chk)); }
