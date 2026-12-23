// Raw window-server client API (WS32) for programs that do not use the application framework: a game EXE that opens
// its own RWsSession / RWindowGroup / RWindow, waits for events with User::WaitForAnyRequest and draws through a
// window graphics context. One screen, one window; events are key presses, focus and redraw.
#include "ng.h"
#include "ng_host.h"

#define I(n, f) { n, (void *)(f), 0 }
void ng_present_if_dirty(void); void ng_gfx_mark_dirty(void);
int ng_signals = 0;                 // completed requests nobody has collected yet (User::WaitForAnyRequest)
static int g_ws_on = 0;             // a program drives the window server itself
static int g_ws_owner = 0;          // ... and this is its thread
static int *g_ev_status = 0, *g_rd_status = 0, *g_pk_status = 0;
static u32 g_group_handle = 0, g_win_handle = 0;
static int g_redraw_due = 0;
typedef struct { int type; u32 code; int scan; } WsEv;
#define EVQ 64
static WsEv g_evq[EVQ]; static int g_evh = 0, g_evt = 0;

static int g_ws_focus = 1;          // the program's window group is in front (it gets the keys); 0 = an application is in front of it
int ng_ws_active(void) { return g_ws_on && g_ws_focus; }
static void ev_push(int type, u32 code, int scan);
void ng_ws_focus(int on) { if (!g_ws_on || g_ws_focus == on) { g_ws_focus = on; return; } g_ws_focus = on; ev_push(on ? 11 : 10, 0, 0); ng_log("program window group %s", on ? "comes to the front" : "goes behind the application"); }
void ng_ws_reset(void) { g_ws_on = 0; g_ws_focus = 1; g_ws_owner = 0; g_ev_status = g_rd_status = g_pk_status = 0; g_group_handle = g_win_handle = 0; g_redraw_due = 0; g_evh = g_evt = 0; ng_signals = 0; }
static void complete(int **st, int code) { if (*st) { **st = code; ng_request_completed(*st); *st = 0; ng_thread_signal(g_ws_owner); } }
static void ev_push(int type, u32 code, int scan)
{
    int n = (g_evh + 1) % EVQ;
    if (n == g_evt) return;
    g_evq[g_evh].type = type; g_evq[g_evh].code = code; g_evq[g_evh].scan = scan; g_evh = n;
    complete(&g_ev_status, 0);
}
static u32 scan_code(int scan)
{
    switch (scan) {
    case 0x0e: return 0xf807; case 0x0f: return 0xf808; case 0x10: return 0xf809; case 0x11: return 0xf80a;
    case 0xa4: return 0xf842; case 0xa5: return 0xf843; case 0xa7: return 0xf845;
    case 0x85: return '*'; case 0x7f: return '#'; case 0x01: return 0x08;
    case 0xc4: return 0xf862; case 0xc5: return 0xf863; case 0xb4: return 0xf852;
    }
    if (scan >= '0' && scan <= '9') return (u32)scan;
    return 0;
}
void ng_ws_key(int scan, int down)
{
    if (scan == -1) { ev_push(10, 0, 0); return; }          // EEventFocusLost
    if (scan == -2) { ev_push(11, 0, 0); return; }          // EEventFocusGained
    if (scan < 0) return;
    if (down) { ev_push(3, 0, scan); ev_push(1, scan_code(scan), scan); }
    else ev_push(2, 0, scan);
}

// ---------------------------------------------------------------- session
static u32 *ws_ctor(u32 *t) { t[0] = 0; t[1] = 0; return t; }
static void ws_nop(void *t) { (void)t; }
static int ws_zero(void *t) { (void)t; return 0; }
static void ws_EventReady(void *ws, int *st) { (void)ws; g_ws_on = 1; g_ws_owner = ng_cur_thread; *st = KRequestPending; g_ev_status = st; if (g_evh != g_evt) complete(&g_ev_status, 0); }
static void ws_EventReadyCancel(void *ws) { (void)ws; complete(&g_ev_status, KErrCancel); }
// TWsEvent { TInt iType; TUint iHandle; TTime iTime; TUint8 iEventData[24] }; key data = TKeyEvent { iCode, iScanCode, iModifiers, iRepeats }
static void ws_GetEvent(void *ws, u32 *ev)
{
    u32 lo, hi; (void)ws;
    ng_memset(ev, 0, 40);
    if (g_evh == g_evt) return;
    WsEv e = g_evq[g_evt]; g_evt = (g_evt + 1) % EVQ;
    host_wall(&lo, &hi);
    ev[0] = (u32)e.type; ev[1] = g_group_handle; ev[2] = lo; ev[3] = hi; ev[4] = e.code; ev[5] = (u32)e.scan;
}
static void ws_RedrawReady(void *ws, int *st) { (void)ws; g_ws_on = 1; *st = KRequestPending; g_rd_status = st; if (g_redraw_due) complete(&g_rd_status, 0); }
static void ws_RedrawReadyCancel(void *ws) { (void)ws; complete(&g_rd_status, KErrCancel); }
static void ws_GetRedraw(void *ws, u32 *ev) { (void)ws; ev[0] = g_redraw_due ? g_win_handle : 0; ev[1] = 0; ev[2] = 0; ev[3] = 176; ev[4] = 208; g_redraw_due = 0; }   // TWsRedrawEvent { handle, TRect }
static void ws_PriorityKeyReady(void *ws, int *st) { (void)ws; *st = KRequestPending; g_pk_status = st; }
static void ws_PriorityKeyReadyCancel(void *ws) { (void)ws; complete(&g_pk_status, KErrCancel); }
static void ws_GetPriorityKey(void *ws, u32 *ev) { (void)ws; ng_memset(ev, 0, 24); }
static int ws_GetDefModeMaxNumColors(void *ws, int *colors, int *grays) { (void)ws; *colors = 4096; *grays = 0; return 7; }       // EColor4K
static int ws_FetchMessage(void *ws, u32 *uid, void *ptr, const void *ev) { (void)ws; (void)ptr; (void)ev; *uid = 0; return KErrNotFound; }

// ---------------------------------------------------------------- window group, window
static u32 *grp_ctor(u32 *t, void *ws) { (void)ws; t[0] = 0; t[1] = 0; return t; }
static int grp_Construct(u32 *t, u32 handle, int focusable) { (void)focusable; t[0] = 0x57470001; g_group_handle = handle; g_ws_on = 1; g_ws_owner = ng_cur_thread;
    if (ng_cur_thread) g_ws_focus = 0; else ev_push(11, 0, 0);       // a program started by an application begins behind it
    return 0; }
static int grp_AddPriorityKey(void *t, u32 code, u32 mask, u32 mods) { (void)t; (void)code; (void)mask; (void)mods; return 0; }
static void node_nop1(void *t, int a) { (void)t; (void)a; }
static void node_SetOrdinalPosition(const u32 *t, int pos) { if (t[0] == 0x57470001) { ng_log("RWindowGroup::SetOrdinalPosition(%d)", pos); ng_ws_focus(pos == 0); } }
static int ws_SetWgOrdinal(void *ws, int id, int pos) { (void)ws; ng_log("RWsSession::SetWindowGroupOrdinalPosition(%d, %d)", id, pos); if (id == 2) ng_ws_focus(pos == 0); else if (id == 1 && pos == 0) ng_ws_focus(0); return 0; }
static int ws_GetFocusWindowGroup(void *ws) { (void)ws; return (g_ws_on && g_ws_focus) ? 2 : 1; }
static u32 *win_ctor(u32 *t) { t[0] = 0; t[1] = 0; return t; }
static int win_Construct(u32 *t, const void *parent, u32 handle) { (void)parent; t[0] = 0x57490001; g_win_handle = handle; return 0; }
static void redraw_now(void) { g_redraw_due = 1; complete(&g_rd_status, 0); }
static void win_Activate(void *t) { (void)t; redraw_now(); }
static void win_Invalidate(void *t, const TRect *r) { (void)t; (void)r; redraw_now(); }
static int win_SetExtent(void *t, const TPoint *p, const TSize *s) { (void)t; (void)p; (void)s; return 0; }
static void win_BeginRedraw(void *t, const TRect *r) { (void)t; (void)r; }
// The program draws straight into the raw frame buffer and signals the end of a frame with EndRedraw (nothing is marked dirty by raw drawing).
static void win_EndRedraw(void *t) { (void)t; if (ng_ws_active()) ng_gfx_mark_dirty(); ng_present_if_dirty(); }
static void win_Size(TSize *ret, const void *t) { (void)t; ret->w = 176; ret->h = 208; }
static void win_PointerFilter(void *t, u32 a, u32 b) { (void)t; (void)a; (void)b; }
// RRegion { iCount, iError, iAllocedRects, iGranularity, iRectangleList }
static u32 *rgn_ctor(u32 *r) { r[0] = 0; r[1] = 0; r[2] = 0; r[3] = 5; r[4] = 0; return r; }
static void rgn_Close(u32 *r) { if (r[2] && r[4]) ng_free((void *)r[4]); r[0] = 0; r[2] = 0; r[4] = 0; }
static void win_GetInvalidRegion(void *t, u32 *r)
{
    static TRect full; (void)t;                 // nothing is allocated: old programs do not always close the region
    full.x0 = 0; full.y0 = 0; full.x1 = 176; full.y1 = 208;
    if (r[2] && r[4]) ng_free((void *)r[4]);
    r[0] = g_redraw_due ? 1 : 0; r[1] = 0; r[2] = 0; r[4] = (u32)&full;
}
// CWsScreenDevice(RWsSession&): the game allocates the object, the constructor makes it our screen device
static void *scr_ctor(u32 *d, void *ws) { u32 *src = (u32 *)ng_screen_device(); (void)ws; d[0] = src[0]; d[1] = src[1]; d[2] = src[2]; d[3] = src[3]; return d; }

// ---------------------------------------------------------------- waiting for requests in the program's own loop
extern int ng_pump(void);
extern int ng_any_active_ready(int minprio);
extern int ng_run_if_ready(int *err, int minprio);
static void e_WaitForAnyRequest(void)
{
    if (!ng_cur_thread && !(g_ws_on && !g_ws_owner)) return;      // a framework application's first thread: its scheduler is ours, nothing to wait for
    u32 t0 = host_time_ms(); static int told = 0;
    for (;;) {
        if (!told && host_time_ms() - t0 > 5000) { extern void ng_dump_trace(void); told = 1; ng_log("WaitForAnyRequest: nothing completed for 5 s (event request %s, redraw request %s)", g_ev_status ? "pending" : "not issued", g_rd_status ? "pending" : "not issued"); ng_dump_trace(); }
        if (ng_signals > 0) { ng_signals--; return; }
        if (ng_any_active_ready(-0x7fffffff)) return;
        if (!ng_pump()) { if (g_ws_on && g_ws_owner == ng_cur_thread) ng_present_if_dirty(); host_wait_ms(1); }
    }
}
static void *sched_dtor(void *s, int flags) { if (flags & 1) ng_free(s); return s; }
static void sched_Wait(void *s) { (void)s; e_WaitForAnyRequest(); }
static void sched_Error(void *s, int err) { (void)s; ng_log("CActiveScheduler::Error(%d)", err); }
static void sched_nop(void *s) { (void)s; }
static void *vt_Sched[] = { 0, 0, sched_dtor, sched_Wait, sched_Error, sched_nop, sched_nop, sched_nop, sched_nop };
static void *sched_ctor(u32 *s) { s[0] = (u32)vt_Sched; return s; }
static void sched_Install(void *s) { (void)s; }
static int sched_RunIfReady(int *err, int minprio) { return ng_run_if_ready(err, minprio); }
static void thr_RequestComplete(const u32 *t, int **st, int code) { u32 v = *t; int id = (!v || v == 0xffff8001u) ? ng_cur_thread : (int)(v & 0xff); if (*st) { **st = code; ng_request_completed(*st); *st = 0; ng_thread_signal(id); } }
static int thr_RequestCount(const void *t) { (void)t; return ng_signals; }
static int thr_Rename(const void *t, const void *name) { (void)t; (void)name; return 0; }
static void raw_Set(u32 *ev, int type) { ev[0] = (u32)type; }
static void dbg_Print(const void *fmt) { (void)fmt; }

const NgImp ng_imps_ws[] = {
    I("EventReady__10RWsSessionP14TRequestStatus", ws_EventReady), I("EventReadyCancel__10RWsSession", ws_EventReadyCancel), I("GetEvent__10RWsSessionR8TWsEvent", ws_GetEvent),
    I("RedrawReady__10RWsSessionP14TRequestStatus", ws_RedrawReady), I("RedrawReadyCancel__10RWsSession", ws_RedrawReadyCancel), I("GetRedraw__10RWsSessionR14TWsRedrawEvent", ws_GetRedraw),
    I("PriorityKeyReady__10RWsSessionP14TRequestStatus", ws_PriorityKeyReady), I("PriorityKeyReadyCancel__10RWsSession", ws_PriorityKeyReadyCancel),
    I("GetPriorityKey__10RWsSessionR19TWsPriorityKeyEvent", ws_GetPriorityKey), I("SetAutoFlush__10RWsSessioni", ws_zero),
    I("GetDefModeMaxNumColors__C10RWsSessionRiT1", ws_GetDefModeMaxNumColors), I("FetchMessage__10RWsSessionR4TUidR5TPtr8RC8TWsEvent", ws_FetchMessage),
    I("SimulateRawEvent__10RWsSessionG9TRawEvent", ws_nop), I("SetWindowGroupOrdinalPosition__10RWsSessionii", ws_SetWgOrdinal), I("GetFocusWindowGroup__10RWsSession", ws_GetFocusWindowGroup),
    I("__12RWindowGroupR10RWsSession", grp_ctor), I("Construct__12RWindowGroupUli", grp_Construct), I("Construct__12RWindowGroupUl", grp_Construct),
    I("AddPriorityKey__12RWindowGroupUiUiUi", grp_AddPriorityKey), I("EnableErrorMessages__15RWindowTreeNode13TEventControl", node_nop1),
    I("EnableScreenChangeEvents__12RWindowGroup", ws_zero), I("SetOrdinalPosition__15RWindowTreeNodei", node_SetOrdinalPosition), I("SetOrdinalPosition__15RWindowTreeNodeii", node_SetOrdinalPosition), I("SetNonFading__15RWindowTreeNodei", node_nop1),
    I("__7RWindow", win_ctor), I("__7RWindowR10RWsSession", win_ctor), I("Construct__7RWindowRC15RWindowTreeNodeUl", win_Construct),
    I("Activate__11RWindowBase", win_Activate), I("Invalidate__7RWindowRC5TRect", win_Invalidate), I("Invalidate__7RWindow", win_Invalidate),
    I("SetExtent__7RWindowRC6TPointRC5TSize", win_SetExtent), I("BeginRedraw__7RWindowRC5TRect", win_BeginRedraw), I("BeginRedraw__7RWindow", win_BeginRedraw),
    I("EndRedraw__7RWindow", win_EndRedraw), I("Size__C11RWindowBase", win_Size), I("PointerFilter__11RWindowBaseUlUl", win_PointerFilter),
    I("GetInvalidRegion__7RWindowR7RRegion", win_GetInvalidRegion), I("__7RRegion", rgn_ctor), I("Close__7RRegion", rgn_Close),
    I("__15CWsScreenDeviceR10RWsSession", scr_ctor), I("Construct__15CWsScreenDevice", ws_zero),
    I("WaitForAnyRequest__4User", e_WaitForAnyRequest), I("__16CActiveScheduler", sched_ctor), I("Install__16CActiveSchedulerP16CActiveScheduler", sched_Install),
    I("RunIfReady__16CActiveSchedulerRii", sched_RunIfReady), I("RequestComplete__C7RThreadRP14TRequestStatusi", thr_RequestComplete),
    I("RequestCount__C7RThread", thr_RequestCount), I("Rename__C7RThreadRC7TDesC16", thr_Rename), I("Set__9TRawEventQ29TRawEvent5TType", raw_Set),
    I("Print__6RDebugGt11TRefByValue1ZC7TDesC16e", dbg_Print),
    { 0, 0, 0 }
};
