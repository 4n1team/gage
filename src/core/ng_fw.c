// Mini application framework (APPARC / CONE / EIKCORE / AVKON as far as the games use them) and small system stubs
// (HAL, ETEL, audio stream, GAMECOMMS). Old-ABI objects with hand-built vtables.
#include "ng.h"
void ng_cleanup_push(int kind, void *ptr, void *fn);
void ng_present_if_dirty(void);
void *ng_rsc_open(const char *hostpath);
void ng_rsc_set_app(void *f);
void *ng_rsc_alloc_read(void *f, int id);
extern void *ng_vstubs[70];
u32 ng_code_off(u32 addr);

static void *ng_udummy(void);
static int g_coeview_done;
// ---------------------------------------------------------------- environment
typedef struct {
    void **vt; int iStatus; int iActive; void *next; void *prev; int prio;       // CActive part
    void *iAppUi;            // 0x18
    int iFsSession;          // 0x1c
    u32 iWsSession[4];       // 0x20
    u32 rest[48];
} CCoeEnvOld;
static CCoeEnvOld g_env;
static void *g_app = 0, *g_doc = 0, *g_appui = 0;
static u32 g_dummy_window[16];
static void *vt_Env[2 + 16];

// CCoeControl: { vt, mop_vt, iCoeEnv, iContext, iPosition(8), iSize(8), iWin, iObserver, iExt(flags), iMopParent } = 48 bytes
typedef struct { void **vt; void **mop_vt; CCoeEnvOld *env; void *context; TPoint pos; TSize size; void *win; void *observer; u32 flags; void *mop_parent; } CCoeControlOld;
#define CF_INVISIBLE 1
#define CF_ACTIVATED 2
#define CF_OWNSWIN 4
#define CF_FOCUSED 8

// control stack
#define STACK_MAX 16
typedef struct { CCoeControlOld *c; int prio; int flags; } StackEnt;
static StackEnt g_stack[STACK_MAX];
static int g_stack_n = 0;

// CCoeStatic: per-environment singletons, registered by uid in the constructor and found with CCoeEnv::Static(TUid)
static struct { u32 uid; void *obj; } g_statics[32]; static int g_statics_n;
static void *e_CoeStatic_ctor(void *o, u32 uid, int scope) { (void)scope; if (g_statics_n < 32) { g_statics[g_statics_n].uid = uid; g_statics[g_statics_n++].obj = o; } return o; }
static void *e_CoeEnv_StaticUid(u32 uid) { int i; for (i = g_statics_n - 1; i >= 0; i--) if (g_statics[i].uid == uid) return g_statics[i].obj; return 0; }
static void *e_CoeEnv_Static(void) { return &g_env; }
static void *e_CoeEnv_AllocReadResourceAsDes16LC(CCoeEnvOld *env, int id)
{
    (void)env;
    u32 *h8 = (u32 *)ng_rsc_alloc_read(0, id);
    if (!h8) ng_leave(KErrNotFound);
    u32 n = (h8[0] & 0x0fffffff) / 2;
    h8[0] = n;                              // same bytes, now counted as 16-bit characters
    ng_cleanup_push(2, h8, 0);
    return h8;
}
static void *e_CoeEnv_AllocReadResourceAsDes16L(CCoeEnvOld *env, int id) { void *h = e_CoeEnv_AllocReadResourceAsDes16LC(env, id); void ng_cleanup_pop(int, int); ng_cleanup_pop(1, 0); return h; }
static void *e_CoeEnv_AllocReadResourceL(CCoeEnvOld *env, int id) { (void)env; void *h = ng_rsc_alloc_read(0, id); if (!h) ng_leave(KErrNotFound); return h; }
static void *e_CoeEnv_AllocReadResourceLC(CCoeEnvOld *env, int id) { void *h = e_CoeEnv_AllocReadResourceL(env, id); ng_cleanup_push(2, h, 0); return h; }
static void *coe_desarray(int id, int wide)
{
    void *ng_desarray_from_resource(const u8 *p, int len, int wide);
    u32 *h = (u32 *)ng_rsc_alloc_read(0, id); void *a;
    if (!h) ng_leave(KErrNotFound);
    a = ng_desarray_from_resource((const u8 *)d_ptr(h), d_len(h), wide);
    ng_free(h);
    if (!a) ng_leave(KErrNoMemory);
    return a;
}
static void *e_CoeEnv_ReadDesC16ArrayResourceL(CCoeEnvOld *env, int id) { (void)env; return coe_desarray(id, 1); }
static void *e_CoeEnv_ReadDesC8ArrayResourceL(CCoeEnvOld *env, int id) { (void)env; return coe_desarray(id, 0); }
static void e_CoeEnv_CreateResourceReaderLC(CCoeEnvOld *env, u32 *reader, int id)
{
    void *h = e_CoeEnv_AllocReadResourceLC(env, id);
    reader[0] = (u32)d_ptr(h); reader[1] = reader[0] + (u32)d_len(h); reader[2] = (u32)h;
}
static void e_CoeEnv_ReadResource(CCoeEnvOld *env, void *des, int id)
{
    (void)env;
    u32 *h8 = (u32 *)ng_rsc_alloc_read(0, id);
    if (!h8) { d_setlen(des, 0); return; }
    int n = (int)(h8[0] & 0x0fffffff) / 2;
    if (n > d_max(des)) n = d_max(des);
    ng_memcpy(d_ptr(des), h8 + 1, (u32)n * 2); d_setlen(des, n);
    ng_free(h8);
}

// ---------------------------------------------------------------- CCoeControl
static void ctl_draw_now(CCoeControlOld *c);
static u32 ctl_OfferKeyEventL(CCoeControlOld *c, const void *ev, int type) { (void)c; (void)ev; (void)type; return 0; }
static void ctl_MakeVisible(CCoeControlOld *c, int v) { if (v) c->flags &= ~CF_INVISIBLE; else c->flags |= CF_INVISIBLE; }
static void ctl_nop(CCoeControlOld *c) { (void)c; }
static void ctl_SetContainerWindowL(CCoeControlOld *c, const CCoeControlOld *parent) { c->win = parent->win; c->flags &= ~CF_OWNSWIN; }
static void ctl_redraw_post(void *a) { ctl_draw_now((CCoeControlOld *)a); }
static void ctl_ActivateL(CCoeControlOld *c)
{
    c->flags |= CF_ACTIVATED;
    ng_post(ctl_redraw_post, c, 1);          // the window server would send a redraw event now
}
static int ctl_zero(CCoeControlOld *c) { (void)c; return 0; }
static void ctl_MinimumSize(TSize *ret, CCoeControlOld *c) { *ret = c->size; }
static void ctl_InputCapabilities(u32 *ret, const CCoeControlOld *c) { (void)c; ret[0] = 0; ret[1] = 0; ret[2] = 0; }
static void *ctl_MopNext_sec(void **mop) { CCoeControlOld *c = (CCoeControlOld *)((u8 *)mop - 4); return c->mop_parent; }
static u64 ctl_MopSupplyObject_sec(void **mop, u32 uid) { (void)mop; (void)uid; return 0; }     /* TTypeUid::Ptr in r0:r1 */
static void *ctl_MopNext(CCoeControlOld *c) { return c->mop_parent; }
static void *ctl_dtor(CCoeControlOld *c, int flags);
static void *vt_Ctl[] = { 0, 0, ctl_dtor, ctl_OfferKeyEventL, ctl_MakeVisible, ctl_nop, ctl_SetContainerWindowL, ctl_nop, ctl_ActivateL,
    ctl_nop, ctl_nop, ctl_nop, ctl_nop, ctl_zero, ctl_MinimumSize, ctl_nop, ctl_nop, ctl_nop, ctl_InputCapabilities, ctl_nop, ctl_nop,
    ctl_nop, ctl_nop, ctl_nop, ctl_zero, ctl_zero, ctl_nop, ctl_nop, ctl_nop };
static void *vt_CtlMop[] = { (void *)-4, 0, ctl_MopSupplyObject_sec, ctl_MopNext_sec };
static void stack_remove(CCoeControlOld *c)
{
    int i, j;
    for (i = 0; i < g_stack_n; i++) if (g_stack[i].c == c) { for (j = i; j < g_stack_n - 1; j++) g_stack[j] = g_stack[j + 1]; g_stack_n--; i--; }
}
static void *ctl_ctor(CCoeControlOld *c)
{
    c->vt = vt_Ctl; c->mop_vt = vt_CtlMop; c->env = &g_env; c->context = 0; c->pos.x = c->pos.y = 0; c->size.w = c->size.h = 0;
    c->win = 0; c->observer = 0; c->flags = 0; c->mop_parent = 0;
    return c;
}
static void *ctl_dtor(CCoeControlOld *c, int flags)
{
    stack_remove(c);
    ng_unpost_arg(c);
    if (flags & 1) ng_free(c);
    return c;
}
static void e_Ctl_CreateWindowL(CCoeControlOld *c) { c->win = g_dummy_window; c->flags |= CF_OWNSWIN; }
static void e_Ctl_SetRect(CCoeControlOld *c, const TRect *r)
{
    c->pos.x = r->x0; c->pos.y = r->y0; c->size.w = r->x1 - r->x0; c->size.h = r->y1 - r->y0;
    ng_vcall(c, 20, 0, 0, 0);            // SizeChanged
}
static void e_Ctl_SetExtent(CCoeControlOld *c, const TPoint *p, const TSize *s) { c->pos = *p; c->size = *s; ng_vcall(c, 20, 0, 0, 0); }
static void e_Ctl_SetSize(CCoeControlOld *c, const TSize *s) { c->size = *s; ng_vcall(c, 20, 0, 0, 0); }
static void e_Ctl_SetPosition(CCoeControlOld *c, const TPoint *p) { c->pos = *p; ng_vcall(c, 21, 0, 0, 0); }
static void e_Ctl_SetExtentToWholeScreen(CCoeControlOld *c) { c->pos.x = c->pos.y = 0; c->size.w = 176; c->size.h = 208; ng_vcall(c, 20, 0, 0, 0); }
static void e_Ctl_Rect(TRect *ret, const CCoeControlOld *c)
{
    if (c->flags & CF_OWNSWIN) { ret->x0 = 0; ret->y0 = 0; ret->x1 = c->size.w; ret->y1 = c->size.h; }
    else { ret->x0 = c->pos.x; ret->y0 = c->pos.y; ret->x1 = c->pos.x + c->size.w; ret->y1 = c->pos.y + c->size.h; }
}
static void e_Ctl_Size(TSize *ret, const CCoeControlOld *c) { *ret = c->size; }
static void e_Ctl_Position(TPoint *ret, const CCoeControlOld *c) { *ret = c->pos; }
static void *e_Ctl_SystemGc(const CCoeControlOld *c) { (void)c; return ng_window_gc(); }
static void *e_Ctl_DrawableWindow(const CCoeControlOld *c) { return c->win ? c->win : g_dummy_window; }
static void ctl_draw_now(CCoeControlOld *c)
{
    if (!(c->flags & CF_ACTIVATED) || (c->flags & CF_INVISIBLE)) return;
    TRect r; u32 ret;
    e_Ctl_Rect(&r, c);
    void *gc = ng_window_gc();
    ng_vcall(gc, 52, (u32)g_dummy_window, 0, 0);                 // Activate
    int err = ng_vcall_trap(&ret, c, 24, (u32)&r, 0, 0);         // Draw(const TRect&)
    if (err && err != -9999) ng_log("Draw left with %d", err);
    ng_vcall(gc, 53, 0, 0, 0);                                   // Deactivate (presents)
    ng_present_if_dirty();
}
static void e_Ctl_DrawNow(const CCoeControlOld *c) { ctl_draw_now((CCoeControlOld *)c); }
static void e_Ctl_DrawDeferred(const CCoeControlOld *c) { ng_unpost_arg((void *)c); ng_post(ctl_redraw_post, (void *)c, 1); }
static void e_Ctl_ActivateGc(const CCoeControlOld *c) { (void)c; ng_vcall(ng_window_gc(), 52, (u32)g_dummy_window, 0, 0); }
static void e_Ctl_DeactivateGc(const CCoeControlOld *c) { (void)c; ng_vcall(ng_window_gc(), 53, 0, 0, 0); }
static int e_Ctl_IsVisible(const CCoeControlOld *c) { return !(c->flags & CF_INVISIBLE); }
static int e_Ctl_IsFocused(const CCoeControlOld *c) { return (c->flags & CF_FOCUSED) != 0; }
static void e_Ctl_SetFocus(CCoeControlOld *c, int focus, int drawnow) { if (focus) c->flags |= CF_FOCUSED; else c->flags &= ~CF_FOCUSED; ng_vcall(c, 19, (u32)drawnow, 0, 0); }
static void e_Ctl_SetMopParent(CCoeControlOld *c, void *p) { c->mop_parent = p; }
static void e_Ctl_SetObserver(CCoeControlOld *c, void *o) { c->observer = o; }
static int e_Ctl_OwnsWindow(const CCoeControlOld *c) { return (c->flags & CF_OWNSWIN) != 0; }
static int e_Ctl_IsActivated(const CCoeControlOld *c) { return (c->flags & CF_ACTIVATED) != 0; }
static u64 e_Ctl_MopSupplyObject(CCoeControlOld *c, u32 uid) { (void)c; (void)uid; return 0; }
static void e_Ctl_SetBlank(CCoeControlOld *c) { (void)c; }
static void e_Ctl_CloseWindow(CCoeControlOld *c) { c->win = 0; c->flags &= ~CF_OWNSWIN; }
static void e_Ctl_HandleRedrawEvent(const CCoeControlOld *c, const TRect *r) { (void)r; ctl_draw_now((CCoeControlOld *)c); }

// ---------------------------------------------------------------- app ui / document / application
static void e_AppUi_AddToStackL(void *ui, CCoeControlOld *c, int prio, int flags)
{
    int i, pos; (void)ui;
    stack_remove(c);
    if (g_stack_n >= STACK_MAX) ng_fatal("control stack full");
    pos = g_stack_n;
    for (i = 0; i < g_stack_n; i++) if (g_stack[i].prio <= prio) { pos = i; break; }
    for (i = g_stack_n; i > pos; i--) g_stack[i] = g_stack[i - 1];
    g_stack[pos].c = c; g_stack[pos].prio = prio; g_stack[pos].flags = flags; g_stack_n++;
    if (!(flags & 1) && !(c->flags & CF_FOCUSED)) {          // the control stack gives keyboard focus to a control that accepts it
        u32 r; c->flags |= CF_FOCUSED;
        int e = ng_call_trap(&r, VFN(c, 19), (u32)c, 0, 0, 0);
        if (e) ng_log("FocusChanged left with %d", e);
    }
}
static void e_AppUi_RemoveFromStack(void *ui, CCoeControlOld *c) { (void)ui; stack_remove(c); }
static void e_AppUi_AddToViewStackL(void *ui, void *view, CCoeControlOld *c, int prio, int flags) { (void)view; e_AppUi_AddToStackL(ui, c, prio, flags); }
static void e_AppUi_RemoveFromViewStack(void *ui, void *view, CCoeControlOld *c) { (void)ui; (void)view; stack_remove(c); }
static void *e_AppUi_ctor(u32 *ui)
{
    extern void *vt_AppUi[];
    ui[0] = (u32)vt_AppUi; ui[1] = (u32)&g_env;
    g_appui = ui; g_env.iAppUi = ui;
    return ui;
}
static void *e_AppUi_dtor(u32 *ui, int flags) { if (g_appui == ui) { g_appui = 0; g_env.iAppUi = 0; } if (flags & 1) ng_free(ui); return ui; }
static void e_AppUi_BaseConstructL(u32 *ui, int flags)
{
    (void)ui;
    ng_log("CAknAppUi::BaseConstructL(flags 0x%x)", flags);
}
static void load_app_resources(void)
{
    char p[400]; void *f;
    ng_snprintf(p, sizeof(p), "%s/%s.rsc", ng_gamedir, ng_appname);
    f = ng_rsc_open(p);
    if (!f) { ng_snprintf(p, sizeof(p), "%s/%s.R01", ng_gamedir, ng_appname); f = ng_rsc_open(p); }
    if (!f) ng_log("application resource file not found (%s)", p);
    ng_rsc_set_app(f);
}
static void e_AppUi_ConstructL(u32 *ui) { e_AppUi_BaseConstructL(ui, 0); }
static void *e_AppUi_Application(const u32 *ui) { (void)ui; return g_app; }
static void *e_AppUi_Document(const u32 *ui) { (void)ui; return g_doc; }
static void e_AppUi_Exit(u32 *ui) { (void)ui; if (ng_next_app[0]) { ng_log("CEikAppUi::Exit of the launcher"); ng_sched_stop(); ng_exit_all(); } if (ng_process_tid) { ng_log("CEikAppUi::Exit of the launcher ignored - the program it started is running"); return; } ng_log("CEikAppUi::Exit"); ng_state = 3; ng_sched_stop(); ng_exit_all(); }
static void e_AppUi_ApplicationRect(TRect *ret, const u32 *ui) { (void)ui; ret->x0 = 0; ret->y0 = 0; ret->x1 = 176; ret->y1 = 208; }
static u64 e_AppUi_MopSupplyObject(u32 *ui, u32 uid) { (void)ui; (void)uid; return 0; }
static void *e_AppUi_MopNext(u32 *ui) { (void)ui; return 0; }
static void e_AppUi_nop(u32 *ui) { (void)ui; }
static int e_AppUi_zero(u32 *ui) { (void)ui; return 0; }
static void e_AppUi_ProcessCommandL(u32 *ui, int cmd) { ng_vcall(ui, 17, (u32)cmd, 0, 0); }
static void e_AppUi_InputCapabilities(u32 *ret, const u32 *ui) { (void)ui; ret[0] = 0; ret[1] = 0; ret[2] = 0; }
static u32 dummy_cba[32];
static void *e_AppUi_Cba(u32 *ui) { (void)ui; if (!dummy_cba[0]) { dummy_cba[0] = (u32)vt_Ctl; dummy_cba[1] = (u32)vt_CtlMop; } return dummy_cba; }
static void e_Cba_nop(void *c) { (void)c; }
void *vt_AppUi[] = { 0, 0, e_AppUi_dtor,
    /*1 HandleWsEventL*/ e_AppUi_nop, /*2 PrepareToExit*/ e_AppUi_nop, e_AppUi_nop, e_AppUi_nop, /*5 InputCapabilities*/ e_AppUi_InputCapabilities,
    /*6 HandleKeyEventL*/ e_AppUi_zero, /*7 HandleForegroundEventL*/ e_AppUi_nop, e_AppUi_nop, e_AppUi_nop, e_AppUi_nop, e_AppUi_nop, e_AppUi_zero,
    /*13 ConstructL*/ e_AppUi_ConstructL, e_AppUi_nop, /*15 ProcessCommandParametersL*/ e_AppUi_zero, e_AppUi_nop, /*17 HandleCommandL*/ e_AppUi_nop,
    e_AppUi_zero, e_AppUi_nop, e_AppUi_nop, /*21 HandleError*/ e_AppUi_zero, e_AppUi_nop, e_AppUi_zero, e_AppUi_nop, e_AppUi_nop, e_AppUi_zero, e_AppUi_zero };

static void *e_Doc_ctor(u32 *doc, void *app) { extern void *vt_Doc[]; doc[0] = (u32)vt_Doc; doc[1] = (u32)app; return doc; }
static void *e_Doc_dtor(u32 *doc, int flags) { if (g_doc == doc) g_doc = 0; if (flags & 1) ng_free(doc); return doc; }
static void e_Doc_nop(u32 *d) { (void)d; }
static int e_Doc_zero(u32 *d) { (void)d; return 0; }
void *vt_Doc[] = { 0, 0, e_Doc_dtor, e_Doc_nop, e_Doc_zero, e_Doc_zero, e_Doc_zero, e_Doc_nop, e_Doc_nop, e_Doc_nop, e_Doc_nop, e_Doc_nop, e_Doc_nop,
    e_Doc_zero, e_Doc_nop, e_Doc_zero, e_Doc_zero, e_Doc_nop, e_Doc_nop, e_Doc_zero, e_Doc_zero, e_Doc_nop, e_Doc_nop };

static void *e_App_ctor(u32 *app) { extern void *vt_App[]; app[0] = (u32)vt_App; return app; }
static void *e_App_dtor(u32 *app, int flags) { if (g_app == app) g_app = 0; if (flags & 1) ng_free(app); return app; }
static void e_App_nop(u32 *a) { (void)a; }
static int e_App_zero(u32 *a) { (void)a; return 0; }
static void app_filename(u32 *ret, const char *ext)
{
    char t[300]; int i, n;
    n = ng_snprintf(t, sizeof(t), "E:\\system\\apps\\%s\\%s.%s", ng_appname, ng_appname, ext);
    ret[0] = (3u << 28) | (u32)n; ret[1] = 256;
    for (i = 0; i < n; i++) ((u16 *)(ret + 2))[i] = (u16)(u8)t[i];
}
static void e_App_AppFullName(u32 *ret, const u32 *app) { (void)app; app_filename(ret, "app"); }
static void e_App_DllName(u32 *ret, const u32 *app) { (void)app; app_filename(ret, "app"); }
static void e_App_ResourceFileName(u32 *ret, const u32 *app) { (void)app; app_filename(ret, "rsc"); }
static void e_App_BitmapStoreName(u32 *ret, const u32 *app) { (void)app; app_filename(ret, "mbm"); }
void *vt_App[] = { 0, 0, e_App_dtor, e_App_nop, e_App_zero, e_App_zero, e_App_zero, e_App_zero, e_App_AppFullName, e_App_nop, e_App_nop, e_App_nop,
    e_App_BitmapStoreName, e_App_ResourceFileName, e_App_zero };

// AVKON notes: log the text instead of showing a dialog
static void *e_Note_ctor(u32 *n) { n[0] = (u32)vt_Ctl; return n; }
static int e_Note_ExecuteLD(u32 *n, const void *text) { ng_log("AVKON note: %S", text); ng_free(n); return 0; }

// ---------------------------------------------------------------- keys
int ng_keylog = 0;
static u32 scan_to_code(int scan)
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
static void offer(u32 code, int scan, int type)
{
    u32 ev[4]; int i; u32 r = 0;
    ev[0] = code; ev[1] = (u32)scan; ev[2] = 0; ev[3] = 0;
    for (i = 0; i < g_stack_n; i++) {
        CCoeControlOld *c = g_stack[i].c;
        int err = ng_vcall_trap(&r, c, 1, (u32)ev, (u32)type, 0);
        if (err == -9999) return;
        if (err) { ng_log("OfferKeyEventL left with %d", err); return; }
        if (ng_keylog) ng_log("key: type %d code 0x%x scan 0x%x -> control %p (OfferKeyEventL at game+0x%x) returned %u", type, code, scan, c, ng_code_off((u32)VFN(c, 1)), r);
        if (r == 1) return;
    }
    if (g_appui) { int err = ng_vcall_trap(&r, g_appui, 6, (u32)ev, (u32)type, 0); if (err && err != -9999) ng_log("HandleKeyEventL left with %d", err); }
}
void ng_fw_key(int scan, int down)
{
    if (ng_state != 2) return;
    if (ng_ws_active()) { ng_ws_key(scan, down); return; }
    if (scan < 0) {                                   // -1 = application went to the background, -2 = back in the foreground
        u32 r; int err;
        if (!g_appui) return;
        err = ng_vcall_trap(&r, g_appui, 7, scan == -2 ? 1 : 0, 0, 0);       // HandleForegroundEventL(TBool)
        if (err && err != -9999) ng_log("HandleForegroundEventL left with %d", err);
        return;
    }
    if (down) { offer(0, scan, 3); offer(scan_to_code(scan), scan, 1); }
    else offer(0, scan, 2);
}

void ng_views_reset(void);
void ng_players_reset(void);
// ---------------------------------------------------------------- boot
void ng_fw_boot(void *newApplication)
{
    u32 r = 0; int err;
    ng_memset(&g_env, 0, sizeof(g_env)); g_statics_n = 0;
    { int i; for (i = 0; i < 16; i++) vt_Env[2 + i] = ng_vstubs[i]; }
    g_env.vt = vt_Env; g_env.iFsSession = 0x46000001; g_env.iWsSession[0] = 0x57000001;
    g_env.rest[1] = (u32)ng_window_gc(); g_env.rest[2] = (u32)ng_font_default(); g_env.rest[3] = (u32)ng_screen_device();      // iSystemGc 0x34, iNormalFont 0x38, iScreen 0x3c
    g_stack_n = 0; ng_views_reset();
    if (!ng_chained) { ng_players_reset(); ng_ws_reset(); } else ng_ws_focus(0);       // the application that took over is in front of the program started before it
    load_app_resources();
    g_app = ((void *(*)(void))newApplication)();
    ng_log("NewApplication -> %p", g_app);
    if (!g_app) return;
    err = ng_vcall_trap(&r, g_app, 12, 0, 0, 0);                  // CEikApplication::CreateDocumentL()
    g_doc = (void *)r;
    ng_log("CreateDocumentL -> %p (leave %d)", g_doc, err);
    if (err || !g_doc) return;
    err = ng_vcall_trap(&r, g_doc, 17, 0, 0, 0);                  // CEikDocument::CreateAppUiL()
    g_appui = (void *)r; g_env.iAppUi = g_appui;
    ng_log("CreateAppUiL -> %p (leave %d)", g_appui, err);
    if (err || !g_appui) return;
    err = ng_vcall_trap(&r, g_appui, 13, 0, 0, 0);                // ConstructL()
    ng_log("AppUi::ConstructL done (leave %d)", err);
    if (err) return;
    err = ng_vcall_trap(&r, g_appui, 7, 1, 0, 0);                 // HandleForegroundEventL(ETrue)
    if (err) ng_log("HandleForegroundEventL left with %d", err);
    ng_log("entering scheduler loop");
    ng_sched_loop();
    ng_log("scheduler loop ended");
}

// ---------------------------------------------------------------- small UI / system stubs
static u32 g_dummy_obj[16];
static void *dummy_dtor(void *o, int flags) { if ((flags & 1) && o != g_dummy_obj) ng_free(o); return o; }
static void *vt_Dummy[2 + 20];
static void dummy_vt_init(void) { int i; if (vt_Dummy[2]) return; vt_Dummy[2] = (void *)dummy_dtor; for (i = 1; i < 20; i++) vt_Dummy[2 + i] = ng_vstubs[i]; }
static void *dummy_new(void) { u32 *o = (u32 *)ng_new_cbase(64); dummy_vt_init(); o[0] = (u32)vt_Dummy; return o; }
static void *e_KeySounds(void *ui) { (void)ui; dummy_vt_init(); g_dummy_obj[0] = (u32)vt_Dummy; return g_dummy_obj; }
// ArenaFramework factory (ordinal 154, name unknown): the game keeps the object and later calls its virtuals (seen: slot at +0x78).
// Without the N-Gage Arena there is nothing to do, so every virtual is a harmless stub returning 0.
static void *vt_Arena[2 + 64];
static void *e_Arena_New(void *a, void *observer);
void *ng_shim_new(int push) { void *o = e_Arena_New(0, 0); if (push) ng_cleanup_push(1, o, 0); return o; }
static void *e_Arena_New(void *a, void *observer)
{
    u32 *o = (u32 *)ng_new_cbase(1024); int i; (void)a; (void)observer;
    if (!vt_Arena[2]) { vt_Arena[2] = (void *)dummy_dtor; for (i = 1; i < 64; i++) vt_Arena[2 + i] = ng_vstubs[i]; }
    o[0] = (u32)vt_Arena; return o;
}
static void e_obj_nop(void *o) { (void)o; }
static int e_obj_zero(void *o) { (void)o; return 0; }
static int e_obj_one(void *o) { (void)o; return 1; }
static void *e_ErrorUI_NewL(void) { return dummy_new(); }
// RSystemAgent: every state reads 0, notifications never fire
static u32 *e_SysAgent_ctor(u32 *t) { t[0] = 0; return t; }       /* an R-session object is one word */
static u32 *e_SysAgentEvent_ctor(u32 *t) { ng_memset(t, 0, 16); return t; }
static void e_SysAgentEvent_SetRequestStatus(u32 *t, int *status) { t[0] = (u32)status; }
static void e_SysAgentEvent_SetUid(u32 *t, u32 uid) { t[1] = uid; }
static int e_SysAgentEvent_State(u32 *t) { (void)t; return 0; }
static void e_SysAgent_NotifyOnEvent(u32 *t, u32 *ev) { (void)t; if (ev[0]) *(int *)ev[0] = KRequestPending; }
static void e_SysAgent_NotifyEventCancel(u32 *t) { (void)t; }
// RSystemAgent::GetState: a phone that is on, has a SIM and network, no call, not charging, battery fine
static int sysagent_state(u32 uid)
{
    switch (uid) {
    case 0x100052C5: return 1;      // phone power: on
    case 0x100052C6: return 0;      // SIM status: ok
    case 0x100052C7: return 0;      // network status: available
    case 0x100052C8: return 0;      // network strength / inbox: normal
    case 0x100052C9: return 1;      // charger: disconnected
    case 0x100052CA: return 0;      // battery: ok
    case 0x100052CB: return 0;      // current call: none
    default: return 0;
    }
}
static int e_SysAgent_GetState(u32 *t, u32 uid) { int v = sysagent_state(uid); static int n; (void)t; if (n++ < 16) ng_log("SystemAgent::GetState(0x%x) -> %d", uid, v); return v; }

// GAMECOMMS (Bluetooth multiplayer) is not provided. @26 creates the device-list control: hand out an empty control so
// that games which build it at start-up keep going; every other entry point stays a logged stub returning 0.
static void *e_GameComms_ListNewL(void)
{
    CCoeControlOld *c = (CCoeControlOld *)ng_new_cbase(0x200);
    ctl_ctor(c);
    return c;
}
// CCommandLineArguments: one argument, the application's own name
typedef struct { void **vt; int n; } CCmdOld;
static void *cmd_dtor(CCmdOld *c, int flags) { if (flags & 1) ng_free(c); return c; }
static void *vt_Cmd[] = { 0, 0, cmd_dtor };
static void *e_Cmd_NewL(void) { CCmdOld *c = (CCmdOld *)ng_new_cbase(sizeof(CCmdOld)); c->vt = vt_Cmd; c->n = 2; return c; }
static void *e_Cmd_NewLC(void) { void *c = e_Cmd_NewL(); ng_cleanup_push(1, c, 0); return c; }
static int e_Cmd_Count(const CCmdOld *c) { return c->n; }
static u64 e_Cmd_Arg(const CCmdOld *c, int i)
{
    // argument 0 = the program that hosts applications, argument 1 = full name of the application itself
    static u16 nm[2][160]; char t[160]; int k = 0, n; (void)c;
    if (i <= 0) n = ng_snprintf(t, sizeof(t), "Z:\\system\\programs\\apprun.exe");
    else n = ng_snprintf(t, sizeof(t), "E:\\system\\apps\\%s\\%s.app", ng_appname, ng_appname);
    i = i > 0 ? 1 : 0;
    for (k = 0; k < n; k++) nm[i][k] = (u16)(u8)t[k];
    return (u64)((1u << 28) | (u32)n) | ((u64)(u32)nm[i] << 32);
}
static int e_Ws_NumWindowGroups(void *ws, int prio) { (void)ws; (void)prio; return 1; }

// CApaCommandLine: empty command line
static void *e_ApaCmd_NewL(const void *des) { (void)des; return dummy_new(); }
static u64 e_ApaCmd_empty(void *c) { (void)c; return (u64)(1u << 28); }
void ng_caf_append_int(void *arr, int v);
static int e_Ws_WindowGroupList(void *ws, int prio, void *arr) { (void)ws; (void)prio; if (arr) ng_caf_append_int(arr, 1); return 0; }       /* one window group: ours */
static void *e_WgName_NewLC(void *ws) { void *o = dummy_new(); (void)ws; ng_cleanup_push(1, o, 0); return o; }
static u32 *e_Task_ctor(u32 *t, void *ws) { t[0] = (u32)ws; t[1] = 0; return t; }

// CAknView / CAknViewAppUi: the views are plain objects of the game; activation calls DoActivateL / DoDeactivate
// CAknView vtable: [1] Id, [3] HandleCommandL, [8] DoActivateL(prevViewId, customMessageId, customMessage), [9] DoDeactivate
#define VIEW_MAX 16
static void *g_views[VIEW_MAX]; static u32 g_view_ids[VIEW_MAX]; static int g_nviews = 0; static void *g_view_cur = 0; static u32 g_view_pending = 0;
static void *view_dtor(u32 *v, int flags) { int i; for (i = 0; i < g_nviews; i++) if (g_views[i] == v) g_views[i] = 0; if (g_view_cur == v) g_view_cur = 0; if (flags & 1) ng_free(v); return v; }
static void view_nop(void *v) { (void)v; }
static int view_zero(void *v) { (void)v; return 0; }
static void *vt_View[] = { 0, 0, view_dtor, view_zero, view_nop, view_nop, view_zero, view_nop, view_zero, view_zero, view_nop, view_nop, view_nop, view_nop, view_nop, view_nop };
static void *e_View_ctor(u32 *v) { v[0] = (u32)vt_View; return v; }
static void e_ViewAppUi_AddViewL(void *ui, void *view)
{
    (void)ui;
    if (g_nviews >= VIEW_MAX) return;
    g_views[g_nviews] = view; g_view_ids[g_nviews] = ng_vcall(view, 1, 0, 0, 0); g_nviews++;
    ng_log("view 0x%x added", g_view_ids[g_nviews - 1]);
}
static void view_activate(void *arg)
{
    static u32 prev[2]; static u32 empty8[2]; int i; u32 r; (void)arg;
    u32 id = g_view_pending;
    for (i = 0; i < g_nviews; i++) if (g_views[i] && g_view_ids[i] == id) {
        if (g_view_cur && g_view_cur != g_views[i]) { int e = ng_vcall_trap(&r, g_view_cur, 9, 0, 0, 0); if (e && e != -9999) ng_log("DoDeactivate left %d", e); }
        g_view_cur = g_views[i];
        empty8[0] = 1u << 28; empty8[1] = 0;
        int e = ng_vcall_trap(&r, g_views[i], 8, (u32)prev, 0, (u32)empty8);
        ng_log("view 0x%x activated (leave %d)", id, e);
        prev[1] = id;
        return;
    }
    ng_log("ActivateLocalViewL: view 0x%x is not registered", id);
}
static void e_ViewAppUi_ActivateLocalViewL(void *ui, u32 uid) { (void)ui; g_view_pending = uid; ng_post(view_activate, g_views, 1); }
void ng_views_reset(void) { g_nviews = 0; g_view_cur = 0; g_coeview_done = 0; }
static void *e_View_AppUi(void *v) { (void)v; return g_appui; }
static void e_View_ClientRect(TRect *ret, void *v) { (void)v; ret->x0 = 0; ret->y0 = 0; ret->x1 = 176; ret->y1 = 208; }
static u64 e_View_MopSupplyObject(void *v, u32 uid) { (void)v; (void)uid; return 0; }
static void *e_StatusPane(void *x) { (void)x; return ng_udummy(); }
static void *e_StatusPane_ControlL(void *sp, u32 uid) { CCoeControlOld *c = (CCoeControlOld *)ng_new_cbase(0x200); (void)sp; (void)uid; ctl_ctor(c); return c; }
static void e_View_ProcessCommandL(void *v, int cmd) { ng_vcall(v, 3, (u32)cmd, 0, 0); }

// "universal dummy": an object every virtual function of which returns the object itself. Stands in for pieces of the
// AVKON user interface (status pane, title pane, menu bar, app-ui factory) that a self-drawing game only pokes at.
static u32 g_udummy[0x100];
static void *udummy_fn(void) { return g_udummy; }
static void *vt_U[2 + 80];
static void *ng_udummy(void)
{
    int i;
    if (!vt_U[2]) for (i = 0; i < 80; i++) vt_U[2 + i] = (void *)udummy_fn;
    g_udummy[0] = (u32)vt_U; g_udummy[1] = (u32)vt_U;
    return g_udummy;
}
static void *e_udummy(void *x) { (void)x; return ng_udummy(); }

// CCoeAppUi::RegisterViewL(MCoeView&): the view server would activate the application's first view right away.
// MCoeView vtable: [0] ViewId, [1] ViewActivatedL(prevViewId, customMessageId, customMessage), [2] ViewDeactivated
static void coeview_activate(void *view)
{
    static u32 prev[2]; static u32 empty8[2]; u32 r;
    empty8[0] = 1u << 28; empty8[1] = 0;
    int e = ng_call_trap(&r, VFN(view, 1), (u32)view, (u32)prev, 0, (u32)empty8);
    ng_log("MCoeView::ViewActivatedL called (leave %d)", e);
}
static int g_coeview_done = 0;
static void e_AppUi_RegisterViewL(void *ui, void *view) { (void)ui; if (!g_coeview_done) { g_coeview_done = 1; ng_post(coeview_activate, view, 5); } }
static void e_AppUi_ActivateViewL(void *ui, const u32 *viewid) { (void)ui; (void)viewid; }

// task list: no other application is ever found
static u32 *e_TaskList_ctor(u32 *t, void *ws) { t[0] = (u32)ws; return t; }
static void e_TaskList_FindApp(u32 *ret, u32 *t, u32 uid) { (void)uid; ret[0] = t[0]; ret[1] = 0; }       // TApaTask { RWsSession&, wgId }
static int e_Task_Exists(const u32 *t) { (void)t; return 0; }
static u32 e_Task_ThreadId(const u32 *t) { (void)t; return 0; }

// ---------------------------------------------------------------- HAL
static int e_HAL_Get(int attr, int *val)
{
    switch (attr) {
    case 4: *val = 0x101f8c19; return 0;        // EModel / machine uid of the N-Gage
    case 5: *val = 0x101f8c19; return 0;
    case 11: *val = 104000; return 0;           // ECPUSpeed kHz
    case 14: *val = 15625; return 0;            // ESystemTickPeriod (1/64 s)
    case 15: *val = 16 << 20; return 0;
    case 16: *val = 14 << 20; return 0;         // EMemoryRAMFree: Tony Hawk refuses to start with 8 MB
    case 31: *val = 176; return 0;
    case 32: *val = 208; return 0;
    case 35: *val = 4096; return 0;
    }
    ng_log("HAL::Get(%d) - unknown attribute, returning 0", attr);
    *val = 0;
    return 0;
}

// ---------------------------------------------------------------- ETEL: one idle voice line that never changes state
// (the games watch the line to mute themselves during a call; "no telephony at all" makes Puyo Pop keep its sound off)
static int *g_line_status = 0;
static u32 *e_Tel_ctor(u32 *t) { t[0] = 0; t[1] = 0; return t; }
static int e_Tel_ok(void *t) { (void)t; return 0; }
// RBasicGsmPhone::GetGsmPhoneId: MBasicGsmPhoneId::TId = 4 x TBuf<50> (manufacturer, model, revision, serial = IMEI).
// An N-Gage answered "Nokia" / "NEM-4"
static void tbuf50(u32 *b, const char *s) { int n = 0; u16 *o = (u16 *)(b + 2); while (s[n] && n < 50) { o[n] = (u8)s[n]; n++; } b[0] = (3u << 28) | (u32)n; b[1] = 50; }
static int e_Gsm_GetPhoneId(void *t, u32 *id)
{
    const char *imei = "000000000000000"; (void)t;       // all zeros (by design): nothing of the real phone leaves it
    tbuf50(id, "Nokia"); tbuf50(id + 27, "NEM-4"); tbuf50(id + 54, "V 4.03"); tbuf50(id + 81, imei);
    return 0;
}
static void e_Tel_nop(void *t) { (void)t; }
static void tel_name(u32 *tbuf, const char *nm) { u16 *o = (u16 *)(tbuf + 2); int n = 0; while (nm[n]) { o[n] = (u16)nm[n]; n++; } tbuf[0] = (tbuf[0] & 0xf0000000) | (u32)n; }
static int e_Tel_EnumeratePhones(void *t, int *n) { (void)t; *n = 1; return 0; }
static int e_Tel_GetPhoneInfo(void *t, int index, u32 *info) { (void)t; (void)index; info[0] = 2; if ((info[1] >> 28) == 3) tel_name(info + 1, "NGPhone"); return 0; }
static int e_Tel_GetLineInfo(void *t, int index, u32 *info) { (void)t; (void)index; info[0] = 1; info[1] = 4; if ((info[2] >> 28) == 3) tel_name(info + 2, "Voice"); return 0; }
static int e_Tel_GetStatus(void *line, int *status) { (void)line; *status = 1; return 0; }
static int e_Tel_GetPhoneStatus(void *ph, int *st) { (void)ph; st[0] = 0; st[1] = 0; return 0; }      /* RCall::EStatusIdle */
static void e_Tel_NotifyStatusChange(void *line, int *status, int *callstatus) { (void)line; (void)callstatus; *status = KRequestPending; g_line_status = status; }
static void e_Tel_NotifyStatusChangeCancel(void *line) { (void)line; if (g_line_status && *g_line_status == KRequestPending) *g_line_status = KErrCancel; g_line_status = 0; }

// ---------------------------------------------------------------- CMdaAudioOutputStream (timing-accurate, sound through host_audio)
#define AQ_MAX 16
typedef struct { void **vt; void *cb; int rate, channels, volume; const void *q[AQ_MAX]; int qn; const void *cq[AQ_MAX]; int cqn; int open; u32 fifo_end; int fifo_live; } NgAudio;
static void aud_cb(NgAudio *a, int slot, u32 a1, u32 a2)
{
    u32 r; int e = ng_call_trap(&r, VFN(a->cb, slot), (u32)a->cb, a1, a2, 0);
    if (e && e != -9999) ng_log("audio callback %d left with %d", slot, e);
}
static void aud_open_done(void *p) { NgAudio *a = (NgAudio *)p; if (!a->open) a->open = 1; aud_cb(a, 0, 0, 0); }
// Timing model of the real stream: the device keeps a small FIFO (AUD_LEAD ms). A written buffer is "copied" as soon as
// it fits (MaoscBufferCopied follows at once), the FIFO drains in real time, and when it runs dry with nothing queued the
// client gets MaoscPlayComplete(KErrUnderflow). Games that write from the callback are paced at exactly the sample rate.
#define AUD_LEAD 150
#define A_PUMP(a) ((void *)((u8 *)(a) + 1))
#define A_UNDER(a) ((void *)((u8 *)(a) + 2))
#define A_COPIED(a) ((void *)((u8 *)(a) + 3))
#define A_STOPPED(a) ((void *)((u8 *)(a) + 4))
static void aud_pump(void *p);
static void aud_copied(void *p)
{
    NgAudio *a = (NgAudio *)((u8 *)p - 3); int i;
    if (!a->cqn) return;
    const void *des = a->cq[0];
    for (i = 0; i < a->cqn - 1; i++) a->cq[i] = a->cq[i + 1];
    a->cqn--;
    aud_cb(a, 1, 0, (u32)des);                 // MaoscBufferCopied(KErrNone, buffer)
}
static void aud_underflow(void *p)
{
    NgAudio *a = (NgAudio *)((u8 *)p - 2);
    if (a->qn || !a->fifo_live) return;
    if ((s32)(a->fifo_end - host_time_ms()) > 0) { ng_post(aud_underflow, A_UNDER(a), a->fifo_end - host_time_ms()); return; }
    a->fifo_live = 0;
    aud_cb(a, 2, (u32)-10, 0);                 // MaoscPlayComplete(KErrUnderflow)
}
static void aud_pump(void *p)
{
    NgAudio *a = (NgAudio *)((u8 *)p - 1); int i;
    ng_unpost_arg(A_PUMP(a));
    while (a->qn) {
        u32 now = host_time_ms();
        if (!a->fifo_live || (s32)(a->fifo_end - now) < 0) { a->fifo_end = now; a->fifo_live = 1; }
        s32 lead = (s32)(a->fifo_end - now);
        if (lead > AUD_LEAD) { ng_post(aud_pump, A_PUMP(a), (u32)(lead - AUD_LEAD)); return; }
        const void *des = a->q[0];
        int bytes = d_len(des), bps = a->rate * 2 * a->channels;
        for (i = 0; i < a->qn - 1; i++) a->q[i] = a->q[i + 1];
        a->qn--;
        host_audio(1, d_ptr(des), bytes, 0);
        a->fifo_end += bps ? (u32)(((u64)bytes * 1000) / (u32)bps) : 20;
        if (a->cqn < AQ_MAX) a->cq[a->cqn++] = des;
        ng_post(aud_copied, A_COPIED(a), 1);
        ng_unpost_arg(A_UNDER(a));
        ng_post(aud_underflow, A_UNDER(a), a->fifo_end - now + 1);
    }
}
static void aud_unpost_all(NgAudio *a) { ng_unpost_arg(a); ng_unpost_arg(A_PUMP(a)); ng_unpost_arg(A_UNDER(a)); ng_unpost_arg(A_COPIED(a)); ng_unpost_arg(A_STOPPED(a)); }
static void *aud_dtor(NgAudio *a, int flags) { aud_unpost_all(a); host_audio(2, 0, 0, 0); if (flags & 1) ng_free(a); return a; }
static void aud_SetAudioPropertiesL(NgAudio *a, int rate, int ch)
{
    int hz = 8000;
    if (rate & 0x10) hz = 8000; else if (rate & 0x40) hz = 11025; else if (rate & 0x100) hz = 16000; else if (rate & 0x400) hz = 22050;
    else if (rate & 0x1000) hz = 32000; else if (rate & 0x4000) hz = 44100; else if (rate & 0x10000) hz = 48000;
    int chn = (ch & 0x04000000) ? 2 : 1;
    if (a->open == 2 && a->rate == hz && a->channels == chn) return;       // some games repeat the call for every buffer
    a->rate = hz; a->channels = chn; a->open = 2;
    ng_log("audio: %d Hz, %d channel(s)", a->rate, a->channels);
    host_audio(0, 0, a->rate, a->channels);
}
static void aud_Open(NgAudio *a, void *settings) { (void)settings; ng_post(aud_open_done, a, 1); }
static int aud_MaxVolume(NgAudio *a) { (void)a; return 9; }
static int aud_Volume(NgAudio *a) { return a->volume; }
static void aud_SetVolume(NgAudio *a, int v) { a->volume = v; ng_log("audio: game sets volume %d (max 9)", v); host_audio(3, 0, v, 9); }
static void aud_SetPriority(NgAudio *a, int p, int pref) { (void)a; (void)p; (void)pref; }
static void aud_WriteL(NgAudio *a, const void *des)
{
    static int logged = 0;
    if (logged < 3) { logged++; ng_log("audio: WriteL %d bytes (queue %d)", d_len(des), a->qn); }
    if (a->qn >= AQ_MAX) { ng_log("audio queue full"); ng_leave(KErrGeneral); }
    ng_unpost_arg(A_STOPPED(a));               // Stop and at once a new buffer (SonicN): a late "cancelled" would make the game drop its stream and wait 100 ms
    a->q[a->qn++] = des;
    ng_post(aud_pump, A_PUMP(a), 0);
}
static void aud_stop_done(void *p) { NgAudio *a = (NgAudio *)((u8 *)p - 4); aud_cb(a, 2, (u32)KErrCancel, 0); }
static void aud_Stop(NgAudio *a)
{
    int had = a->qn || a->cqn || a->fifo_live;
    { static int n = 0; if (n < 5) { n++; ng_log("audio: Stop (queue %d, device fifo %s)", a->qn, a->fifo_live ? "busy" : "empty"); } }
    ng_unpost_arg(A_PUMP(a)); ng_unpost_arg(A_UNDER(a)); ng_unpost_arg(A_COPIED(a)); ng_unpost_arg(a);
    a->qn = 0; a->cqn = 0; a->fifo_live = 0;
    host_audio(2, 0, 0, 0);
    if (had) ng_post(aud_stop_done, A_STOPPED(a), 1);
}
static const void *aud_Position(NgAudio *a) { static s64 pos; (void)a; return &pos; }
static void *vt_Audio[] = { 0, 0, aud_dtor, aud_SetAudioPropertiesL, aud_Open, aud_MaxVolume, aud_Volume, aud_SetVolume, aud_SetPriority, aud_WriteL, aud_Stop, aud_Position };
// ---------------------------------------------------------------- CMdaAudioPlayerUtility (WAV clips from memory, mixed in software)
// Old class: CBase + pure virtuals Play, Stop, SetVolume, SetRepeats, SetVolumeRamp, Duration, MaxVolume.
// Callback MMdaAudioPlayerCallback: MapcInitComplete(err, duration&), MapcPlayComplete(err).
#define MIX_RATE 16000
#define MIX_LEAD 120
#define PL_MAX 24
typedef struct NgPlayer { void **vt; void *cb; const u8 *pcm; u32 n; int bits, rate, ch, volume, repeats, left, playing, err; u32 pos, frac; s64 dur; } NgPlayer;
static NgPlayer *g_players[PL_MAX];
static int g_mix_on = 0, g_mix_open = 0; static u32 g_mix_until = 0;
static void pl_cb(NgPlayer *p, int slot, u32 a1, u32 a2)
{
    u32 r; int e = ng_call_trap(&r, VFN(p->cb, slot), (u32)p->cb, a1, a2, 0);
    if (e && e != -9999) ng_log("audio player callback %d left with %d", slot, e);
}
static void pl_init_done(void *q) { NgPlayer *p = (NgPlayer *)q; pl_cb(p, 0, (u32)p->err, (u32)&p->dur); }
static void pl_play_done(void *q) { NgPlayer *p = (NgPlayer *)((u8 *)q - 1); pl_cb(p, 1, 0, 0); }
static void mix_tick(void *unused)
{
    static s16 buf[MIX_RATE / 4]; int i, k, any = 0; (void)unused;
    u32 now = host_time_ms();
    if ((s32)(g_mix_until - now) < 0) g_mix_until = now;
    s32 need_ms = (s32)(now + MIX_LEAD - g_mix_until);
    for (k = 0; k < PL_MAX; k++) if (g_players[k] && g_players[k]->playing) any = 1;
    if (!any) { g_mix_on = 0; return; }
    if (need_ms > 0) {
        int n = (int)((u32)need_ms * MIX_RATE / 1000);
        if (n > (int)(sizeof(buf) / 2)) n = (int)(sizeof(buf) / 2);
        for (i = 0; i < n; i++) buf[i] = 0;
        for (k = 0; k < PL_MAX; k++) {
            NgPlayer *p = g_players[k];
            if (!p || !p->playing) continue;
            u32 step = (u32)(((u64)p->rate << 16) / MIX_RATE);
            for (i = 0; i < n; i++) {
                if (p->pos >= p->n) {
                    if (p->left > 0 || p->left == -2) { if (p->left > 0) p->left--; p->pos = 0; p->frac = 0; }
                    else { p->playing = 0; ng_post(pl_play_done, (u8 *)p + 1, 1); break; }
                }
                int v;
                if (p->bits == 8) v = ((int)p->pcm[p->pos * (u32)p->ch] - 128) << 8;
                else { const u8 *q = p->pcm + p->pos * 2 * (u32)p->ch; v = (s16)(q[0] | (q[1] << 8)); }
                v = buf[i] + v * p->volume / 10;
                buf[i] = (s16)(v > 32767 ? 32767 : (v < -32768 ? -32768 : v));
                p->frac += step; p->pos += p->frac >> 16; p->frac &= 0xffff;
            }
        }
        if (!g_mix_open) { g_mix_open = 1; ng_log("audio player: mixing at %d Hz mono", MIX_RATE); host_audio(0, 0, MIX_RATE, 1); host_audio(3, 0, 9, 9); }
        host_audio(1, buf, n * 2, 0);
        g_mix_until += (u32)n * 1000 / MIX_RATE;
    }
    ng_post(mix_tick, &g_mix_on, 40);
}
static void *pl_dtor(NgPlayer *p, int flags)
{
    int k; for (k = 0; k < PL_MAX; k++) if (g_players[k] == p) g_players[k] = 0;
    ng_unpost_arg(p); ng_unpost_arg((u8 *)p + 1);
    if (flags & 1) ng_free(p);
    return p;
}
static void pl_Play(NgPlayer *p)
{
    { static int n = 0; if (n < 3) { n++; ng_log("audio player: Play (%u samples, volume %d)", p->n, p->volume); } }
    if (!p->pcm || !p->n) { ng_post(pl_play_done, (u8 *)p + 1, 1); return; }
    p->pos = 0; p->frac = 0; p->left = p->repeats; p->playing = 1;
    if (!g_mix_on) { g_mix_on = 1; ng_post(mix_tick, &g_mix_on, 1); }
}
static void pl_Stop(NgPlayer *p) { p->playing = 0; ng_unpost_arg((u8 *)p + 1); }
static void pl_SetVolume(NgPlayer *p, int v) { p->volume = v < 0 ? 0 : (v > 10 ? 10 : v); }
static void pl_SetRepeats(NgPlayer *p, int times, const void *silence) { (void)silence; p->repeats = times; if (p->playing) p->left = times; }
static void pl_SetVolumeRamp(NgPlayer *p, const void *t) { (void)p; (void)t; }
static const void *pl_Duration(NgPlayer *p) { return &p->dur; }
static int pl_MaxVolume(NgPlayer *p) { (void)p; return 10; }
static void *vt_Player[] = { 0, 0, pl_dtor, pl_Play, pl_Stop, pl_SetVolume, pl_SetRepeats, pl_SetVolumeRamp, pl_Duration, pl_MaxVolume };
static void *e_Player_NewDesL(const void *des, void *cb, int prio, int pref, void *server)
{
    NgPlayer *p = (NgPlayer *)ng_new_cbase(sizeof(NgPlayer)); int k; (void)prio; (void)pref; (void)server;
    const u8 *d = (const u8 *)d_ptr(des); u32 len = (u32)d_len(des), o = 12;
    static int logged = 0;
    p->vt = vt_Player; p->cb = cb; p->volume = 10; p->err = -5;        // KErrNotSupported until a WAV is recognised
    if (len > 44 && d[0] == 'R' && d[1] == 'I' && d[2] == 'F' && d[3] == 'F' && d[8] == 'W' && d[9] == 'A') {
        int fmt = 0;
        while (o + 8 <= len) {
            u32 cl = d[o + 4] | (d[o + 5] << 8) | (d[o + 6] << 16) | ((u32)d[o + 7] << 24);
            if (d[o] == 'f' && d[o + 1] == 'm' && d[o + 2] == 't') { fmt = d[o + 8] | (d[o + 9] << 8); p->ch = d[o + 10]; p->rate = d[o + 12] | (d[o + 13] << 8) | (d[o + 14] << 16); p->bits = d[o + 22]; }
            else if (d[o] == 'd' && d[o + 1] == 'a' && d[o + 2] == 't' && d[o + 3] == 'a') {
                if (cl > len - o - 8) cl = len - o - 8;
                if (fmt == 1 && p->ch >= 1 && p->rate > 0 && (p->bits == 8 || p->bits == 16)) { p->pcm = d + o + 8; p->n = cl / (u32)(p->ch * p->bits / 8); p->err = 0; }
                break;
            }
            o += 8 + cl + (cl & 1);
        }
        if (logged < 4) { logged++; ng_log("audio player: WAV format %d, %d Hz, %d bit, %d channel(s), %u samples%s", fmt, p->rate, p->bits, p->ch, p->n, p->err ? " - not supported" : ""); }
    } else if (logged < 4) { logged++; ng_log("audio player: clip of %u bytes is not a WAV (starts %02x %02x %02x %02x) - silent", len, len > 0 ? d[0] : 0, len > 1 ? d[1] : 0, len > 2 ? d[2] : 0, len > 3 ? d[3] : 0); }
    if (!p->err) p->dur = (s64)p->n * 1000000 / p->rate;
    for (k = 0; k < PL_MAX; k++) if (!g_players[k]) { g_players[k] = p; break; }
    ng_post(pl_init_done, p, 1);
    return p;
}
void ng_players_reset(void) { int k; for (k = 0; k < PL_MAX; k++) g_players[k] = 0; g_mix_on = 0; g_mix_open = 0; g_mix_until = 0; }

// VIBRACTRL (CVibraControl): the firmware DLL talks ISI messages to the modem, which we do not have. Replaced here:
// the app gives nghostVibra(ms, intensity) (808 motor, respects "Vibration in games"; 0 ms = stop).
// vtable as in the original: [2] dtor, [3] StartVibraL(TUint16 ms), [4] StopVibraL(), [5] VibraSettings(), [6] StartVibraL(ms, TInt intensity)
extern void nghostVibra(int ms, int intensity);
static void vib_start(void *o, int ms) { (void)o; ms &= 0xffff; ng_log("vibra: start %d ms", ms); nghostVibra(ms, 0); }
static void vib_start2(void *o, int ms, int in) { (void)o; ms &= 0xffff; if (in < 0) in = -in; if (in > 100) in = 100; ng_log("vibra: start %d ms, intensity %d", ms, in); nghostVibra(ms, in ? in : 1); }
static void vib_stop(void *o) { (void)o; nghostVibra(0, 0); }
static int vib_settings(void *o) { (void)o; return 1; }   // EVibraModeON
static void *vib_dtor(void *o, int flags) { if (flags & 1) ng_free(o); return o; }
static void *vt_Vibra[] = { 0, 0, vib_dtor, vib_start, vib_stop, vib_settings, vib_start2 };
static void *e_Vibra_NewL(void *observer) { u32 *o = (u32 *)ng_alloc(0x50); if (!o) ng_leave(KErrNoMemory); ng_memset(o, 0, 0x50); o[0] = (u32)vt_Vibra; o[4] = (u32)observer; return o; }
static void *e_Vibra_NewLC(void *observer) { void *o = e_Vibra_NewL(observer); ng_cleanup_push(1, o, 0); return o; }

static void *e_Audio_NewL(void *cb, void *server)
{
    NgAudio *a = (NgAudio *)ng_new_cbase(sizeof(NgAudio)); (void)server;
    a->vt = vt_Audio; a->cb = cb; a->rate = 8000; a->channels = 1; a->volume = 5;
    return a;
}

#define I(n, f) { n, (void *)f, 0 }
static int e_Tel_EnumerateCall(void *line, int *count) { (void)line; *count = 0; return 0; }
static void *e_FontSpec_ctor(u8 *t, const void *name, int height) { ng_memset(t, 0, 64);      /* TTypeface 56 + height 4 + style 4 */ (void)name; ((int *)t)[14] = height; return t; }
static void *e_Env_CreateScreenFontL(void *env, const void *spec) { (void)env; (void)spec; return ng_font_default(); }
static void e_TitlePane_SetTextL(void *tp, const void *des) { (void)tp; (void)des; }
static u32 *e_Ws_ctor2(u32 *t) { t[0] = 0; t[1] = 0; return t; }
static int e_Ws_Connect(u32 *t) { t[0] = 0x57000001; return 0; }
static int e_WinGroup_Identifier(const u32 *t) { return t[0] == 0x57470001 ? 2 : 1; }       // 1 = the application's window group, 2 = the one of a program that drives the window server itself
static int e_RChunk_OpenGlobal(int *h, const void *name, int ro, int owner) { extern int ng_chunk_find(const void *name); (void)ro; (void)owner; *h = ng_chunk_find(name); if (*h) { ng_log("RChunk::OpenGlobal(%S) -> found", name); return 0; } ng_log("RChunk::OpenGlobal(%S) -> not found (there is no second process)", name); return KErrNotFound; }
// starting another program (RApaLsSession::StartApp): there are no processes here; the request is only logged
typedef struct { void **vt; int pad[2]; char lib[160]; char doc[160]; } NgCmdLine;
static void *e_CmdLine_NewLC(void) { NgCmdLine *c = (NgCmdLine *)ng_new_cbase(sizeof(NgCmdLine)); dummy_vt_init(); c->vt = vt_Dummy; ng_cleanup_push(1, c, 0); return c; }
static void e_CmdLine_SetLibraryNameL(NgCmdLine *c, const void *des) { d_to_utf8(des, c->lib, sizeof(c->lib)); }
static void e_CmdLine_SetDocumentNameL(NgCmdLine *c, const void *des) { d_to_utf8(des, c->doc, sizeof(c->doc)); }
static void e_CmdLine_SetCommandL(NgCmdLine *c, int cmd) { (void)c; (void)cmd; }
static void exe_start(void *p)
{
    NgCmdLine *c = (NgCmdLine *)p; char hp[400], nm[40]; int i, n = ng_strlen(c->lib), s0 = 0;
    extern void ng_map_utf8(const char *in, char *out, int outsize);
    ng_map_utf8(c->lib, hp, sizeof(hp));
    for (i = 0; i < n; i++) if (c->lib[i] == 92 || c->lib[i] == '/') s0 = i + 1;
    for (i = 0; i < 39 && c->lib[s0 + i] && c->lib[s0 + i] != '.'; i++) nm[i] = c->lib[s0 + i];
    nm[i] = 0; if (i < 34) { nm[i] = '_'; nm[i + 1] = 'E'; nm[i + 2] = 'X'; nm[i + 3] = 'E'; nm[i + 4] = 0; }
    void *entry = ng_exe_load(hp, nm);
    if (!entry) { ng_log("program %s could not be loaded", hp); return; }
    ng_snprintf(ng_process_file, sizeof(ng_process_file), "%s", c->lib);
    ng_log("starting program %s as a thread of this one (entry %p)", c->lib, entry);
    { int id = ng_thread_create(entry, 0, nm); if (!id) { ng_log("no thread for the program"); return; } ng_process_tid = id; ng_thread_resume(id); }
}
static NgCmdLine g_exe_cmd;
static int e_Ls_StartApp(void *ls, NgCmdLine *c)
{
    int n = ng_strlen(c->lib); (void)ls;
    ng_log("RApaLsSession::StartApp(program '%s', document '%s')", c->lib, c->doc);
    if (n > 4 && (!ng_stricmp(c->lib + n - 4, ".nax") || !ng_stricmp(c->lib + n - 4, ".exe"))) { g_exe_cmd = *c; ng_post(exe_start, &g_exe_cmd, 50); return 0; }
    ng_snprintf(ng_next_app, sizeof(ng_next_app), "%s", c->lib);       // started when this application exits (see ng_run)
    return 0;
}
// GAMECOMMS@20 (N-Gage Bluetooth game comms): fills the local device name into a TDes16. Ashen indexes its first
// letter, an empty name is a panic. The device name an N-Gage had out of the box
static int e_GameComms_LocalName(void *t, void *des) { static const u16 nm[] = { 'N', '-', 'G', 'a', 'g', 'e' }; (void)t; u16 *o = (u16 *)d_ptr(des); int i, n = 6; if (n > d_max(des)) n = d_max(des); for (i = 0; i < n; i++) o[i] = nm[i]; d_setlen(des, n); return 0; }
// CEikonEnv::InfoWinL / AlertWin: no dialog here, the text goes to the log (games show their error there before exiting)
static void e_Eik_InfoWin(const void *a, const void *b) { char x[160], y[160]; x[0] = y[0] = 0; if (a) d_to_utf8(a, x, sizeof(x)); if (b) d_to_utf8(b, y, sizeof(y)); ng_log("info window: \"%s\" / \"%s\"", x, y); }
// font accessors of CEikonEnv that old games use (all map to the one default font) and RSharedDataClient (central repository stand-in)
static void *e_Eik_Font(void *env) { (void)env; return ng_font_default(); }
static u32 *e_Sd_ctor(u32 *t, void *obs) { (void)obs; t[0] = 0; return t; }
static int e_Sd_ok(void *t) { (void)t; return 0; }
static int e_Sd_GetInt(void *t, const void *key, int *val) { (void)t; (void)key; (void)val; return -1; }
const NgImp ng_imps_fw[] = {
    I("Static__7CCoeEnv", e_CoeEnv_Static), I("Static__7CCoeEnvG4TUid", e_CoeEnv_StaticUid), I("__10CCoeStaticG4TUidQ210CCoeStatic6TScope", e_CoeStatic_ctor), I("AllocReadResourceAsDes16LC__C7CCoeEnvi", e_CoeEnv_AllocReadResourceAsDes16LC),
    I("AllocReadResourceAsDes16L__C7CCoeEnvi", e_CoeEnv_AllocReadResourceAsDes16L), I("AllocReadResourceL__C7CCoeEnvi", e_CoeEnv_AllocReadResourceL),
    I("AllocReadResourceLC__C7CCoeEnvi", e_CoeEnv_AllocReadResourceLC), I("CreateResourceReaderLC__C7CCoeEnvR15TResourceReaderi", e_CoeEnv_CreateResourceReaderLC),
    I("ReadResource__C7CCoeEnvR6TDes16i", e_CoeEnv_ReadResource), I("ARENAFRAMEWORK@154", e_Arena_New), I("ReadDesC16ArrayResourceL__7CCoeEnvi", e_CoeEnv_ReadDesC16ArrayResourceL), I("ReadDesC8ArrayResourceL__7CCoeEnvi", e_CoeEnv_ReadDesC8ArrayResourceL), I("ReadResourceAsDes16__C7CCoeEnvR6TDes16i", e_CoeEnv_ReadResource),
    I("__11CCoeControl", ctl_ctor), I("_._11CCoeControl", ctl_dtor),
    I("__9CEikLabel", ctl_ctor), I("_._9CEikLabel", ctl_dtor), I("__9CEikEdwin", ctl_ctor), I("__9CEikEdwinRC10TGulBorder", ctl_ctor), I("_._9CEikEdwin", ctl_dtor), I("SetCharFormatLayer__9CEikEdwinP16CCharFormatLayer", ctl_nop), I("SetContainerWindowL__9CEikEdwinRC11CCoeControl", ctl_nop), I("SetOnlyASCIIChars__9CEikEdwini", ctl_nop), I("ConstructFromResourceL__9CEikEdwinR15TResourceReader", ctl_nop), I("__9CEikImage", ctl_ctor), I("_._9CEikImage", ctl_dtor),
    I("__19CEikBorderedControl", ctl_ctor), I("_._19CEikBorderedControl", ctl_dtor),
    I("OfferKeyEventL__11CCoeControlRC9TKeyEvent10TEventCode", ctl_OfferKeyEventL), I("MakeVisible__11CCoeControli", ctl_MakeVisible),
    I("SetDimmed__11CCoeControli", ctl_nop), I("SetContainerWindowL__11CCoeControlRC11CCoeControl", ctl_SetContainerWindowL),
    I("ConstructFromResourceL__11CCoeControlR15TResourceReader", ctl_nop), I("ActivateL__11CCoeControl", ctl_ActivateL),
    I("PrepareForFocusLossL__11CCoeControl", ctl_nop), I("PrepareForFocusGainL__11CCoeControl", ctl_nop), I("SetAdjacent__11CCoeControli", ctl_nop),
    I("SetNeighbor__11CCoeControlP11CCoeControl", ctl_nop), I("HasBorder__C11CCoeControl", ctl_zero), I("MinimumSize__11CCoeControl", ctl_MinimumSize),
    I("HandleResourceChange__11CCoeControli", ctl_nop), I("GetColorUseListL__C11CCoeControlRt9CArrayFix1Z12TCoeColorUse", ctl_nop),
    I("GetHelpContext__C11CCoeControlR15TCoeHelpContext", ctl_nop), I("InputCapabilities__C11CCoeControl", ctl_InputCapabilities),
    I("HandlePointerEventL__11CCoeControlRC13TPointerEvent", ctl_nop), I("HandlePointerBufferReadyL__11CCoeControl", ctl_nop),
    I("FocusChanged__11CCoeControl8TDrawNow", ctl_nop), I("SizeChanged__11CCoeControl", ctl_nop), I("PositionChanged__11CCoeControl", ctl_nop),
    I("CountComponentControls__C11CCoeControl", ctl_zero), I("ComponentControl__C11CCoeControli", ctl_zero), I("Draw__C11CCoeControlRC5TRect", ctl_nop),
    I("WriteInternalStateL__C11CCoeControlR12RWriteStream", ctl_nop), I("Reserved_2__11CCoeControl", ctl_nop),
    I("MopSupplyObject__11CCoeControlG8TTypeUid", e_Ctl_MopSupplyObject), I("MopNext__11CCoeControl", ctl_MopNext),
    I("CreateWindowL__11CCoeControl", e_Ctl_CreateWindowL), I("CreateWindowL__11CCoeControlPC11CCoeControl", e_Ctl_CreateWindowL),
    I("SetRect__11CCoeControlRC5TRect", e_Ctl_SetRect), I("SetExtent__11CCoeControlRC6TPointRC5TSize", e_Ctl_SetExtent),
    I("SetSize__11CCoeControlRC5TSize", e_Ctl_SetSize), I("SetPosition__11CCoeControlRC6TPoint", e_Ctl_SetPosition),
    I("SetExtentToWholeScreen__11CCoeControl", e_Ctl_SetExtentToWholeScreen),
    I("Rect__C11CCoeControl", e_Ctl_Rect), I("Size__C11CCoeControl", e_Ctl_Size), I("Position__C11CCoeControl", e_Ctl_Position),
    I("SystemGc__C11CCoeControl", e_Ctl_SystemGc), I("DrawableWindow__C11CCoeControl", e_Ctl_DrawableWindow), I("Window__C11CCoeControl", e_Ctl_DrawableWindow),
    I("DrawNow__C11CCoeControl", e_Ctl_DrawNow), I("DrawDeferred__C11CCoeControl", e_Ctl_DrawDeferred),
    I("ActivateGc__C11CCoeControl", e_Ctl_ActivateGc), I("DeactivateGc__C11CCoeControl", e_Ctl_DeactivateGc),
    I("IsVisible__C11CCoeControl", e_Ctl_IsVisible), I("IsFocused__C11CCoeControl", e_Ctl_IsFocused), I("SetFocus__11CCoeControli8TDrawNow", e_Ctl_SetFocus),
    I("SetMopParent__11CCoeControlP15MObjectProvider", e_Ctl_SetMopParent), I("SetObserver__11CCoeControlP19MCoeControlObserver", e_Ctl_SetObserver),
    I("OwnsWindow__C11CCoeControl", e_Ctl_OwnsWindow), I("IsActivated__C11CCoeControl", e_Ctl_IsActivated), I("SetBlank__11CCoeControl", e_Ctl_SetBlank),
    I("CloseWindow__11CCoeControl", e_Ctl_CloseWindow), I("HandleRedrawEvent__C11CCoeControlRC5TRect", e_Ctl_HandleRedrawEvent),
    I("AddToStackL__9CCoeAppUiP11CCoeControlii", e_AppUi_AddToStackL), I("AddToStackL__9CCoeAppUiRC8MCoeViewP11CCoeControlii", e_AppUi_AddToViewStackL), I("RemoveFromStack__9CCoeAppUiRC8MCoeViewP11CCoeControl", e_AppUi_RemoveFromViewStack),
    I("AddToViewStackL__9CCoeAppUiRC8MCoeViewP11CCoeControlii", e_AppUi_AddToViewStackL), I("RemoveFromViewStack__9CCoeAppUiRC8MCoeViewP11CCoeControl", e_AppUi_RemoveFromViewStack), I("RemoveFromStack__9CCoeAppUiP11CCoeControl", e_AppUi_RemoveFromStack),
    I("__9CEikAppUi", e_AppUi_ctor), I("_._9CAknAppUi", e_AppUi_dtor), I("_._9CEikAppUi", e_AppUi_dtor),
    I("BaseConstructL__9CAknAppUii", e_AppUi_BaseConstructL), I("BaseConstructL__9CEikAppUii", e_AppUi_BaseConstructL), I("ConstructL__9CEikAppUi", e_AppUi_ConstructL),
    I("Application__C9CEikAppUi", e_AppUi_Application), I("Document__C9CEikAppUi", e_AppUi_Document), I("Exit__9CEikAppUi", e_AppUi_Exit),
    I("ApplicationRect__C9CEikAppUi", e_AppUi_ApplicationRect), I("ClientRect__C9CEikAppUi", e_AppUi_ApplicationRect),
    I("MopSupplyObject__9CEikAppUiG8TTypeUid", e_AppUi_MopSupplyObject), I("MopNext__9CEikAppUi", e_AppUi_MopNext),
    I("HandleForegroundEventL__9CAknAppUii", e_AppUi_nop), I("HandleStatusPaneSizeChange__9CAknAppUi", e_AppUi_nop),
    I("HandleViewDeactivation__9CAknAppUiRC10TVwsViewIdT1", e_AppUi_nop), I("ProcessCommandL__9CAknAppUii", e_AppUi_ProcessCommandL),
    I("SetKeyBlockMode__9CAknAppUi16TAknKeyBlockMode", e_AppUi_nop), I("Cba__9CAknAppUi", e_AppUi_Cba),
    I("HandleMessageL__9CEikAppUiUlG4TUidRC6TDesC8", e_AppUi_zero), I("HandleSideBarMenuL__9CEikAppUiiRC6TPointiPC15CEikHotKeyTable", e_AppUi_nop),
    I("SetEmphasis__9CEikAppUiP11CCoeControli", e_AppUi_nop), I("HandleWsEventL__9CAknAppUiRC8TWsEventP11CCoeControl", e_AppUi_nop),
    I("PrepareToExit__9CAknAppUi", e_AppUi_nop), I("HandleKeyEventL__9CCoeAppUiRC9TKeyEvent10TEventCode", e_AppUi_zero),
    I("HandleSystemEventL__9CAknAppUiRC8TWsEvent", e_AppUi_nop), I("HandleCommandL__9CEikAppUii", e_AppUi_nop),
    I("ProcessCommandParametersL__9CEikAppUi11TApaCommandRt4TBuf1i256RC6TDesC8", e_AppUi_zero),
    I("HandleError__9CAknAppUiiRC14SExtendedErrorR6TDes16T3", e_AppUi_zero), I("InputCapabilities__C9CCoeAppUi", e_AppUi_InputCapabilities),
    I("DoSetCommandL__24CEikButtonGroupContaineriiPC7TDesC16PC10CFbsBitmapT4Q224CEikButtonGroupContainer10TCommandOp", e_Cba_nop),
    I("RemoveCommandFromStack__24CEikButtonGroupContainerii", e_Cba_nop),
    I("__12CEikDocumentR15CEikApplication", e_Doc_ctor), I("_._12CEikDocument", e_Doc_dtor),
    I("__12CAknDocumentR15CEikApplication", e_Doc_ctor), I("_._12CAknDocument", e_Doc_dtor),
    I("__15CEikApplication", e_App_ctor), I("_._15CEikApplication", e_App_dtor),
    I("AppFullName__C15CApaApplication", e_App_AppFullName), I("DllName__C15CApaApplication", e_App_DllName), I("ResourceFileName__C15CEikApplication", e_App_ResourceFileName),
    I("BitmapStoreName__C15CEikApplication", e_App_BitmapStoreName), I("PreDocConstructL__15CAknApplication", e_App_nop),
    I("KeySounds__9CAknAppUi", e_KeySounds), I("PushContextL__18CAknKeySoundSystemi", e_obj_nop), I("PopContext__18CAknKeySoundSystem", e_obj_nop),
    I("BringToForeground__18CAknKeySoundSystem", e_obj_nop), I("NewL__8CErrorUI", e_ErrorUI_NewL), I("NewLC__8CErrorUI", e_ErrorUI_NewL),
    I("IsForeground__C9CEikAppUi", e_obj_one),
    I("RegisterViewL__9CCoeAppUiR8MCoeView", e_AppUi_RegisterViewL), I("DeregisterView__9CCoeAppUiRC8MCoeView", e_obj_nop),
    I("SetDefaultViewL__9CCoeAppUiRC8MCoeView", e_obj_nop), I("ActivateViewL__9CCoeAppUiRC10TVwsViewId", e_AppUi_ActivateViewL),
    I("SetPointerCapture__11CCoeControli", e_obj_nop), I("EnableDragEvents__11CCoeControl", e_obj_nop),
    I("AppUiFactory__C9CEikonEnv", e_udummy), I("GAMECOMMS@20", e_GameComms_LocalName), I("InfoWinL__9CEikonEnvRC7TDesC16T1", e_Eik_InfoWin), I("StatusPane__C16MEikAppUiFactory", e_udummy), I("MenuBar__C16MEikAppUiFactory", e_udummy),
    I("__8CAknView", e_View_ctor), I("_._8CAknView", view_dtor), I("BaseConstructL__8CAknViewi", view_nop), I("BaseConstructL__13CAknViewAppUii", e_AppUi_BaseConstructL),
    I("AddViewL__13CAknViewAppUiP8CAknView", e_ViewAppUi_AddViewL), I("ActivateLocalViewL__13CAknViewAppUiG4TUid", e_ViewAppUi_ActivateLocalViewL),
    I("AppUi__C8CAknView", e_View_AppUi), I("ClientRect__C8CAknView", e_View_ClientRect), I("MopSupplyObject__8CAknViewG8TTypeUid", e_View_MopSupplyObject),
    I("MopNext__8CAknView", view_zero), I("HandleStatusPaneSizeChange__8CAknView", view_nop), I("MenuBar__C8CAknView", view_zero),
    I("AknViewActivatedL__8CAknViewRC10TVwsViewIdG4TUidRC6TDesC8", view_nop), I("HandleForegroundEventL__8CAknViewi", view_nop),
    I("ProcessCommandL__8CAknViewi", e_View_ProcessCommandL), I("SetEmphasis__8CAknViewP11CCoeControli", view_nop),
    I("StatusPane__9CAknAppUi", e_StatusPane), I("StatusPane__C8CAknView", e_StatusPane), I("ControlL__C18CEikStatusPaneBaseG4TUid", e_StatusPane_ControlL),
    I("HandleForegroundEventL__13CAknViewAppUii", e_AppUi_nop), I("HandleStatusPaneSizeChange__13CAknViewAppUi", e_AppUi_nop),
    I("ProcessCommandL__13CAknViewAppUii", e_AppUi_ProcessCommandL), I("StopDisplayingMenuBar__13CAknViewAppUi", e_AppUi_nop), I("_._13CAknViewAppUi", e_AppUi_dtor),
    I("ViewId__C8CAknView", view_zero), I("ViewDeactivated__8CAknView", view_nop), I("ViewScreenDeviceChangedL__8CAknView", view_nop),
    I("ViewActivatedL__8CAknViewRC10TVwsViewIdG4TUidRC6TDesC8", view_nop), I("Reserved_MtsmPosition__8CAknView", view_zero), I("Reserved_MtsmObject__8CAknView", view_zero),
    I("NewL__15CApaCommandLineRC7TDesC16", e_ApaCmd_NewL), I("NewL__15CApaCommandLine", e_ApaCmd_NewL), I("TailEnd__C15CApaCommandLine", e_ApaCmd_empty),
    I("DocumentName__C15CApaCommandLine", e_ApaCmd_empty), I("LibraryName__C15CApaCommandLine", e_ApaCmd_empty),
    I("WindowGroupList__10RWsSessioniPt13CArrayFixFlat1Zi", e_Ws_WindowGroupList), I("NewLC__19CApaWindowGroupNameRC10RWsSession", e_WgName_NewLC),
    I("NewL__19CApaWindowGroupNameRC10RWsSession", e_ApaCmd_NewL), I("__8TApaTaskR10RWsSession", e_Task_ctor),
    I("NewL__21CCommandLineArguments", e_Cmd_NewL), I("NewLC__21CCommandLineArguments", e_Cmd_NewLC), I("Count__C21CCommandLineArguments", e_Cmd_Count),
    I("Arg__C21CCommandLineArgumentsi", e_Cmd_Arg), I("NumWindowGroups__C10RWsSessioni", e_Ws_NumWindowGroups), I("NumWindowGroups__C10RWsSession", e_Ws_NumWindowGroups),
    I("SetBufferSizeL__10RWsSessioni", e_obj_nop), I("SetPriority__C8RProcess16TProcessPriority", e_obj_nop), I("SetProtected__C8RProcessi", e_obj_nop), I("NewLC__15CApaCommandLine", e_CmdLine_NewLC), I("SetLibraryNameL__15CApaCommandLineRC7TDesC16", e_CmdLine_SetLibraryNameL),
    I("SetDocumentNameL__15CApaCommandLineRC7TDesC16", e_CmdLine_SetDocumentNameL), I("SetCommandL__15CApaCommandLine11TApaCommand", e_CmdLine_SetCommandL),
    I("__13RApaLsSession", e_Ws_ctor2), I("Connect__13RApaLsSession", e_Ws_Connect), I("StartApp__13RApaLsSessionRC15CApaCommandLine", e_Ls_StartApp), I("__9TFontSpecRC7TDesC16i", e_FontSpec_ctor), I("CreateScreenFontL__7CCoeEnvRC9TFontSpec", e_Env_CreateScreenFontL),
    I("SetTextL__13CAknTitlePaneRC7TDesC16", e_TitlePane_SetTextL), I("__12RWindowGroup", e_Ws_ctor2), I("__10RWsSession", e_Ws_ctor2), I("Connect__10RWsSession", e_Ws_Connect),
    I("Identifier__C12RWindowGroup", e_WinGroup_Identifier), I("OpenGlobal__6RChunkRC7TDesC16i10TOwnerType", e_RChunk_OpenGlobal), I("GetStatus__C6RPhoneRQ26RPhone7TStatus", e_Tel_GetPhoneStatus), I("EnumerateCall__C5RLineRi", e_Tel_EnumerateCall),
    I("GAMECOMMS@26", e_GameComms_ListNewL),
    I("__12TApaTaskListR10RWsSession", e_TaskList_ctor), I("FindApp__12TApaTaskListG4TUid", e_TaskList_FindApp), I("Exists__C8TApaTask", e_Task_Exists),
    I("ThreadId__C8TApaTask", e_Task_ThreadId), I("BringToForeground__8TApaTask", e_obj_nop), I("SendToBackground__8TApaTask", e_obj_nop),
    I("__12RSystemAgent", e_SysAgent_ctor), I("Connect__16RSystemAgentBase", e_obj_zero), I("Close__16RSystemAgentBase", e_obj_nop),
    I("GetState__12RSystemAgentG4TUid", e_SysAgent_GetState), I("__14TSysAgentEvent", e_SysAgentEvent_ctor),
    I("SetRequestStatus__14TSysAgentEventR14TRequestStatus", e_SysAgentEvent_SetRequestStatus), I("SetUid__14TSysAgentEventG4TUid", e_SysAgentEvent_SetUid),
    I("State__14TSysAgentEvent", e_SysAgentEvent_State), I("NotifyOnEvent__12RSystemAgentR14TSysAgentEvent", e_SysAgent_NotifyOnEvent),
    I("NotifyEventCancel__12RSystemAgent", e_SysAgent_NotifyEventCancel),
    I("__19CAknInformationNote", e_Note_ctor), I("__17CAknErrorNote", e_Note_ctor), I("__19CAknWarningNote", e_Note_ctor), I("__24CAknConfirmationNote", e_Note_ctor),
    I("__19CAknInformationNotei", e_Note_ctor), I("ExecuteLD__22CAknResourceNoteDialogRC7TDesC16", e_Note_ExecuteLD),
    { 0, 0, 0 }
};
const NgImp ng_imps_misc[] = {
    I("Get__3HALQ27HALData10TAttributeRi", e_HAL_Get),
    I("__10RTelServer", e_SysAgent_ctor), I("__6RPhone", e_Tel_ctor), I("__14RBasicGsmPhone", e_Tel_ctor), I("GetGsmPhoneId__C14RBasicGsmPhoneRQ216MBasicGsmPhoneId3TId", e_Gsm_GetPhoneId), I("__5RLine", e_Tel_ctor), I("__5RCall", e_Tel_ctor),
    I("Connect__10RTelServeri", e_Tel_ok), I("LoadPhoneModule__C10RTelServerRC7TDesC16", e_Tel_ok), I("UnloadPhoneModule__C10RTelServerRC7TDesC16", e_Tel_ok),
    I("EnumeratePhones__C10RTelServerRi", e_Tel_EnumeratePhones), I("EnumerateLines__C6RPhoneRi", e_Tel_EnumeratePhones), I("GetPhoneInfo__C10RTelServeriRQ210RTelServer10TPhoneInfo", e_Tel_GetPhoneInfo),
    I("Open__6RPhoneR10RTelServerRC7TDesC16", e_Tel_ok), I("GetLineInfo__C6RPhoneiRQ26RPhone9TLineInfo", e_Tel_GetLineInfo),
    I("Open__5RLineR6RPhoneRC7TDesC16", e_Tel_ok), I("GetStatus__C5RLineRQ25RCall7TStatus", e_Tel_GetStatus),
    I("NotifyStatusChange__5RLineR14TRequestStatusRQ25RCall7TStatus", e_Tel_NotifyStatusChange), I("NotifyStatusChangeCancel__C5RLine", e_Tel_NotifyStatusChangeCancel),
    I("Close__5RLine", e_Tel_nop), I("Close__6RPhone", e_Tel_nop),
    I("NewL__21CMdaAudioOutputStreamR29MMdaAudioOutputStreamCallbackP10CMdaServer", e_Audio_NewL), I("MEDIACLIENTAUDIO@4", e_Player_NewDesL), I("MEDIACLIENTAUDIOSTREAM@2", e_Audio_NewL), I("VIBRACTRL@1", vib_start), I("VIBRACTRL@2", e_Vibra_NewL), I("VIBRACTRL@3", e_Vibra_NewL), I("VIBRACTRL@4", e_Vibra_NewLC), I("VIBRACTRL@5", vib_start2), I("VIBRACTRL@6", vib_stop), I("VIBRACTRL@7", vib_settings),   /* N-Gage firmware: NewL(callback, priority, preference) */
    I("DenseFont__C9CEikonEnv", e_Eik_Font), I("LegendFont__C9CEikonEnv", e_Eik_Font), I("AnnotationFont__C9CEikonEnv", e_Eik_Font), I("TitleFont__C9CEikonEnv", e_Eik_Font), I("SymbolFont__C9CEikonEnv", e_Eik_Font),
    I("__17RSharedDataClientP24MSharedDataNotifyHandler", e_Sd_ctor), I("Connect__17RSharedDataClienti", e_Sd_ok), I("Assign__C17RSharedDataClientG4TUid", e_Sd_ok),
    I("AssignToTemporaryFile__C17RSharedDataClientG4TUid", e_Sd_ok), I("NotifyChange__17RSharedDataClientG4TUidPC7TDesC16", e_Sd_ok), I("Close__17RSharedDataClient", e_Sd_ok),
    I("GetInt__C17RSharedDataClientRC7TDesC16Ri", e_Sd_GetInt),
    { 0, 0, 0 }
};
