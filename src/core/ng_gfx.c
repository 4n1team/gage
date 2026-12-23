// FBSCLI / BITGDI / WS32 graphics as old-ABI objects: CFbsBitmap, CFbsBitmapDevice, CFbsBitGc / CWindowGc, CFont,
// CMdaImageFileToBitmapUtility (image decoding through the host).
#include "ng.h"
#include "ng_font.h"
void ng_cleanup_push(int kind, void *ptr, void *fn);
u32 ng_code_off(u32 addr);

NgScreen ng_scr;
int ng_ws_active(void);
static int g_direct = 0;      // a game draws straight into the frame buffer: present on a timer
static u32 g_direct_last = 0;
static int g_dirty = 0;

typedef struct { int w, h, mode, stride; u8 *data; int owned; } NgBmp;
typedef struct { void **vt; void *iFbs; NgBmp *b; void *rom; int handle; int server; } CFbsBitmapOld;      // 24 bytes like the original

static NgBmp g_screen_bmp;

static int bpp_of(int mode)
{
    switch (mode) { case 1: return 1; case 2: return 2; case 3: return 4; case 4: return 8; case 5: return 4; case 6: return 8;
                    case 7: return 16; case 8: return 24; case 9: return 32; case 10: return 16; }
    return 16;
}
static u32 getrgb(const NgBmp *b, int x, int y)       // -> 0x00RRGGBB
{
    const u8 *row = b->data + y * b->stride;
    switch (b->mode) {
    case 10: { u32 v = ((const u16 *)row)[x]; return (((v >> 8) & 15) * 17) << 16 | (((v >> 4) & 15) * 17) << 8 | ((v & 15) * 17); }
    case 7:  { u32 v = ((const u16 *)row)[x]; u32 r = (v >> 11) & 31, g = (v >> 5) & 63, bl = v & 31; return ((r << 3 | r >> 2) << 16) | ((g << 2 | g >> 4) << 8) | (bl << 3 | bl >> 2); }
    case 8:  { const u8 *p = row + 3 * x; return ((u32)p[2] << 16) | ((u32)p[1] << 8) | p[0]; }
    case 9:  { return ((const u32 *)row)[x] & 0xffffff; }
    case 4:  { u32 v = row[x]; return v << 16 | v << 8 | v; }
    case 6:  { u32 v = row[x]; u32 r = (v >> 5) * 36, g = ((v >> 2) & 7) * 36, bl = (v & 3) * 85; return r << 16 | g << 8 | bl; }
    case 1:  { return (row[x >> 3] >> (x & 7)) & 1 ? 0xffffff : 0; }
    case 2:  { u32 v = (row[x >> 2] >> ((x & 3) * 2)) & 3; v *= 85; return v << 16 | v << 8 | v; }
    case 3: case 5: { u32 v = (row[x >> 1] >> ((x & 1) * 4)) & 15; v *= 17; return v << 16 | v << 8 | v; }
    }
    return 0;
}
static void putrgb(NgBmp *b, int x, int y, u32 c)
{
    u8 *row = b->data + y * b->stride; u32 r = (c >> 16) & 255, g = (c >> 8) & 255, bl = c & 255;
    switch (b->mode) {
    case 10: ((u16 *)row)[x] = (u16)(((r >> 4) << 8) | ((g >> 4) << 4) | (bl >> 4)); break;
    case 7:  ((u16 *)row)[x] = (u16)(((r >> 3) << 11) | ((g >> 2) << 5) | (bl >> 3)); break;
    case 8:  { u8 *p = row + 3 * x; p[0] = (u8)bl; p[1] = (u8)g; p[2] = (u8)r; break; }
    case 9:  ((u32 *)row)[x] = c & 0xffffff; break;
    case 4:  row[x] = (u8)((r * 77 + g * 151 + bl * 28) >> 8); break;
    case 6:  row[x] = (u8)(((r / 36 > 7 ? 7 : r / 36) << 5) | ((g / 36 > 7 ? 7 : g / 36) << 2) | (bl / 85)); break;
    case 1:  { u32 v = (r * 77 + g * 151 + bl * 28) >> 15; if (v) row[x >> 3] |= (u8)(1 << (x & 7)); else row[x >> 3] &= (u8)~(1 << (x & 7)); break; }
    case 2:  { u32 v = (r * 77 + g * 151 + bl * 28) >> 14; int sh = (x & 3) * 2; row[x >> 2] = (u8)((row[x >> 2] & ~(3 << sh)) | (v << sh)); break; }
    case 3: case 5: { u32 v = (r * 77 + g * 151 + bl * 28) >> 12; int sh = (x & 1) * 4; row[x >> 1] = (u8)((row[x >> 1] & ~(15 << sh)) | (v << sh)); break; }
    }
}
static u32 trgb(const u32 *t) { u32 v = *t; return ((v & 255) << 16) | (v & 0xff00) | ((v >> 16) & 255); }      // TRgb 0x00BBGGRR -> 0x00RRGGBB

static NgBmp *bmp_new(int w, int h, int mode)
{
    NgBmp *b = (NgBmp *)ng_allocz(sizeof(NgBmp));
    if (!b) return 0;
    b->w = w; b->h = h; b->mode = mode; b->stride = ((w * bpp_of(mode) + 31) / 32) * 4;
    if ((u32)w > 4096 || (u32)h > 4096) ng_log("bitmap of odd size requested: %d x %d mode %d", w, h, mode);      // diagnostics (Virtua Cop on the 808)
    b->data = (u8 *)ng_alloc((u32)(b->stride * (h > 0 ? h : 1)) + 4 * (u32)b->stride + 64);      // slack: some old code writes a little past the last row
    if (!b->data) { ng_free(b); return 0; }
    ng_memset(b->data, 0xff, (u32)(b->stride * h));
    b->owned = 1;
    return b;
}
static void bmp_free(NgBmp *b) { if (b) { if (b->owned) ng_free(b->data); ng_free(b); } }

// ---------------------------------------------------------------- generic "virtual slot not implemented" stubs
static u32 vstub_hit(void *obj, int slot)
{
    static u32 seen[4];
    if (slot < 128 && !(seen[slot >> 5] & (1u << (slot & 31)))) {
        seen[slot >> 5] |= 1u << (slot & 31);
        ng_log("UNIMPL virtual slot %d of shim object %p (vt %p)", slot, obj, obj ? *(void **)obj : 0);
    }
    ng_unimpl_hits++;
    return 0;
}
#define VS(n) static u32 vs##n(void *o) { return vstub_hit(o, n); }
VS(0) VS(1) VS(2) VS(3) VS(4) VS(5) VS(6) VS(7) VS(8) VS(9) VS(10) VS(11) VS(12) VS(13) VS(14) VS(15) VS(16) VS(17) VS(18) VS(19)
VS(20) VS(21) VS(22) VS(23) VS(24) VS(25) VS(26) VS(27) VS(28) VS(29) VS(30) VS(31) VS(32) VS(33) VS(34) VS(35) VS(36) VS(37) VS(38) VS(39)
VS(40) VS(41) VS(42) VS(43) VS(44) VS(45) VS(46) VS(47) VS(48) VS(49) VS(50) VS(51) VS(52) VS(53) VS(54) VS(55) VS(56) VS(57) VS(58) VS(59)
VS(60) VS(61) VS(62) VS(63) VS(64) VS(65) VS(66) VS(67) VS(68) VS(69)
void *ng_vstubs[70] = { vs0, vs1, vs2, vs3, vs4, vs5, vs6, vs7, vs8, vs9, vs10, vs11, vs12, vs13, vs14, vs15, vs16, vs17, vs18, vs19,
    vs20, vs21, vs22, vs23, vs24, vs25, vs26, vs27, vs28, vs29, vs30, vs31, vs32, vs33, vs34, vs35, vs36, vs37, vs38, vs39,
    vs40, vs41, vs42, vs43, vs44, vs45, vs46, vs47, vs48, vs49, vs50, vs51, vs52, vs53, vs54, vs55, vs56, vs57, vs58, vs59,
    vs60, vs61, vs62, vs63, vs64, vs65, vs66, vs67, vs68, vs69 };

// ---------------------------------------------------------------- CFbsBitmap
static void *bmp_dtor(CFbsBitmapOld *t, int flags) { bmp_free(t->b); t->b = 0; if (flags & 1) ng_free(t); return t; }
static void *vt_CFbsBitmap[] = { 0, 0, bmp_dtor };
static void *e_Bmp_ctor(CFbsBitmapOld *t) { t->vt = vt_CFbsBitmap; t->iFbs = 0; t->b = 0; t->rom = 0; t->handle = 0; t->server = 0; return t; }
static void e_Bmp_Reset(CFbsBitmapOld *t) { bmp_free(t->b); t->b = 0; t->handle = 0; }
static int e_Bmp_Create(CFbsBitmapOld *t, const TSize *s, int mode)
{
    bmp_free(t->b);
    t->b = bmp_new(s->w, s->h, mode);
    if (!t->b) return KErrNoMemory;
    t->handle = (int)t->b;
    return 0;
}
static u32 *e_Bmp_DataAddress(const CFbsBitmapOld *t) { return t->b ? (u32 *)t->b->data : 0; }
static int e_Bmp_DisplayMode(const CFbsBitmapOld *t) { return t->b ? t->b->mode : 0; }
static void e_Bmp_SizeInPixels(TSize *ret, const CFbsBitmapOld *t) { ret->w = t->b ? t->b->w : 0; ret->h = t->b ? t->b->h : 0; }
static void e_Bmp_GetPixel(const CFbsBitmapOld *t, u32 *rgb, const TPoint *p)
{
    u32 c = 0;
    if (t->b && p->x >= 0 && p->y >= 0 && p->x < t->b->w && p->y < t->b->h) c = getrgb(t->b, p->x, p->y);
    *rgb = ((c & 255) << 16) | (c & 0xff00) | ((c >> 16) & 255);
}
static int e_Bmp_Handle(const CFbsBitmapOld *t) { return t->handle; }
static int e_Bmp_Duplicate(CFbsBitmapOld *t, int handle)
{
    NgBmp *src = (NgBmp *)handle;
    if (!src) return KErrArgument;
    bmp_free(t->b);
    t->b = (NgBmp *)ng_allocz(sizeof(NgBmp));
    *t->b = *src; t->b->owned = 0; t->handle = handle;
    return 0;
}
static int e_Bmp_ScanLineLength(int len, int mode) { return ((len * bpp_of(mode) + 31) / 32) * 4; }
static void e_Bmp_LockHeap(const CFbsBitmapOld *t, int a) { (void)t; (void)a; }
static int e_Bmp_Resize(CFbsBitmapOld *t, const TSize *s)
{
    if (!t->b) return KErrGeneral;
    NgBmp *n = bmp_new(s->w, s->h, t->b->mode); int y;
    if (!n) return KErrNoMemory;
    for (y = 0; y < s->h && y < t->b->h; y++) ng_memcpy(n->data + y * n->stride, t->b->data + y * t->b->stride, (u32)(n->stride < t->b->stride ? n->stride : t->b->stride));
    bmp_free(t->b); t->b = n; t->handle = (int)n;
    return 0;
}
// MBM (multi-bitmap file) loader: uncompressed, byte RLE, 12/16/24-bit RLE
static u32 le32(const u8 *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24); }
static int mbm_decode(NgBmp *b, const u8 *src, int srclen, int comp)
{
    u8 *dst = b->data; int total = b->stride * b->h, o = 0, i = 0;
    if (comp == 0) { ng_memcpy(dst, src, (u32)(srclen < total ? srclen : total)); return 0; }
    if (comp == 1) {
        while (i < srclen && o < total) {
            int n = (s8)src[i++];
            if (n >= 0) { u8 v = src[i++]; n++; while (n-- && o < total) dst[o++] = v; }
            else { n = -n; while (n-- && o < total && i < srclen) dst[o++] = src[i++]; }
        }
        return 0;
    }
    if (comp == 2) {
        while (i + 1 < srclen && o + 1 < total) {
            u32 v = (u32)(src[i] | (src[i + 1] << 8)); i += 2;
            int n = (int)(v >> 12) + 1; v &= 0xfff;
            while (n-- && o + 1 < total) { dst[o++] = (u8)v; dst[o++] = (u8)(v >> 8); }
        }
        return 0;
    }
    if (comp == 3 || comp == 4) {
        int unit = comp == 3 ? 2 : 3, k;
        while (i < srclen && o < total) {
            int n = (s8)src[i++];
            if (n >= 0) { n++; while (n-- && o + unit <= total) { for (k = 0; k < unit; k++) dst[o++] = src[i + k]; } i += unit; }
            else { n = -n * unit; while (n-- && o < total && i < srclen) dst[o++] = src[i++]; }
        }
        return 0;
    }
    return KErrNotSupported;
}
static int e_Bmp_Load(CFbsBitmapOld *t, const void *file, int id, int share)
{
    char p[400]; u8 hdr[20], bh[40]; (void)share;
    ng_map_path(file, p, sizeof(p));
    int fd = host_fopen(p, 0);
    if (fd < 0) { ng_log("CFbsBitmap::Load: cannot open %s (asked for %S)", p, file); return KErrNotFound; }
    int r = KErrGeneral;
    if (host_fread(fd, hdr, 20) == 20 && le32(hdr) == 0x10000037 && le32(hdr + 4) == 0x10000042) {
        u32 trailer = le32(hdr + 16), count = 0; u8 w4[4];
        host_fseek(fd, (int)trailer, 0);
        host_fread(fd, w4, 4); count = le32(w4);
        if ((u32)id < count) {
            host_fseek(fd, (int)(trailer + 4 + 4 * (u32)id), 0);
            host_fread(fd, w4, 4);
            u32 off = le32(w4);
            host_fseek(fd, (int)off, 0);
            if (host_fread(fd, bh, 40) == 40) {
                u32 bsize = le32(bh), ssize = le32(bh + 4); int w = (int)le32(bh + 8), h = (int)le32(bh + 12);
                int bpp = (int)le32(bh + 24), color = (int)le32(bh + 28), comp = (int)le32(bh + 36), mode = 0;
                switch (bpp) { case 1: mode = 1; break; case 2: mode = 2; break; case 4: mode = color ? 5 : 3; break; case 8: mode = color ? 6 : 4; break;
                               case 12: mode = 10; break; case 16: mode = 7; break; case 24: mode = 8; break; case 32: mode = 9; break; }
                int dlen = (int)(bsize - ssize);
                if (mode && w > 0 && h > 0 && w < 4096 && h < 4096 && dlen >= 0) {
                    u8 *src = (u8 *)ng_alloc((u32)dlen + 8);
                    NgBmp *b = bmp_new(w, h, mode);
                    if (src && b) {
                        host_fseek(fd, (int)(off + ssize), 0);
                        int got = host_fread(fd, src, dlen);
                        r = mbm_decode(b, src, got, comp);
                        if (r) { ng_log("MBM %s #%d: unsupported compression %d", p, id, comp); bmp_free(b); }
                        else { bmp_free(t->b); t->b = b; t->handle = (int)b; }
                    } else { r = KErrNoMemory; bmp_free(b); }
                    ng_free(src);
                } else ng_log("MBM %s #%d: bad header (%dx%d bpp %d)", p, id, w, h, bpp);
            }
        } else { ng_log("MBM %s: id %d of %u", p, id, count); r = KErrEof; }
    } else ng_log("CFbsBitmap::Load: %s is not a multi-bitmap file", p);
    host_fclose(fd);
    return r;
}
static void e_Bmp_SetSizeInTwips(CFbsBitmapOld *t, const void *x) { (void)t; (void)x; }
extern void *ng_vstubs[];
// TMemBuf: a stream buffer over memory. RReadStream holds only a pointer to it, the game seeks through vtable entry 10 (DoSeekL)
// our layout: vtable, 'MBUF', pointer, length, read position (the real object has room for more)
static int mb_seek(u32 *b, int mark, int loc, int off) { (void)mark; int p = (loc == 0 ? 0 : loc == 1 ? (int)b[4] : (int)b[3]) + off; if (p < 0 || p > (int)b[3]) ng_leave(KErrEof); b[4] = (u32)p; return p; }
static void *vt_MemBuf[16];
static u32 *e_MemBuf_ctor(u32 *b) { int i; for (i = 0; i < 16; i++) vt_MemBuf[i] = ng_vstubs[i]; vt_MemBuf[10] = mb_seek; b[0] = (u32)vt_MemBuf; b[1] = 0x4655424d; b[2] = b[3] = b[4] = 0; return b; }
static void e_MemBuf_Set(u32 *b, void *ptr, int len, int mode) { (void)mode; b[2] = (u32)ptr; b[3] = (u32)len; b[4] = 0; }
// read stream over memory (our layout: 'MEMS', pointer, length, position)
static u32 *e_MemStream_ctor(u32 *t, const void *ptr, int len) { t[0] = 0x4d454d53; t[1] = (u32)ptr; t[2] = (u32)len; t[3] = 0; return t; }
static void e_MemStream_Open(u32 *t, const void *ptr, int len) { e_MemStream_ctor(t, ptr, len); }
// read stream over a file (our layout: 'FILS', host fd + 1); the stream owns the file once attached
static u32 *e_FileStream_ctor(u32 *t, int *rfile, int pos) { t[0] = 0x46494c53; t[1] = (u32)rfile[1]; t[2] = 0; t[3] = 0; rfile[0] = 0; rfile[1] = 0; if (t[1]) host_fseek((int)t[1] - 1, pos, 0); return t; }
static void e_FileStream_Attach(u32 *t, int *rfile, int pos) { e_FileStream_ctor(t, rfile, pos); }
static int e_FileStream_Open(u32 *t, int *fs, const void *name, u32 mode)
{
    char p[400]; (void)fs; (void)mode;
    ng_map_path(name, p, sizeof(p));
    int fd = host_fopen(p, 0);
    t[0] = 0x46494c53; t[1] = fd >= 0 ? (u32)fd + 1 : 0; t[2] = 0; t[3] = 0;
    return fd >= 0 ? 0 : KErrNotFound;
}
static void e_Stream_Release(u32 *t) { if (t[0] == 0x46494c53 && t[1]) { host_fclose((int)t[1] - 1); t[1] = 0; } }
static void stream_read(u32 *t, void *dst, int n)
{
    if (t[0] == 0x46494c53) { if (!t[1] || host_fread((int)t[1] - 1, dst, n) != n) ng_leave(KErrEof); return; }
    if (t[0] > 0x10000 && t[0] != 0x4d454d53 && ((u32 *)t[0])[1] == 0x4655424d) { u32 *b = (u32 *)t[0]; if (b[4] + (u32)n > b[3]) ng_leave(KErrEof); ng_memcpy(dst, (const u8 *)b[2] + b[4], (u32)n); b[4] += (u32)n; return; }
    if (t[0] != 0x4d454d53) { ng_log("stream read on an unsupported stream type"); ng_leave(KErrNotSupported); }
    if (t[3] + (u32)n > t[2]) ng_leave(KErrEof);
    ng_memcpy(dst, (const u8 *)t[1] + t[3], (u32)n); t[3] += (u32)n;
}
static void e_Stream_ReadL_pn(u32 *t, void *dst, int n) { stream_read(t, dst, n); }
static void e_Stream_ReadL_des(u32 *t, void *des) { int n = d_max(des); if (t[0] == 0x4d454d53 && t[3] + (u32)n > t[2]) n = (int)(t[2] - t[3]); stream_read(t, d_ptr(des), n); d_setlen(des, n); }
// reads up to and including the delimiter, at most MaxLength characters
static void e_Stream_ReadL_delim(u32 *t, void *des, u32 delim) { int n = 0, max = d_max(des); u8 *d = (u8 *)d_ptr(des); while (n < max) { u8 c; stream_read(t, &c, 1); d[n++] = c; if (c == (u8)delim) break; } d_setlen(des, n); }
static void e_Stream_ReadL_delim16(u32 *t, void *des, u32 delim) { int n = 0, max = d_max(des); u16 *d = (u16 *)d_ptr(des); while (n < max) { u16 c; stream_read(t, &c, 2); d[n++] = c; if (c == (u16)delim) break; } d_setlen(des, n); }
static void e_Stream_ReadL_desn(u32 *t, void *des, int n) { stream_read(t, d_ptr(des), n); d_setlen(des, n); }
static int e_Stream_ReadInt32L(u32 *t) { int v; stream_read(t, &v, 4); return v; }
static int e_Stream_ReadInt16L(u32 *t) { s16 v; stream_read(t, &v, 2); return v; }
static int e_Stream_ReadInt8L(u32 *t) { s8 v; stream_read(t, &v, 1); return v; }
static u32 e_Stream_ReadUint16L(u32 *t) { u16 v; stream_read(t, &v, 2); return v; }
static u32 e_Stream_ReadUint8L(u32 *t) { u8 v; stream_read(t, &v, 1); return v; }
static void e_Bmp_InternalizeL(CFbsBitmapOld *t, u32 *stream)
{
    u8 bh[40];
    stream_read(stream, bh, 40);
    u32 bsize = le32(bh), ssize = le32(bh + 4); int w = (int)le32(bh + 8), h = (int)le32(bh + 12);
    int bpp = (int)le32(bh + 24), color = (int)le32(bh + 28), comp = (int)le32(bh + 36), mode = 0;
    switch (bpp) { case 1: mode = 1; break; case 2: mode = 2; break; case 4: mode = color ? 5 : 3; break; case 8: mode = color ? 6 : 4; break;
                   case 12: mode = 10; break; case 16: mode = 7; break; case 24: mode = 8; break; case 32: mode = 9; break; }
    int dlen = (int)(bsize - ssize);
    if (!mode || w <= 0 || h <= 0 || w > 4096 || h > 4096 || dlen < 0 || ssize != 40) { ng_log("CFbsBitmap::InternalizeL: bad header (%dx%d bpp %d)", w, h, bpp); ng_leave(-20); }
    if (stream[0] == 0x4d454d53 && stream[3] + (u32)dlen > stream[2]) dlen = (int)(stream[2] - stream[3]);
    NgBmp *b = bmp_new(w, h, mode);
    if (!b) ng_leave(KErrNoMemory);
    if (stream[0] == 0x46494c53) {
        u8 *tmp = (u8 *)ng_alloc((u32)dlen + 8); int got = 0, r;
        if (!tmp) { bmp_free(b); ng_leave(KErrNoMemory); }
        if (stream[1]) got = host_fread((int)stream[1] - 1, tmp, dlen);
        r = mbm_decode(b, tmp, got < 0 ? 0 : got, comp);
        ng_free(tmp);
        if (r) { bmp_free(b); ng_leave(KErrNotSupported); }
    } else {
        if (mbm_decode(b, (const u8 *)stream[1] + stream[3], dlen, comp)) { bmp_free(b); ng_leave(KErrNotSupported); }
        stream[3] += (u32)dlen;
    }
    bmp_free(t->b); t->b = b; t->handle = (int)b;
}
static void e_Bmp_Header(u32 *ret, const CFbsBitmapOld *t)       // SEpocBitmapHeader by value (40 bytes, hidden pointer)
{
    int w = t->b ? t->b->w : 0, h = t->b ? t->b->h : 0, mode = t->b ? t->b->mode : 0;
    ret[0] = 40 + (u32)(t->b ? t->b->stride * h : 0); ret[1] = 40; ret[2] = (u32)w; ret[3] = (u32)h; ret[4] = (u32)w * 15; ret[5] = (u32)h * 15;
    ret[6] = (u32)(mode == 10 ? 12 : bpp_of(mode)); ret[7] = (mode >= 5) ? 1 : 0; ret[8] = 0; ret[9] = 0;
}

// TBitmapUtil (our layout: bitmap, x, y): raw pixel access in the bitmap's own format
static u32 raw_get(const NgBmp *b, int x, int y)
{
    const u8 *row = b->data + y * b->stride;
    switch (bpp_of(b->mode)) { case 16: return ((const u16 *)row)[x]; case 8: return row[x]; case 32: return ((const u32 *)row)[x];
        case 24: return row[3 * x] | (row[3 * x + 1] << 8) | (row[3 * x + 2] << 16); case 1: return (row[x >> 3] >> (x & 7)) & 1;
        case 2: return (row[x >> 2] >> ((x & 3) * 2)) & 3; case 4: return (row[x >> 1] >> ((x & 1) * 4)) & 15; }
    return 0;
}
static void raw_put(NgBmp *b, int x, int y, u32 v)
{
    u8 *row = b->data + y * b->stride;
    switch (bpp_of(b->mode)) { case 16: ((u16 *)row)[x] = (u16)v; break; case 8: row[x] = (u8)v; break; case 32: ((u32 *)row)[x] = v; break;
        case 24: row[3 * x] = (u8)v; row[3 * x + 1] = (u8)(v >> 8); row[3 * x + 2] = (u8)(v >> 16); break;
        case 1: if (v & 1) row[x >> 3] |= (u8)(1 << (x & 7)); else row[x >> 3] &= (u8)~(1 << (x & 7)); break;
        case 2: { int sh = (x & 3) * 2; row[x >> 2] = (u8)((row[x >> 2] & ~(3 << sh)) | ((v & 3) << sh)); break; }
        case 4: { int sh = (x & 1) * 4; row[x >> 1] = (u8)((row[x >> 1] & ~(15 << sh)) | ((v & 15) << sh)); break; } }
}
typedef struct { CFbsBitmapOld *bm; int x, y; } BmUtil;
static BmUtil *e_BU_ctor(BmUtil *u, CFbsBitmapOld *bm) { u->bm = bm; u->x = 0; u->y = 0; return u; }
static void e_BU_Begin(BmUtil *u, const TPoint *p) { u->x = p->x; u->y = p->y; }
static void e_BU_Begin2(BmUtil *u, const TPoint *p, const BmUtil *o) { (void)o; u->x = p->x; u->y = p->y; }
static void e_BU_End(BmUtil *u) { (void)u; }
static void e_BU_SetPos(BmUtil *u, const TPoint *p) { u->x = p->x; u->y = p->y; }
static void e_BU_IncX(BmUtil *u) { u->x++; }
static void e_BU_DecX(BmUtil *u) { u->x--; }
static void e_BU_IncY(BmUtil *u) { u->y++; }
static void e_BU_DecY(BmUtil *u) { u->y--; }
static int bu_ok(const BmUtil *u) { return u->bm && u->bm->b && u->x >= 0 && u->y >= 0 && u->x < u->bm->b->w && u->y < u->bm->b->h; }
static u32 e_BU_GetPixel(const BmUtil *u) { return bu_ok(u) ? raw_get(u->bm->b, u->x, u->y) : 0; }
static void e_BU_SetPixel(BmUtil *u, u32 v) { if (bu_ok(u)) raw_put(u->bm->b, u->x, u->y, v); }
static void e_BU_SetPixelFrom(BmUtil *u, const BmUtil *o) { e_BU_SetPixel(u, e_BU_GetPixel(o)); }

// ---------------------------------------------------------------- fonts
typedef struct { void **vt; const NgFontDef *def; } CFontOld;
static const u8 *glyph(const NgFontDef *f, u32 ch, int *w)
{
    u32 i = '?' - 32, k;
    if (ch >= 32 && ch <= 126) i = ch - 32;
    else for (k = 95; k < NG_NCODES; k++) if (ng_codes[k] == ch) { i = k; break; }   // Cyrillic and typography follow ASCII
    u32 off = f->offs[i];
    *w = f->widths[i];
    return f->bits + off;
}
static int text_width(const NgFontDef *f, const void *des)
{
    const u16 *s = (const u16 *)d_ptr(des); int n = d_len(des), i, w = 0, gw;
    for (i = 0; i < n; i++) { glyph(f, s[i], &gw); w += gw; }
    return w;
}
static void *font_dtor(CFontOld *t, int flags) { (void)flags; return t; }      // fonts are static, never freed
static u32 font_TypeUid(const CFontOld *t) { (void)t; return 0x10003a16; }
static int font_Height(const CFontOld *t) { return t->def->height; }
static int font_Ascent(const CFontOld *t) { return t->def->ascent; }
static int font_Descent(const CFontOld *t) { return t->def->height - t->def->ascent; }
static int font_CharWidth(const CFontOld *t, u32 ch) { int w; glyph(t->def, ch, &w); return w; }
static int font_TextWidth(const CFontOld *t, const void *des) { return text_width(t->def, des); }
static int font_Baseline(const CFontOld *t) { return t->def->ascent; }
static int font_TextCount2(const CFontOld *t, const void *des, int width, int *excess)
{
    const u16 *s = (const u16 *)d_ptr(des); int n = d_len(des), i, w = 0, gw;
    for (i = 0; i < n; i++) { glyph(t->def, s[i], &gw); if (w + gw > width) break; w += gw; }
    if (excess) *excess = width - w;
    return i;
}
static int font_TextCount(const CFontOld *t, const void *des, int width) { return font_TextCount2(t, des, width, 0); }
static int font_MaxW(const CFontOld *t) { return t->def->maxw; }
static void *vt_CFont[] = { 0, 0, font_dtor, font_TypeUid, font_Height, font_Ascent, font_Descent, font_CharWidth, font_TextWidth, font_Baseline,
    font_TextCount, font_TextCount2, font_MaxW, font_MaxW, vs12, vs13, vs14, vs15 };
static CFontOld g_fonts[4];
static CFontOld *font_get(int i) { if (!g_fonts[i].vt) { g_fonts[i].vt = vt_CFont; g_fonts[i].def = &ng_fontdefs[i]; } return &g_fonts[i]; }
static void *e_LatinPlain12(void) { return font_get(0); }
static void *e_LatinBold12(void) { return font_get(1); }
static void *e_LatinBold13(void) { return font_get(1); }
static void *e_LatinBold17(void) { return font_get(2); }
static void *e_LatinBold19(void) { return font_get(3); }
void *ng_font_default(void) { return font_get(0); }

// ---------------------------------------------------------------- graphics context (CFbsBitGc and CWindowGc share the layout)
typedef struct NgGc {
    void **vt; NgBmp *target; int is_window;
    TPoint origin; TRect clip; int has_clip;
    u32 pen, brush; int pen_style, brush_style, draw_mode;
    const NgFontDef *font; TPoint cur; void *device;
} NgGc;
typedef struct { void **vt; void *map_vt; NgBmp *b; CFbsBitmapOld *owner; } NgDev;

static void gc_reset(NgGc *g)
{
    g->origin.x = g->origin.y = 0; g->has_clip = 0; g->pen = 0; g->brush = 0xffffff; g->pen_style = 1; g->brush_style = 0; g->draw_mode = 0;
    g->font = 0; g->cur.x = g->cur.y = 0;
}
static int gc_bounds(NgGc *g, TRect *r)        // intersect r with target bounds and clip rect; returns 0 if empty
{
    if (!g->target || !g->target->data) return 0;
    if (r->x0 < 0) r->x0 = 0; if (r->y0 < 0) r->y0 = 0;
    if (r->x1 > g->target->w) r->x1 = g->target->w; if (r->y1 > g->target->h) r->y1 = g->target->h;
    if (g->has_clip) {
        if (r->x0 < g->clip.x0) r->x0 = g->clip.x0; if (r->y0 < g->clip.y0) r->y0 = g->clip.y0;
        if (r->x1 > g->clip.x1) r->x1 = g->clip.x1; if (r->y1 > g->clip.y1) r->y1 = g->clip.y1;
    }
    return r->x0 < r->x1 && r->y0 < r->y1;
}
static void gc_touch(NgGc *g) { if (g->is_window) g_dirty = 1; }
static void fill_rect(NgGc *g, TRect r, u32 rgb)
{
    int x, y;
    if (!gc_bounds(g, &r)) return;
    NgBmp *b = g->target;
    if (b->mode == 10 || b->mode == 7) {
        u16 v = (b->mode == 10) ? (u16)((((rgb >> 20) & 15) << 8) | (((rgb >> 12) & 15) << 4) | ((rgb >> 4) & 15))
                                : (u16)((((rgb >> 19) & 31) << 11) | (((rgb >> 10) & 63) << 5) | ((rgb >> 3) & 31));
        for (y = r.y0; y < r.y1; y++) { u16 *row = (u16 *)(b->data + y * b->stride); for (x = r.x0; x < r.x1; x++) row[x] = v; }
    } else for (y = r.y0; y < r.y1; y++) for (x = r.x0; x < r.x1; x++) putrgb(b, x, y, rgb);
    gc_touch(g);
}
static void blit(NgGc *g, int dx, int dy, const NgBmp *src, TRect sr, const NgBmp *mask, int invert)
{
    if (!src || !src->data || !g->target) return;
    if (sr.x0 < 0) { dx -= sr.x0; sr.x0 = 0; } if (sr.y0 < 0) { dy -= sr.y0; sr.y0 = 0; }
    if (sr.x1 > src->w) sr.x1 = src->w; if (sr.y1 > src->h) sr.y1 = src->h;
    TRect d; d.x0 = dx + g->origin.x; d.y0 = dy + g->origin.y; d.x1 = d.x0 + (sr.x1 - sr.x0); d.y1 = d.y0 + (sr.y1 - sr.y0);
    TRect c = d;
    if (!gc_bounds(g, &c)) return;
    int sx0 = sr.x0 + (c.x0 - d.x0), sy0 = sr.y0 + (c.y0 - d.y0), w = c.x1 - c.x0, h = c.y1 - c.y0, x, y;
    NgBmp *dst = g->target;
    if (!mask && src->mode == dst->mode && (src->mode == 10 || src->mode == 7)) {
        for (y = 0; y < h; y++) ng_memcpy(dst->data + (c.y0 + y) * dst->stride + c.x0 * 2, src->data + (sy0 + y) * src->stride + sx0 * 2, (u32)w * 2);
    } else {
        for (y = 0; y < h; y++) for (x = 0; x < w; x++) {
            if (mask) {
                int mx = sx0 + x, my = sy0 + y;
                if (mx < mask->w && my < mask->h) { u32 m = getrgb(mask, mx, my) & 0x80; if (invert ? m : !m) continue; }
            }
            putrgb(dst, c.x0 + x, c.y0 + y, getrgb(src, sx0 + x, sy0 + y));
        }
    }
    gc_touch(g);
}
static void draw_text(NgGc *g, const void *des, int x, int y)       // x = left, y = baseline (gc coordinates)
{
    const NgFontDef *f = g->font ? g->font : &ng_fontdefs[0];
    const u16 *s = (const u16 *)d_ptr(des); int n = d_len(des), i, gx, gy;
    x += g->origin.x; y += g->origin.y - f->ascent;
    TRect all; all.x0 = 0; all.y0 = 0; all.x1 = 100000; all.y1 = 100000;
    if (!gc_bounds(g, &all)) return;
    for (i = 0; i < n; i++) {
        int gw; const u8 *bits = glyph(f, s[i], &gw); int bw = (gw + 7) / 8;
        for (gy = 0; gy < f->height; gy++) {
            int py = y + gy; if (py < all.y0 || py >= all.y1) continue;
            for (gx = 0; gx < gw; gx++) {
                int px = x + gx; if (px < all.x0 || px >= all.x1) continue;
                if (bits[gy * bw + (gx >> 3)] & (0x80 >> (gx & 7))) putrgb(g->target, px, py, g->pen);
            }
        }
        x += gw;
    }
    gc_touch(g);
}
static void *gc_dtor(NgGc *g, int flags) { if ((flags & 1) && !g->is_window) ng_free(g); return g; }
static void *gc_Device(const NgGc *g) { return g->device; }
static void gc_SetOrigin(NgGc *g, const TPoint *p) { g->origin = *p; }
static void gc_SetDrawMode(NgGc *g, int m) { g->draw_mode = m; }
static void gc_SetClippingRect(NgGc *g, const TRect *r) { g->clip = *r; g->clip.x0 += g->origin.x; g->clip.x1 += g->origin.x; g->clip.y0 += g->origin.y; g->clip.y1 += g->origin.y; g->has_clip = 1; }
static void gc_CancelClippingRect(NgGc *g) { g->has_clip = 0; }
static void gc_Reset(NgGc *g) { gc_reset(g); }
static void gc_UseFont(NgGc *g, const CFontOld *f) { g->font = (u32)f > 0x10000 ? f->def : 0; }   // Shadowkey passes a junk font pointer
static void gc_DiscardFont(NgGc *g) { g->font = 0; }
static void gc_nop(NgGc *g) { (void)g; }
static void gc_SetPenColor(NgGc *g, const u32 *c) { g->pen = trgb(c); }
static void gc_SetPenStyle(NgGc *g, int s) { g->pen_style = s; }
static void gc_SetBrushColor(NgGc *g, const u32 *c) { g->brush = trgb(c); }
static void gc_SetBrushStyle(NgGc *g, int s) { g->brush_style = s; }
static void gc_MoveTo(NgGc *g, const TPoint *p) { g->cur = *p; }
static void gc_MoveBy(NgGc *g, const TPoint *p) { g->cur.x += p->x; g->cur.y += p->y; }
static void gc_Plot(NgGc *g, const TPoint *p) { TRect r; r.x0 = p->x + g->origin.x; r.y0 = p->y + g->origin.y; r.x1 = r.x0 + 1; r.y1 = r.y0 + 1; fill_rect(g, r, g->pen); }
static void gc_DrawLine(NgGc *g, const TPoint *a, const TPoint *b)
{
    int x0 = a->x + g->origin.x, y0 = a->y + g->origin.y, x1 = b->x + g->origin.x, y1 = b->y + g->origin.y;
    int dx = x1 > x0 ? x1 - x0 : x0 - x1, dy = y1 > y0 ? y1 - y0 : y0 - y1, sx = x0 < x1 ? 1 : -1, sy = y0 < y1 ? 1 : -1, err = dx - dy, guard = 0;
    while (guard++ < 4096) {
        if (x0 == x1 && y0 == y1) break;                  // end point is not drawn (Symbian convention)
        TRect r; r.x0 = x0; r.y0 = y0; r.x1 = x0 + 1; r.y1 = y0 + 1; fill_rect(g, r, g->pen);
        int e2 = 2 * err;
        if (e2 > -dy) { err -= dy; x0 += sx; }
        if (e2 < dx) { err += dx; y0 += sy; }
    }
    g->cur = *b;
}
static void gc_DrawLineTo(NgGc *g, const TPoint *p) { TPoint a = g->cur; gc_DrawLine(g, &a, p); }
static void gc_DrawLineBy(NgGc *g, const TPoint *v) { TPoint a = g->cur, b; b.x = a.x + v->x; b.y = a.y + v->y; gc_DrawLine(g, &a, &b); }
static void gc_DrawRect(NgGc *g, const TRect *rc)
{
    TRect r = *rc; r.x0 += g->origin.x; r.x1 += g->origin.x; r.y0 += g->origin.y; r.y1 += g->origin.y;
    if (g->brush_style == 1) fill_rect(g, r, g->brush);
    if (g->pen_style != 0) {
        TRect e;
        e = r; e.y1 = e.y0 + 1; fill_rect(g, e, g->pen);
        e = r; e.y0 = e.y1 - 1; fill_rect(g, e, g->pen);
        e = r; e.x1 = e.x0 + 1; fill_rect(g, e, g->pen);
        e = r; e.x0 = e.x1 - 1; fill_rect(g, e, g->pen);
    }
}
static void gc_DrawRoundRect(NgGc *g, const TRect *rc, const TSize *s) { (void)s; gc_DrawRect(g, rc); }
static void gc_DrawEllipse(NgGc *g, const TRect *rc) { gc_DrawRect(g, rc); }
static void gc_DrawBitmapRS(NgGc *g, const TRect *dr, const CFbsBitmapOld *bm, const TRect *sr)
{
    if (!bm || !bm->b || !g->target) return;
    const NgBmp *s = bm->b;
    int dw = dr->x1 - dr->x0, dh = dr->y1 - dr->y0, sw = sr->x1 - sr->x0, sh = sr->y1 - sr->y0, x, y;
    if (dw <= 0 || dh <= 0 || sw <= 0 || sh <= 0) return;
    TRect d = *dr; d.x0 += g->origin.x; d.x1 += g->origin.x; d.y0 += g->origin.y; d.y1 += g->origin.y;
    TRect c = d;
    if (!gc_bounds(g, &c)) return;
    for (y = c.y0; y < c.y1; y++) for (x = c.x0; x < c.x1; x++) {
        int sx = sr->x0 + (x - d.x0) * sw / dw, sy = sr->y0 + (y - d.y0) * sh / dh;
        if (sx >= 0 && sy >= 0 && sx < s->w && sy < s->h) putrgb(g->target, x, y, getrgb(s, sx, sy));
    }
    gc_touch(g);
}
static void gc_DrawBitmapR(NgGc *g, const TRect *dr, const CFbsBitmapOld *bm) { TRect sr; if (!bm || !bm->b) return; sr.x0 = sr.y0 = 0; sr.x1 = bm->b->w; sr.y1 = bm->b->h; gc_DrawBitmapRS(g, dr, bm, &sr); }
static void gc_BitBlt(NgGc *g, const TPoint *p, const CFbsBitmapOld *bm) { TRect sr; if (!bm || !bm->b) return; sr.x0 = sr.y0 = 0; sr.x1 = bm->b->w; sr.y1 = bm->b->h; blit(g, p->x, p->y, bm->b, sr, 0, 0); }
static void gc_DrawBitmapP(NgGc *g, const TPoint *p, const CFbsBitmapOld *bm) { gc_BitBlt(g, p, bm); }
static void gc_BitBltR(NgGc *g, const TPoint *p, const CFbsBitmapOld *bm, const TRect *sr) { if (!bm || !bm->b) return; blit(g, p->x, p->y, bm->b, *sr, 0, 0); }
static void gc_BitBltMasked(NgGc *g, const TPoint *p, const CFbsBitmapOld *bm, const TRect *sr, const CFbsBitmapOld *mask, int invert)
{
    if (!bm || !bm->b) return;
    blit(g, p->x, p->y, bm->b, *sr, mask ? mask->b : 0, invert);
}
static void gc_DrawTextP(NgGc *g, const void *des, const TPoint *p) { draw_text(g, des, p->x, p->y); }
static void gc_DrawTextBox(NgGc *g, const void *des, const TRect *box, int baseline, int align, int margin)
{
    const NgFontDef *f = g->font ? g->font : &ng_fontdefs[0];
    TRect r = *box; r.x0 += g->origin.x; r.x1 += g->origin.x; r.y0 += g->origin.y; r.y1 += g->origin.y;
    if (g->brush_style == 1) fill_rect(g, r, g->brush);
    int w = text_width(f, des), x = box->x0 + margin;
    if (align == 1) x = box->x0 + ((box->x1 - box->x0) - w) / 2;
    else if (align == 2) x = box->x1 - w - margin;
    NgGc tmp = *g;                           // clip the text to the box
    TRect cl = r;
    if (g->has_clip) { if (cl.x0 < g->clip.x0) cl.x0 = g->clip.x0; if (cl.y0 < g->clip.y0) cl.y0 = g->clip.y0; if (cl.x1 > g->clip.x1) cl.x1 = g->clip.x1; if (cl.y1 > g->clip.y1) cl.y1 = g->clip.y1; }
    tmp.clip = cl; tmp.has_clip = 1;
    draw_text(&tmp, des, x, box->y0 + baseline);
    gc_touch(g);
}
static void gc_Clear(NgGc *g) { TRect r; r.x0 = r.y0 = 0; r.x1 = r.y1 = 100000; fill_rect(g, r, g->brush); }
static void gc_ClearR(NgGc *g, const TRect *rc) { TRect r = *rc; r.x0 += g->origin.x; r.x1 += g->origin.x; r.y0 += g->origin.y; r.y1 += g->origin.y; fill_rect(g, r, g->brush); }
static int gc_Construct(NgGc *g) { (void)g; return 0; }
static void gc_Activate(NgGc *g, void *win) { (void)win; gc_reset(g); }
static void gc_Deactivate(NgGc *g) { (void)g; if (g_dirty) ng_present(); }
static void *vt_Gc[] = { 0, 0, gc_dtor,
    /*1*/ gc_Device, gc_SetOrigin, gc_SetDrawMode, gc_SetClippingRect, gc_CancelClippingRect, gc_Reset, gc_UseFont, gc_DiscardFont,
    /*9*/ gc_nop, gc_nop, gc_nop, gc_nop, gc_SetPenColor, gc_SetPenStyle, gc_nop, gc_SetBrushColor, gc_SetBrushStyle, gc_nop, gc_nop, gc_nop,
    /*21*/ gc_MoveTo, gc_MoveBy, gc_Plot, vs24, gc_DrawLine, gc_DrawLineTo, gc_DrawLineBy, vs28, vs29, vs30, gc_DrawEllipse, gc_DrawRect, gc_DrawRoundRect,
    /*34*/ vs34, vs35, gc_DrawBitmapP, gc_DrawBitmapR, gc_DrawBitmapRS, gc_DrawTextP, gc_DrawTextBox, vs41, gc_nop,
    /*43*/ gc_Clear, gc_ClearR, vs45, gc_BitBlt, gc_BitBltR, gc_BitBltMasked, gc_nop, gc_nop,
    /*51*/ gc_Construct, gc_Activate, gc_Deactivate, gc_BitBlt, gc_BitBltR, gc_BitBltMasked, vs57, vs58, vs59, gc_nop, vs61, gc_nop, vs63, vs64, vs65 };

static NgGc g_wgc;
static NgDev g_screen_dev;
void *ng_window_gc(void) { return &g_wgc; }
void *ng_screen_device(void) { return &g_screen_dev; }
// Frame pacing: the original phone's CPU limited games that draw as fast as they can; here they would run at hundreds of
// frames a second and starve the interface thread. Each frame costs 14 ms of credit (about 70 frames/s on average),
// with a reserve of 100 ms so that several partial updates in a row are not delayed.
static u32 g_pace_t = 0; static s32 g_pace_credit = 100;
// Speed modes. ng_speed_original = 0 (smooth, the default): the pacing above for every game. 1 (original): the frame
// time of the old phone. A game is listed only after checking that it times itself by the clock (fewer frames do not
// slow it down); it gets the two modes only once its frame time on a real N-Gage has been measured. No estimates here:
// frame_ms 0 = not measured, the game behaves as smooth and the host offers no choice.
int ng_speed_original = 0;
static s32 g_frame_ms = 14;
static const struct { const char *app; int frame_ms; } g_speed[] = { { "SONICN", 0 }, { "6r67", 0 } };     // Sonic N, Asphalt Urban GT
static int speed_orig_ms(const char *appname) { u32 i; for (i = 0; i < sizeof(g_speed) / sizeof(g_speed[0]); i++) if (!ng_stricmp(appname, g_speed[i].app)) return g_speed[i].frame_ms; return 0; }
int ng_speed_has_modes(const char *appname) { return speed_orig_ms(appname) > 0; }
int ng_screen_black(void);
void ng_present(void)
{
    u32 now = host_time_ms();
    // A program that draws straight into the raw frame buffer and drives the window server itself (Tomb Raider) clears the buffer first and renders
    // afterwards, and a frame can be shown at any time in between. On the phone that is a flicker: such a cleared frame is held back; black that lasts
    // (a fade, a black loading screen) is shown after a few repeats.
    { static int black_run = 0; if (ng_ws_active()) { if (!ng_cur_thread) return;      // the shell behind the program must not show the program's half-drawn buffer
         if (ng_screen_black()) { if (++black_run < 6) { g_dirty = 0; return; } } else black_run = 0; } }
    g_dirty = 0; ng_frames++;
    host_present(ng_screen, 176, 208);
    g_pace_credit += (s32)(now - g_pace_t); g_pace_t = now;
    if (g_pace_credit > 100) g_pace_credit = 100;
    g_pace_credit -= g_frame_ms;
    if (g_pace_credit < 0) ng_sleep_ms((u32)(-g_pace_credit)); else ng_thread_yield();
}
// true when the frame buffer is (almost certainly) all black: sampled, a cleared buffer has every sample zero
int ng_screen_black(void) { int i; for (i = 0; i < 176 * 208; i += 53) if (ng_screen[i]) return 0; return 1; }
void ng_present_if_dirty(void) { if (g_dirty) ng_present(); }
void ng_gfx_direct_tick(void)
{
    if (!g_direct) return;
    if (ng_ws_active()) return;      // a program that drives the window server (Tomb Raider, Tony Hawk, Pandemonium) clears the frame buffer and then renders it: its frame ends at EndRedraw, a timer must not show the half-drawn buffer
    u32 now = host_time_ms();
    if (now - g_direct_last >= 33) { g_direct_last = now; ng_present(); }      // (a program behind an application still shares the one screen)
}
void ng_gfx_mark_dirty(void) { g_dirty = 1; }

// ---------------------------------------------------------------- CFbsBitmapDevice
// the screen device is one static object (CFbsScreenDevice::NewL hands it out every time): a game that deletes "its" device
// must not free it. On the PC stand freeing a non-heap pointer did nothing; on the phone RHeap::Free wrote into it and
// broke its vtable (Virtua Cop: SizeInPixels then went to img_nop, the TSize stayed garbage, a 495 MB bitmap, FAULT)
static void *dev_dtor(NgDev *d, int flags) { if ((flags & 1) && d != &g_screen_dev) ng_free(d); return d; }
static int dev_DisplayMode(const NgDev *d) { return d->b ? d->b->mode : 10; }
static void dev_SizeInPixels(TSize *ret, const NgDev *d) { ret->w = d->b ? d->b->w : 176; ret->h = d->b ? d->b->h : 208; }
static void dev_SizeInTwips(TSize *ret, const NgDev *d) { ret->w = (d->b ? d->b->w : 176) * 15; ret->h = (d->b ? d->b->h : 208) * 15; }
static int dev_CreateContext(NgDev *d, NgGc **out)
{
    NgGc *g = (NgGc *)ng_allocz(sizeof(NgGc));
    if (!g) return KErrNoMemory;
    g->vt = vt_Gc; g->target = d->b; g->is_window = (d->b == &g_screen_bmp); g->device = d;
    gc_reset(g);
    *out = g;
    return 0;
}
static int dev_NearestFontPx(void *dev, CFontOld **font, const u32 *spec) { (void)dev; (void)spec; *font = font_get(0); return 0; }   // slot 15
static void *vt_Dev[] = { 0, 0, dev_dtor, dev_DisplayMode, dev_SizeInPixels, dev_SizeInTwips, dev_CreateContext, vs5, vs6, vs7, vs8, vs9, vs10,
    vs11, vs12, vs13, vs14, dev_NearestFontPx, vs16, vs17, vs18, vs19, vs20, vs21, vs22, vs23, vs24, vs25, vs26, vs27, vs28, vs29, vs30 };
// MGraphicsDeviceMap::GetNearestFontInTwips(CFont *&, const TFontSpec &) - index 7 of the old vtable (seen in Worms' Mophun).
// TFontSpec: TTypeface (56 bytes), then iHeight in twips
static int devmap_NearestFont(void *map, CFontOld **font, const u32 *spec)
{
    int h = (int)spec[14]; (void)map;
    *font = font_get(h <= 140 ? 0 : h <= 170 ? 1 : h <= 210 ? 2 : 3);
    return 0;
}
static void *vt_DevMap[] = { (void *)-4, 0, vs60, vs61, vs62, vs63, vs64, devmap_NearestFont, vs66, vs67 };
static void *e_BmpDev_NewL(CFbsBitmapOld *bm)
{
    NgDev *d = (NgDev *)ng_new_cbase(sizeof(NgDev));
    d->vt = vt_Dev; d->map_vt = vt_DevMap; d->b = bm->b; d->owner = bm;
    if (!bm->b) ng_log("CFbsBitmapDevice::NewL on an empty bitmap");
    return d;
}
static int e_Dev_CreateContext(NgDev *d, NgGc **out) { return dev_CreateContext(d, out); }
static void e_Gc_SetDitherOrigin(NgGc *g, const TPoint *p) { (void)g; (void)p; }
static void e_Gc_SetShadowMode(NgGc *g, int m) { (void)g; (void)m; }
static void e_Gc_SetUserDisplayMode(NgGc *g, int m) { (void)g; (void)m; }
static void e_Gc_Activate(NgGc *g, NgDev *d) { g->target = d->b; g->device = d; }
static void *e_Gc_NewL(void)      // CFbsBitGc::NewL() (BITGDI@170 in newer firmware): a context that is bound later with Activate()
{
    NgGc *g = (NgGc *)ng_allocz(sizeof(NgGc));
    if (!g) return 0;
    g->vt = vt_Gc; g->target = &g_screen_bmp; g->is_window = 0; g->device = &g_screen_dev;
    gc_reset(g);
    return g;
}
static u32 e_Rgb_Color4K(int v) { u32 r = ((u32)v >> 8) & 15, g = ((u32)v >> 4) & 15, b = (u32)v & 15; return (r * 17) | ((g * 17) << 8) | ((b * 17) << 16); }
static int e_Dev_GetFontById(void *dev, void **out, u32 uid, const void *alg) { (void)dev; (void)uid; (void)alg; *out = ng_font_default(); return 0; }
static void e_Ws_Flush(void *ws) { (void)ws; if (g_dirty) ng_present(); }

void ng_gfx_init(void)
{
    g_screen_bmp.w = 176; g_screen_bmp.h = 208; g_screen_bmp.mode = 10; g_screen_bmp.stride = 352; g_screen_bmp.data = (u8 *)ng_screen; g_screen_bmp.owned = 0;
    ng_memset(&ng_scr, 0, sizeof(ng_scr)); g_direct = 0; g_pace_t = host_time_ms(); g_pace_credit = 100;
    g_frame_ms = (ng_speed_original && ng_speed_has_modes(ng_appname)) ? speed_orig_ms(ng_appname) : 14;
    if (g_frame_ms != 14) ng_log("speed mode: original (%d ms a frame)", (int)g_frame_ms);
    g_screen_dev.vt = vt_Dev; g_screen_dev.map_vt = vt_DevMap; g_screen_dev.b = &g_screen_bmp;
    g_wgc.vt = vt_Gc; g_wgc.target = &g_screen_bmp; g_wgc.is_window = 1; g_wgc.device = &g_screen_dev;
    gc_reset(&g_wgc);
}

// ---------------------------------------------------------------- raw frame buffer and direct screen access
// TScreenInfoV01 { TBool iWindowHandleValid; TAny* iWindowHandle; TBool iScreenAddressValid; TAny* iScreenAddress; TSize iScreenSize; }
static void e_ScreenInfo(void *des)
{
    u32 *v = (u32 *)d_ptr(des);
    v[0] = 0; v[1] = 0; v[2] = 1; v[3] = (u32)&ng_scr; v[4] = 176; v[5] = 208;
    d_setlen(des, 24);
    if (!g_direct) ng_log("game asked for the raw frame buffer (UserSvr::ScreenInfo) - presenting on a timer");
    g_direct = 1;
}
// CDirectScreenAccess : CActive { ...; CFbsBitGc* iGc (+24); CFbsScreenDevice* iScreenDevice (+28); RRegion* iDrawingRegion (+32) }
typedef struct { void **vt; int iStatus; int iActive; void *next; void *prev; int prio; NgGc *gc; NgDev *dev; u32 *region; u32 rgn[8]; TRect rect; } NgDsa;
static void *dsa_dtor(NgDsa *d, int flags) { if (flags & 1) ng_free(d); return d; }
static void dsa_nop(NgDsa *d) { (void)d; }
static void *vt_Dsa[] = { 0, 0, dsa_dtor, dsa_nop, dsa_nop, vs3 };
static void *e_Dsa_NewL(void *ws, void *screendev, void *win, void *observer)
{
    NgDsa *d = (NgDsa *)ng_new_cbase(sizeof(NgDsa)); (void)ws; (void)screendev; (void)win; (void)observer;
    d->vt = vt_Dsa; d->gc = 0; d->dev = &g_screen_dev;
    dev_CreateContext(&g_screen_dev, &d->gc);
    d->rect.x0 = 0; d->rect.y0 = 0; d->rect.x1 = 176; d->rect.y1 = 208;
    d->rgn[0] = 1; d->rgn[1] = 0; d->rgn[2] = 1; d->rgn[3] = 1; d->rgn[4] = (u32)&d->rect;      // RRegion { iCount, iError, iAllocedRects, iGranularity, iRectangleList }
    d->region = d->rgn;
    return d;
}
static void e_Dsa_StartL(NgDsa *d) { (void)d; if (!g_direct) ng_log("direct screen access started - presenting on a timer"); g_direct = 1; }
static void e_Dsa_Cancel(NgDsa *d) { (void)d; }
static void *e_Dsa_Gc(NgDsa *d) { return d->gc; }
static void *e_Dsa_ScreenDevice(NgDsa *d) { return d->dev; }
static void *e_Dsa_DrawingRegion(NgDsa *d) { return d->region; }
static int e_Region_Count(const u32 *r) { return (int)r[0]; }
static const void *e_Region_at(const u32 *r, int i) { return (const TRect *)r[4] + i; }
static const void *e_Region_RectangleList(const u32 *r) { return (const void *)r[4]; }
static void e_ScreenDev_Update(void *dev) { (void)dev; ng_present(); }
static void *e_ScreenDev_NewL(const void *name, int mode) { (void)name; (void)mode; return &g_screen_dev; }
static void *e_WsBmp_ctor(CFbsBitmapOld *t, void *ws) { (void)ws; return e_Bmp_ctor(t); }

// ---------------------------------------------------------------- CMdaImageFileToBitmapUtility
typedef struct { void **vt; int iStatus; int iActive; void *next; void *prev; int prio;      // CActive part (SetPriority is called on it)
                 void *observer; u32 *rgba; int w, h; int open_err; } NgImg;
static void img_cb(NgImg *u, int slot, int err)
{
    u32 r; int e = ng_call_trap(&r, VFN(u->observer, slot), (u32)u->observer, (u32)err, 0, 0);
    if (e && e != -9999) ng_log("image observer callback %d left with %d", slot, e);
}
static void img_open_done(void *a) { NgImg *u = (NgImg *)a; img_cb(u, 1, u->open_err); }
static void img_convert_done(void *a) { NgImg *u = (NgImg *)a; img_cb(u, 2, 0); }
static void img_close(NgImg *u) { ng_unpost_arg(u); ng_free(u->rgba); u->rgba = 0; u->w = u->h = 0; }
static void *img_dtor(NgImg *u, int flags) { img_close(u); if (flags & 1) ng_free(u); return u; }
static void img_convert_into(NgImg *u, CFbsBitmapOld *bm, int as_mask)
{
    int x, y;
    if (!bm || !bm->b || !u->rgba) return;
    NgBmp *b = bm->b;
    for (y = 0; y < b->h; y++) for (x = 0; x < b->w; x++) {
        int sx = (b->w == u->w) ? x : x * u->w / b->w, sy = (b->h == u->h) ? y : y * u->h / b->h;
        u32 p = u->rgba[sy * u->w + sx];                       // 0xAABBGGRR
        if (as_mask) putrgb(b, x, y, (p >> 24) >= 128 ? 0xffffff : 0);
        else putrgb(b, x, y, ((p & 255) << 16) | (p & 0xff00) | ((p >> 16) & 255));
    }
}
static void img_ConvertL(NgImg *u, CFbsBitmapOld *bm, int frame) { (void)frame; img_convert_into(u, bm, 0); ng_post(img_convert_done, u, 1); }
static void img_ConvertL2(NgImg *u, CFbsBitmapOld *bm, CFbsBitmapOld *mask, int frame) { (void)frame; img_convert_into(u, bm, 0); img_convert_into(u, mask, 1); ng_post(img_convert_done, u, 1); }
static void img_CancelConvertL(NgImg *u) { ng_unpost_arg(u); }
static void img_FrameInfo(const NgImg *u, int frame, u32 *info)
{
    (void)frame;
    int has_alpha = 0, i, n = u->w * u->h;
    if (u->rgba) for (i = 0; i < n; i += 7) if ((u->rgba[i] >> 24) < 128) { has_alpha = 1; break; }
    info[0] = 0; info[1] = 0; info[2] = (u32)u->w; info[3] = (u32)u->h;
    info[4] = (u32)u->w * 15; info[5] = (u32)u->h * 15;
    info[6] = 24; info[7] = 0; info[8] = 0;
    info[9] = 1 | 4 | (has_alpha ? 2 : 0);
    info[10] = (u32)u->w; info[11] = (u32)u->h;
}
static int img_FrameCount(const NgImg *u) { return u->rgba ? 1 : 0; }
static void img_nop(NgImg *u) { (void)u; }
static void *vt_Img[] = { 0, 0, img_dtor, img_nop, img_nop, vs3, img_close, img_ConvertL, img_ConvertL2, img_CancelConvertL, img_FrameInfo, img_FrameCount,
    img_nop, img_nop, img_nop, img_nop, img_close, vs15, vs16, vs17, vs18, vs19, vs20, vs21, vs22, vs23, vs24 };
static void *e_Img_NewL(void *observer, void *server)
{
    NgImg *u = (NgImg *)ng_new_cbase(sizeof(NgImg)); (void)server;
    u->vt = vt_Img; u->observer = observer;
    return u;
}
static void e_Img_OpenL(NgImg *u, const void *file, void *fmt, void *codec, void *extra)
{
    char p[400]; (void)fmt; (void)codec; (void)extra;
    img_close(u);
    ng_map_path(file, p, sizeof(p));
    u->open_err = host_decode_image(p, &u->w, &u->h, &u->rgba) ? KErrNotFound : 0;
    if (u->open_err) { ng_log("image decode failed: %s", p); u->rgba = 0; u->w = u->h = 0; }
    else ng_log("image %s %dx%d", p, u->w, u->h);
    ng_post(img_open_done, u, 1);
}

#define I(n, f) { n, (void *)f, 0 }
const NgImp ng_imps_gfx[] = {
    I("__10CFbsBitmap", e_Bmp_ctor), I("_._10CFbsBitmap", bmp_dtor), I("Reset__10CFbsBitmap", e_Bmp_Reset), I("Create__10CFbsBitmapRC5TSize12TDisplayMode", e_Bmp_Create),
    I("DataAddress__C10CFbsBitmap", e_Bmp_DataAddress), I("DisplayMode__C10CFbsBitmap", e_Bmp_DisplayMode), I("SizeInPixels__C10CFbsBitmap", e_Bmp_SizeInPixels),
    I("GetPixel__C10CFbsBitmapR4TRgbRC6TPoint", e_Bmp_GetPixel), I("Handle__C10CFbsBitmap", e_Bmp_Handle), I("Duplicate__10CFbsBitmapi", e_Bmp_Duplicate),
    I("ScanLineLength__10CFbsBitmapi12TDisplayMode", e_Bmp_ScanLineLength), I("LockHeap__C10CFbsBitmapi", e_Bmp_LockHeap), I("UnlockHeap__C10CFbsBitmapi", e_Bmp_LockHeap),
    I("Resize__10CFbsBitmapRC5TSize", e_Bmp_Resize), I("InternalizeL__10CFbsBitmapR11RReadStream", e_Bmp_InternalizeL),
    I("__15RFileReadStreamR5RFilei", e_FileStream_ctor), I("Attach__15RFileReadStreamR5RFilei", e_FileStream_Attach),
    I("Open__15RFileReadStreamR3RFsRC7TDesC16Ui", e_FileStream_Open),
    I("ReadL__11RReadStreamR5TDes8G5TChar", e_Stream_ReadL_delim), I("ReadL__11RReadStreamR6TDes16G5TChar", e_Stream_ReadL_delim16), I("__7TMemBuf", e_MemBuf_ctor), I("Set__7TMemBufPUcT1i", e_MemBuf_Set), I("__14RMemReadStreamPCvi", e_MemStream_ctor), I("Open__14RMemReadStreamPCvi", e_MemStream_Open), I("Release__11RReadStream", e_Stream_Release), I("Close__11RReadStream", e_Stream_Release),
    I("ReadL__11RReadStreamPUci", e_Stream_ReadL_pn), I("ReadL__11RReadStreamR5TDes8", e_Stream_ReadL_des), I("ReadL__11RReadStreamR5TDes8i", e_Stream_ReadL_desn),
    I("ReadInt32L__11RReadStream", e_Stream_ReadInt32L), I("ReadUint32L__11RReadStream", e_Stream_ReadInt32L), I("ReadInt16L__11RReadStream", e_Stream_ReadInt16L),
    I("ReadUint16L__11RReadStream", e_Stream_ReadUint16L), I("ReadInt8L__11RReadStream", e_Stream_ReadInt8L), I("ReadUint8L__11RReadStream", e_Stream_ReadUint8L), I("Header__C10CFbsBitmap", e_Bmp_Header), I("Load__10CFbsBitmapRC7TDesC16li", e_Bmp_Load), I("SetSizeInTwips__10CFbsBitmapRC5TSize", e_Bmp_SetSizeInTwips),
    I("__11TBitmapUtilP10CFbsBitmap", e_BU_ctor), I("Begin__11TBitmapUtilRC6TPoint", e_BU_Begin), I("Begin__11TBitmapUtilRC6TPointRC11TBitmapUtil", e_BU_Begin2),
    I("End__11TBitmapUtil", e_BU_End), I("SetPos__11TBitmapUtilRC6TPoint", e_BU_SetPos), I("IncXPos__11TBitmapUtil", e_BU_IncX), I("DecXPos__11TBitmapUtil", e_BU_DecX),
    I("IncYPos__11TBitmapUtil", e_BU_IncY), I("DecYPos__11TBitmapUtil", e_BU_DecY), I("GetPixel__C11TBitmapUtil", e_BU_GetPixel),
    I("SetPixel__11TBitmapUtilUl", e_BU_SetPixel), I("SetPixel__11TBitmapUtilRC11TBitmapUtil", e_BU_SetPixelFrom),
    I("NewL__16CFbsBitmapDeviceP10CFbsBitmap", e_BmpDev_NewL), I("CreateContext__10CFbsDeviceRP9CFbsBitGc", e_Dev_CreateContext),
    I("SetDitherOrigin__9CFbsBitGcRC6TPoint", e_Gc_SetDitherOrigin), I("SetShadowMode__9CFbsBitGci", e_Gc_SetShadowMode),
    I("SetUserDisplayMode__9CFbsBitGc12TDisplayMode", e_Gc_SetUserDisplayMode), I("Activate__9CFbsBitGcP10CFbsDevice", e_Gc_Activate), I("BITGDI@170", e_Gc_NewL), I("Color4K__4TRgbi", e_Rgb_Color4K), I("GetFontById__10CFbsDeviceRP5CFontG4TUidRC9TAlgStyle", e_Dev_GetFontById),
    I("Flush__10RWsSession", e_Ws_Flush),
    I("ScreenInfo__7UserSvrR5TDes8", e_ScreenInfo),
    I("NewL__19CDirectScreenAccessR10RWsSessionR15CWsScreenDeviceR11RWindowBaseR19MDirectScreenAccess", e_Dsa_NewL),
    I("StartL__19CDirectScreenAccess", e_Dsa_StartL), I("Gc__19CDirectScreenAccess", e_Dsa_Gc), I("ScreenDevice__19CDirectScreenAccess", e_Dsa_ScreenDevice),
    I("DrawingRegion__19CDirectScreenAccess", e_Dsa_DrawingRegion), I("_._19CDirectScreenAccess", dsa_dtor),
    I("Count__C7TRegion", e_Region_Count), I("__vc__C7TRegioni", e_Region_at), I("RectangleList__C7TRegion", e_Region_RectangleList), I("RectangleListW__7TRegion", e_Region_RectangleList),
    I("Update__16CFbsScreenDevice", e_ScreenDev_Update), I("Update__16CFbsScreenDeviceRC7TRegion", e_ScreenDev_Update),
    I("NewL__16CFbsScreenDeviceRC7TDesC1612TDisplayMode", e_ScreenDev_NewL), I("NewL__16CFbsScreenDeviceRC7TDesC1612TDisplayModeG4TRgb", e_ScreenDev_NewL),
    I("__9CWsBitmapR10RWsSession", e_WsBmp_ctor), I("__9CWsBitmap", e_Bmp_ctor), I("Create__9CWsBitmapRC5TSize12TDisplayMode", e_Bmp_Create),
    I("_._9CWsBitmap", bmp_dtor),
    I("LatinPlain12__Fv", e_LatinPlain12), I("LatinBold12__Fv", e_LatinBold12), I("LatinBold13__Fv", e_LatinBold13), I("LatinBold17__Fv", e_LatinBold17), I("LatinBold19__Fv", e_LatinBold19),
    I("NewL__28CMdaImageFileToBitmapUtilityR21MMdaImageUtilObserverP10CMdaServer", e_Img_NewL),
    I("OpenL__28CMdaImageFileToBitmapUtilityRC7TDesC16P14TMdaClipFormatP11TMdaPackageT3", e_Img_OpenL),
    { 0, 0, 0 }
};
