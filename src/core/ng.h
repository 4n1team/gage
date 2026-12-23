// N-Gage compatibility layer core - shared declarations. Portable C (ARM32 only), no OS dependencies:
// everything the core needs from the platform goes through the host_* functions below.
// Engine API 0.x (ng_run and everything here): unstable, may change between releases without notice.
#ifndef NG_H
#define NG_H
#ifdef __cplusplus
extern "C" {
#endif
#include "ng_host.h"
// ---------------------------------------------------------------- internals
#define KErrNone 0
#define KErrNotFound (-1)
#define KErrGeneral (-2)
#define KErrCancel (-3)
#define KErrNoMemory (-4)
#define KErrNotSupported (-5)
#define KErrArgument (-6)
#define KErrAlreadyExists (-11)
#define KErrPathNotFound (-12)
#define KErrEof (-25)
#define KErrDiskFull (-26)
#define KRequestPending ((int)0x80000001)

typedef struct { int x, y; } TPoint;
typedef struct { int w, h; } TSize;
typedef struct { int x0, y0, x1, y1; } TRect;

void  ng_log(const char *fmt, ...);
void  ng_fatal(const char *fmt, ...);
void *ng_alloc(u32 n);
void *ng_allocz(u32 n);
void *ng_heap_base(void);
u32 ng_msize(const void *p);                  // size asked for at ng_alloc, 0 if p is not ours
void  ng_free(void *p);
int   ng_vsnprintf(char *out, int size, const char *fmt, __builtin_va_list ap);
int   ng_snprintf(char *out, int size, const char *fmt, ...);
void *ng_memcpy(void *d, const void *s, u32 n);
void *ng_memmove(void *d, const void *s, u32 n);
void *ng_memset(void *d, int c, u32 n);
int   ng_strlen(const char *s);
int   ng_strcmp(const char *a, const char *b);
int   ng_stricmp(const char *a, const char *b);

// descriptors
int   d_len(const void *d);
int   d_type(const void *d);
int   d_max(const void *d);
void *d_ptr(const void *d);
void  d_setlen(void *d, int n);
void  d_to_utf8(const void *d16, char *out, int outsize);
void  d8_to_cstr(const void *d8, char *out, int outsize);

// old-ABI objects
#define VT(o) (*(void ***)(o))
#define VFN(o, slot) (VT(o)[2 + (slot)])
typedef u32 (*NgF)(u32, u32, u32, u32);
u32   ng_vcall(void *obj, int slot, u32 a1, u32 a2, u32 a3);
int   ng_vcall_trap(u32 *ret, void *obj, int slot, u32 a1, u32 a2, u32 a3);   // returns leave code
int   ng_call_trap(u32 *ret, void *fn, u32 a0, u32 a1, u32 a2, u32 a3);
void  ng_leave(int code) __attribute__((noreturn));
void *ng_new_cbase(u32 size);
void  ng_exit_all(void) __attribute__((noreturn));
void  ng_wait_request(int *status);
void *ng_screen_device(void);
void *ng_font_default(void);

// trap (asm)
int   ng_Trap(void *trap, int *result) __attribute__((returns_twice));
void  ng_trap_resume(void *state) __attribute__((noreturn));
void  ng_UnTrap(void);
extern void ng_gate_common(void);

// scheduler
typedef void (*NgTimerFn)(void *arg);
int   ng_post(NgTimerFn fn, void *arg, u32 delay_ms);   // returns id
void  ng_unpost(int id);
void  ng_unpost_arg(void *arg);
void  ng_sched_loop(void);
void  ng_sched_stop(void);
void  ng_complete(int *status, int code);

// path mapping
void  ng_map_path(const void *d16, char *out, int outsize);
extern char ng_gamedir[256];
extern char ng_appname[64];

// import registration
typedef struct { const char *name; void *fn; int flags; } NgImp;   // flags 1 = bind directly (no gate)
extern const NgImp ng_imps_euser[], ng_imps_fs[], ng_imps_fw[], ng_imps_gfx[], ng_imps_misc[], ng_imps_math[], ng_imps_zlib[], ng_imps_ws[];
int ng_ws_active(void); void ng_ws_key(int scan, int down); void ng_ws_reset(void); void ng_active_clear(void); extern int ng_signals;
void *ng_exec_alloc(u32 size);
void *ng_exe_load(const char *hostpath, const char *name);
void ng_request_completed(int *status); void ng_await_reset(void);
extern char ng_next_app[200]; extern int ng_chained; void ng_ws_focus(int on);
extern int ng_cur_thread; extern u32 ng_activity; int ng_thread_find(const char *name);
int  ng_thread_yield(void); void ng_thread_poll(void); void ng_sleep_ms(u32 ms); void ng_thread_signal(int id); int ng_thread_count(void);
int  ng_thread_create(void *fn, void *arg, const char *name); void ng_thread_resume(int id);
void ng_thread_set_arg(int id, void *arg); void ng_thread_suspend(int id);
void ng_thread_kill(int id, int reason); void ng_thread_set_reason(int r); int ng_thread_state(int id); int ng_thread_reason(int id);
void ng_thread_logon(int id, int *status); void ng_threads_reset(void);
extern char ng_process_file[200]; extern int ng_process_tid;   // thread of the started program, 0 once it has ended
void *ng_sys_import(const char *dll, u32 ord);
int   ng_is_system_dll(const char *name);
extern u32 ng_cur_import;
const char *ng_import_name(u32 idx);

// graphics shared with framework
typedef struct { u16 hdr[16]; u16 pix[176 * 208]; } NgScreen;
extern NgScreen ng_scr;
#define ng_screen (ng_scr.pix)
void  ng_gfx_direct_tick(void);
void *ng_lib_load(const char *hostpath, const char *dllname);
const char *ng_lib_name(void *lib);
const u32 *ng_lib_uids(void *lib);
void *ng_lib_lookup(void *lib, int ordinal);
void *ng_window_gc(void);
void  ng_present(void);
extern int ng_speed_original;                    // host sets it before ng_run: 0 smooth (default), 1 original
int ng_speed_has_modes(const char *appname);   // 1: this game has both modes (app file name without extension)
void  ng_gfx_init(void);

// framework
void  ng_fw_boot(void *newApplicationFn);
void  ng_fw_key(int scan, int down);
void *ng_fw_fs(void);

#ifdef __cplusplus
}
#endif
#endif
