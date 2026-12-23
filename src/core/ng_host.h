// N-Gage layer core - the interface between the core and its host (included by C and C++).
// Host API 0.x: unstable, may change between releases without notice; a host must be built from the same core version.
#define NG_HOST_API_VERSION 0
#ifndef NG_HOST_H
#define NG_HOST_H
#ifdef __cplusplus
extern "C" {
#endif
typedef unsigned int u32; typedef int s32; typedef unsigned short u16; typedef short s16;
typedef unsigned char u8; typedef signed char s8; typedef unsigned long long u64; typedef long long s64;

// ---------------------------------------------------------------- host interface
void  host_log(const char *s);
void *host_alloc(u32 n);
void  host_free(void *p);
void *host_code_alloc(u32 size);
void *host_low_alloc(u32 size);                // memory below 16 MB (some games keep 24-bit pointers), 0 if there is none
void  host_code_flush(void *p, u32 size);
int   host_fopen(const char *path, int mode);      // 0 read, 1 create/truncate rw, 2 open existing rw; <0 = error
int   host_fread(int fd, void *buf, int n);
int   host_fwrite(int fd, const void *buf, int n);
int   host_fseek(int fd, int off, int whence);     // returns new position
int   host_fsize(int fd);
void  host_fclose(int fd);
int   host_fflush(int fd);                      // push buffered data to the card; 0 or <0
int   host_ftrunc(int fd, int size);            // set file length; 0 or <0
int   host_rename(const char *from, const char *to);   // 0, -1 source missing, -11 target exists, other <0 = error
int   host_delete(const char *path);
int   host_mkdir(const char *path);
int   host_rmdir(const char *path);
int   host_listdir(const char *dir, char *out, int outsize);   // "name\tsize\tisdir\n" per entry, returns count or <0
u32   host_time_ms(void);                          // monotonic milliseconds
void  host_wall(u32 *lo, u32 *hi);                 // local wall clock, microseconds since 1970
void  host_wait_ms(u32 ms);                        // sleep (may return early when an input event arrives)
int   host_poll_key(int *scan, int *down);         // 1 = event returned
void  host_present(const u16 *fb, int w, int h);   // 12-bit 0x0RGB pixels
int   host_decode_image(const char *path, int *w, int *h, u32 **rgba);   // rgba allocated with host_alloc, 0xAABBGGRR
int   host_quit(void);                             // 1 = stop requested
void  host_audio(int op, const void *data, int a, int b);   // 0 open(rate=a,ch=b) 1 write(data,len=a) 2 stop 3 volume(a)

// ---------------------------------------------------------------- core API (called by the host)
int   ng_run(const char *gamedir, const char *appfile, const char *namesdb);   // blocks until the game exits
extern volatile int ng_state;                     // 0 idle 1 loading 2 running 3 exited 4 fatal
extern volatile u32 ng_frames;
extern u32 ng_unimpl_hits;

void  ng_dump_trace(void);
void  ng_unimpl_report(void);
#ifdef __cplusplus
}
#endif
#endif
