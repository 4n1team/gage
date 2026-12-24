// EFSRV (file server client), BAFL (resource files, utilities), CHARCONV, ESTLIB bits - old ABI, on top of host_* file calls.
#include "ng.h"
void ng_cleanup_push(int kind, void *ptr, void *fn);

// ---------------------------------------------------------------- path mapping
// "?:\system\apps\<app>\rest" -> "<gamedir>/rest" ; other absolute paths -> "<gamedir>/_sys/<drive>/path" ; relative -> session path
static char g_session[300];
static int ieq_n(const char *a, const char *b, int n)
{
    int i;
    for (i = 0; i < n; i++) { int x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return 0; if (!x) break; }
    return 1;
}
static void map_utf8(const char *in, char *out, int outsize)
{
    char p[400]; int n = 0, i; char drive = 0;
    for (i = 0; in[i] && n < 398; i++) p[n++] = (char)(in[i] == '\\' ? '/' : in[i]);
    p[n] = 0;
    const char *s = p;
    if (s[0] && s[1] == ':') { drive = s[0]; s += 2; }
    if (s[0] != '/' && !drive) { if (g_session[0]) ng_snprintf(out, outsize, "%s%s", g_session, s); else ng_snprintf(out, outsize, "%s/%s", ng_gamedir, s); return; }
    // c:\system\apps\GameMgr\ is the N-Gage launcher's folder: games register there by writing their own .cfg/.mbm
    // under the same names. Folding it onto the game folder made them truncate their own files (FIFA: .cfg -> 0 bytes)
    if (ieq_n(s, "/system/apps/GameMgr/", 21) && s[21] && s[ng_strlen(s) - 1] != '/') {
        int k, m = ng_snprintf(out, outsize, "%s/_gamemgr_", ng_gamedir);
        for (k = 21; s[k] && m < outsize - 1; k++) out[m++] = s[k] == '/' ? '_' : s[k];
        out[m] = 0;
        return;
    }
    if (ieq_n(s, "/system/apps/", 13)) {
        const char *q = s + 13; while (*q && *q != '/') q++;
        // a file right in \system\apps\ (games write probe files there) keeps its name; a bare app folder is the game folder
        if (!*q) { const char *d = s + 13; while (*d && *d != '.') d++; if (*d) { ng_snprintf(out, outsize, "%s/%s", ng_gamedir, s + 13); return; } }
        ng_snprintf(out, outsize, "%s%s", ng_gamedir, q);           // q starts with '/' or is empty
        return;
    }
    if (drive >= 'A' && drive <= 'Z') drive += 32;
    ng_snprintf(out, outsize, "%s/_sys/%c%s", ng_gamedir, drive ? drive : 'c', s);
}
void ng_map_utf8(const char *in, char *out, int outsize) { map_utf8(in, out, outsize); }
void ng_map_path(const void *d16, char *out, int outsize)
{
    char t[400];
    d_to_utf8(d16, t, sizeof(t));
    map_utf8(t, out, outsize);
}
static int wild_match(const char *pat, const char *s)
{
    while (*pat) {
        if (*pat == '*') { pat++; if (!*pat) return 1; while (*s) { if (wild_match(pat, s)) return 1; s++; } return 0; }
        if (!*s) return 0;
        if (*pat != '?') { int a = *pat, b = *s; if (a >= 'A' && a <= 'Z') a += 32; if (b >= 'A' && b <= 'Z') b += 32; if (a != b) return 0; }
        pat++; s++;
    }
    return !*s;
}
static int has_wild(const char *s) { for (; *s; s++) if (*s == '*' || *s == '?') return 1; return 0; }

// ---------------------------------------------------------------- RFs / RFile
static int e_RFs_Connect(int *fs, int slots) { (void)slots; *fs = 0x46000001; return 0; }
static void e_RFsBase_Close(int *f) { if (f[1] > 0) host_fclose(f[1] - 1); f[0] = 0; f[1] = 0; }
static int file_open(int *f, const void *name, int hmode, int must_not_exist)
{
    char p[400];
    ng_map_path(name, p, sizeof(p));
    if (must_not_exist) { int t = host_fopen(p, 0); if (t >= 0) { host_fclose(t); return KErrAlreadyExists; } }
    int fd = host_fopen(p, hmode);
    if (fd < 0) { ng_log("file open failed (%d): %s", hmode, p); f[0] = 0; f[1] = 0; return fd == -1 ? KErrNotFound : KErrPathNotFound; }
    ng_log("file open (%d): %s", hmode, p);
    f[0] = 0x46000001; f[1] = fd + 1;
    return 0;
}
static int e_RFile_Open(int *f, int *fs, const void *name, u32 mode) { (void)fs; return file_open(f, name, (mode & 0x200) ? 2 : 0, 0); }
static int e_RFile_Create(int *f, int *fs, const void *name, u32 mode) { (void)fs; (void)mode; return file_open(f, name, 1, 1); }
static int e_RFile_Replace(int *f, int *fs, const void *name, u32 mode) { (void)fs; (void)mode; return file_open(f, name, 1, 0); }
// RFileBuf: a buffered file the game drives through its MStreamBuf vtable: 4 = DoReadL, 7 = DoWriteL, 10 = DoSeekL.
// our layout: vtable, 'FBUF', host fd + 1, read position, write position
extern void *ng_vstubs[];
static void fb_close(u32 *b) { if (b[1] == 0x46425546 && b[2]) { host_fclose((int)b[2] - 1); b[2] = 0; } }
static void fb_synch(u32 *b) { if (b[2]) host_fflush((int)b[2] - 1); }
static int fb_read(u32 *b, void *dst, int n) { if (!b[2]) return 0; host_fseek((int)b[2] - 1, (int)b[3], 0); int got = host_fread((int)b[2] - 1, dst, n); if (got < 0) got = 0; b[3] += (u32)got; return got; }
static void fb_write(u32 *b, const void *src, int n) { if (!b[2]) ng_leave(KErrGeneral); host_fseek((int)b[2] - 1, (int)b[4], 0); if (host_fwrite((int)b[2] - 1, src, n) != n) ng_leave(KErrGeneral); b[4] += (u32)n; }
static int fb_seek(u32 *b, int mark, int loc, int off)
{
    if (!b[2]) ng_leave(KErrGeneral);
    int p = (loc == 0 ? 0 : loc == 1 ? (int)b[mark == 2 ? 4 : 3] : host_fsize((int)b[2] - 1)) + off;
    if (p < 0 || p > host_fsize((int)b[2] - 1)) ng_leave(KErrEof);
    if (mark & 1) b[3] = (u32)p;
    if (mark & 2) b[4] = (u32)p;
    return p;
}
static void *vt_FileBuf[16];
static u32 *e_RFileBuf_ctor(u32 *b, int size) { int i; (void)size; for (i = 0; i < 16; i++) vt_FileBuf[i] = ng_vstubs[i]; vt_FileBuf[2] = fb_close; vt_FileBuf[3] = fb_synch; vt_FileBuf[4] = fb_read; vt_FileBuf[7] = fb_write; vt_FileBuf[10] = fb_seek; b[0] = (u32)vt_FileBuf; b[1] = 0x46425546; b[2] = b[3] = b[4] = 0; return b; }
static int fb_open(u32 *b, const void *name, int hmode, int must_not_exist) { int f[2]; fb_close(b); e_RFileBuf_ctor(b, 0); int r = file_open(f, name, hmode, must_not_exist); if (!r) b[2] = (u32)f[1]; return r; }
static int e_RFileBuf_Open(u32 *b, int *fs, const void *name, u32 mode) { (void)fs; return fb_open(b, name, (mode & 0x200) ? 2 : 0, 0); }
static int e_RFileBuf_Replace(u32 *b, int *fs, const void *name, u32 mode) { (void)fs; (void)mode; return fb_open(b, name, 1, 0); }
// RFileWriteStream (our layout: 'FILW', host fd + 1); it takes over the RFile
static u32 *e_FileW_ctor(u32 *t, int *rfile, int pos) { t[0] = 0x46494c57; t[1] = (u32)rfile[1]; rfile[0] = 0; rfile[1] = 0; if (t[1]) host_fseek((int)t[1] - 1, pos, 0); return t; }
static void fw_put(u32 *t, const void *src, int n) { if (!t[0] && !t[1]) return;      // a memory store stream
    if (t[0] != 0x46494c57 || !t[1]) { ng_log("stream write on an unsupported stream type"); ng_leave(KErrNotSupported); } if (n > 0 && host_fwrite((int)t[1] - 1, src, n) != n) ng_leave(KErrGeneral); }
static void e_FileW_WriteDes16(u32 *t, const void *d) { fw_put(t, d_ptr(d), d_len(d) * 2); }
static void e_FileW_WriteDes8(u32 *t, const void *d) { fw_put(t, d_ptr(d), d_len(d)); }
static void e_FileW_WritePtr(u32 *t, const void *p, int n) { fw_put(t, p, n); }
static void e_FileW_Commit(u32 *t) { if (t[0] == 0x46494c57 && t[1]) host_fflush((int)t[1] - 1); }
static void e_FileW_Close(u32 *t) { if (t[0] == 0x46494c57 && t[1]) { host_fclose((int)t[1] - 1); t[1] = 0; } }
// stream store in memory (ESTOR): games only build their settings in it; nothing is kept
static void *vt_BufStore[3];
static void *e_BufStore_NewLC(int gran) { u32 *o = (u32 *)ng_allocz(64); (void)gran; if (!o) ng_leave(KErrNoMemory); vt_BufStore[2] = (void *)ng_free; o[0] = (u32)vt_BufStore; ng_cleanup_push(2, o, 0); return o; }
static int e_StoreW_CreateLC(u32 *t, void *store) { (void)store; t[0] = 0; t[1] = 0; ng_cleanup_push(3, t, (void *)e_FileW_Close); return 1; }
static void e_StoreW_Int32(u32 *t, int v) { fw_put(t, &v, 4); }
// TTime::FormatL with the usual %-codes; year, month and day order as in a European locale
static void e_TTime_FormatL(const s64 *t, void *des, const void *fmt)
{
    int dt[7]; int *e_TTime_DateTime(int *, const s64 *); e_TTime_DateTime(dt, t);
    const u16 *f = (const u16 *)d_ptr(fmt); int n = d_len(fmt), max = d_max(des), i, o = 0; u16 *out = (u16 *)d_ptr(des);
    for (i = 0; i < n; i++) {
        if (f[i] != '%' || i + 1 >= n) { if (o < max) out[o++] = f[i]; continue; }
        int strip = 0, c = f[++i];
        if ((c == '*' || c == '-' || c == '+') && i + 1 < n) { strip = c == '*'; c = f[++i]; }
        if (c == ':' || c == '/') { if (i + 1 < n) i++; if (o < max) out[o++] = (u16)c; continue; }
        int v, w = 2;
        if (c == 'Y' || c == '3') { v = dt[0]; w = 4; }
        else if (c == 'M' || c == '2') v = dt[1] + 1;
        else if (c == 'D' || c == '1') v = dt[2] + 1;
        else if (c == 'H') v = dt[3];
        else if (c == 'T') v = dt[4];
        else if (c == 'S') v = dt[5];
        else continue;      // %F and other ordering marks print nothing
        char b[8]; int k = 0; do { b[k++] = (char)('0' + v % 10); v /= 10; } while (v && k < 8);
        while (!strip && k < w) b[k++] = '0';
        while (k && o < max) out[o++] = (u8)b[--k];
    }
    d_setlen(des, o);
}
static int e_RFile_Temp(int *f, int *fs, const void *path, void *name, u32 mode) { (void)fs; (void)mode; (void)path; (void)name; (void)f; return KErrNotSupported; }
static int e_RFile_Read(const int *f, void *des)
{
    if (f[1] <= 0) return KErrGeneral;
    int n = host_fread(f[1] - 1, d_ptr(des), d_max(des));
    if (n < 0) n = 0;
    d_setlen(des, n);
    return 0;
}
// TFileText (object is 280 bytes on EKA1): t[0] magic, t[1] fd+1 of the RFile, t[2] text kind (0 unknown, 1 UTF-16, 2 8-bit),
// t[3] read position in the buffer, t[4] bytes in the buffer, then a 256-byte buffer. Lines end at LF; a CR before it is kept
// (EKA1 does so: Civilization reads blank lines as a lone CR and trims them itself).
// Many N-Gage games keep 8-bit text files and read them with TFileText; those are widened byte by byte.
static u32 *e_TFileText_ctor(u32 *t) { ng_memset(t, 0, 20); return t; }
static void e_TFileText_Set(u32 *t, const int *f) { t[0] = 0x54465458u; t[1] = (u32)f[1]; t[2] = 0; t[3] = t[4] = 0; }
static int tft_byte(u32 *t)
{
    u8 *b = (u8 *)(t + 5);
    if (t[3] >= t[4]) { int n; if ((int)t[1] <= 0) return -1; n = host_fread((int)t[1] - 1, b, 256); if (n <= 0) return -1; t[3] = 0; t[4] = (u32)n; }
    return b[t[3]++];
}
static void *e_zero_ptr(void) { return 0; }
// CFileMan: only whole-file Copy / Move / Delete / Rename of one file (no wildcards); games use it to copy defaults to save files
static void *vt_FileMan[];
static void *fman_dtor(u32 *o, int flags) { if (flags & 1) ng_free(o); return o; }
static void *vt_FileMan[] = { 0, 0, fman_dtor };
static void *e_CFileMan_NewL(int *fs) { u32 *o = (u32 *)ng_allocz(64); (void)fs; if (!o) ng_leave(KErrNoMemory); o[0] = (u32)vt_FileMan; return o; }
static void *e_CFileMan_NewL2(int *fs, void *obs) { (void)obs; return e_CFileMan_NewL(fs); }
static int fman_copy(const void *a, const void *b)
{
    char pa[400], pb[400]; u8 buf[2048]; int fa, fb, n, size, bad = 0;
    ng_map_path(a, pa, sizeof(pa)); ng_map_path(b, pb, sizeof(pb));
    { int lb = ng_strlen(pb), la = ng_strlen(pa), k = la;          // target is a folder: keep the file name, make the folder
      if (lb && pb[lb - 1] == '/') { while (k > 0 && pa[k - 1] != '/') k--; host_mkdir(pb); ng_snprintf(pb + lb, (int)sizeof(pb) - lb, "%s", pa + k); } }
    if (!ng_stricmp(pa, pb)) { ng_log("CFileMan::Copy %s onto itself - nothing to do", pa); return 0; }    // opening the target for writing would empty the source
    fa = host_fopen(pa, 0); if (fa < 0) { ng_log("CFileMan::Copy %s: not found", pa); return KErrNotFound; }
    fb = host_fopen(pb, 1); if (fb < 0) { host_fclose(fa); ng_log("CFileMan::Copy to %s failed", pb); return KErrPathNotFound; }
    size = host_fsize(fa);
    while ((n = host_fread(fa, buf, sizeof(buf))) > 0) if (host_fwrite(fb, buf, n) != n) { bad = 1; break; }
    host_fclose(fa); host_fclose(fb);
    // writes are buffered and closing reports nothing: check the size that reached the file
    if (!bad) { fb = host_fopen(pb, 0); bad = fb < 0 || host_fsize(fb) != size; if (fb >= 0) host_fclose(fb); }
    if (bad) { ng_log("CFileMan::Copy %s -> %s: write failed", pa, pb); return KErrDiskFull; }
    ng_log("CFileMan::Copy %s -> %s", pa, pb);
    return 0;
}
static int e_CFileMan_Copy(void *o, const void *a, const void *b, u32 sw) { (void)o; (void)sw; return fman_copy(a, b); }
static int e_CFileMan_Delete(void *o, const void *a, u32 sw) { char p[400]; (void)o; (void)sw; ng_map_path(a, p, sizeof(p)); return host_delete(p) ? KErrNotFound : 0; }
static int e_CFileMan_Move(void *o, const void *a, const void *b, u32 sw) { char p[400]; int r = fman_copy(a, b); (void)o; (void)sw; if (!r) { char q[400]; ng_map_path(a, p, sizeof(p)); ng_map_path(b, q, sizeof(q)); if (ng_stricmp(p, q)) host_delete(p); } return r; }
static int e_TFileText_Read(u32 *t, void *des)
{
    int n = 0, max = d_max(des), c, c2; u16 *o = (u16 *)d_ptr(des);
    if (t[0] != 0x54465458u) return KErrGeneral;
    if (!t[2]) {
        c = tft_byte(t); if (c < 0) { d_setlen(des, 0); return -25; }
        c2 = tft_byte(t);
        if (c == 0xff && c2 == 0xfe) t[2] = 1;
        else if (c2 == 0 && c >= 0) { t[2] = 1; t[3] -= 2; if ((int)t[3] < 0) t[3] = 0; }
        else { t[2] = 2; t[3] -= (c2 < 0) ? 1 : 2; }
    }
    for (;;) {
        c = tft_byte(t);
        if (c < 0) { if (!n) { d_setlen(des, 0); return -25; } break; }   // KErrEof
        if (t[2] == 1) { c2 = tft_byte(t); if (c2 < 0) break; c |= c2 << 8; }
        if (c == 10) break;
        if (n < max) o[n++] = (u16)c;
    }
    d_setlen(des, n);
    return 0;
}
static int e_RFile_ReadN(const int *f, void *des, int len)
{
    if (f[1] <= 0) return KErrGeneral;
    if (len > d_max(des)) len = d_max(des);
    int n = host_fread(f[1] - 1, d_ptr(des), len);
    if (n < 0) n = 0;
    d_setlen(des, n);
    return 0;
}
static int e_RFile_ReadPos(const int *f, int pos, void *des) { if (f[1] <= 0) return KErrGeneral; host_fseek(f[1] - 1, pos, 0); return e_RFile_Read(f, des); }
static int e_RFile_ReadPosN(const int *f, int pos, void *des, int len) { if (f[1] <= 0) return KErrGeneral; host_fseek(f[1] - 1, pos, 0); return e_RFile_ReadN(f, des, len); }
// writes report real errors (a short write = card full or failed) so a game can tell its save did not land
static int wr(int *f, const void *p, int n) { if (f[1] <= 0) return KErrGeneral; if (n <= 0) return 0; int w = host_fwrite(f[1] - 1, p, n); if (w == n) return 0; ng_log("RFile write: %d of %d bytes", w, n); return w < 0 ? KErrGeneral : KErrDiskFull; }
static int e_RFile_Write(int *f, const void *des) { return wr(f, d_ptr(des), d_len(des)); }
static int e_RFile_WriteN(int *f, const void *des, int len) { if (len > d_len(des)) len = d_len(des); return wr(f, d_ptr(des), len); }
static int e_RFile_WritePos(int *f, int pos, const void *des) { if (f[1] <= 0) return KErrGeneral; host_fseek(f[1] - 1, pos, 0); return e_RFile_Write(f, des); }
static int e_RFile_Flush(int *f) { if (f[1] <= 0) return KErrGeneral; return host_fflush(f[1] - 1) < 0 ? KErrGeneral : 0; }
static int e_RFile_Seek(const int *f, int mode, int *pos)
{
    if (f[1] <= 0) return KErrGeneral;
    int r;
    if (mode == 2) r = host_fseek(f[1] - 1, *pos, 1);
    else if (mode == 3) r = host_fseek(f[1] - 1, *pos, 2);
    else r = host_fseek(f[1] - 1, *pos, 0);
    *pos = r;
    return 0;
}
static int e_RFile_Size(const int *f, int *size) { if (f[1] <= 0) return KErrGeneral; *size = host_fsize(f[1] - 1); return 0; }
static int e_RFile_SetSize(int *f, int size) { if (f[1] <= 0) return KErrGeneral; if (size < 0) return KErrArgument; return host_ftrunc(f[1] - 1, size) < 0 ? KErrGeneral : 0; }
static int e_RFs_Delete(int *fs, const void *name) { char p[400]; (void)fs; ng_map_path(name, p, sizeof(p)); int r = host_delete(p); ng_log("delete %s -> %d", p, r); return r ? KErrNotFound : 0; }
static int e_RFs_MkDirAll(int *fs, const void *name)
{
    char p[400]; int n; (void)fs;
    ng_map_path(name, p, sizeof(p));
    n = ng_strlen(p);
    while (n > 0 && p[n - 1] != '/') n--;        // strip the file-name part: MkDirAll takes "dir\" or "dir\file"
    if (n > 1) p[n - 1] = 0;
    host_mkdir(p);
    return 0;
}
static int e_RFs_MkDir(int *fs, const void *name) { return e_RFs_MkDirAll(fs, name); }
static int e_RFs_RmDir(int *fs, const void *name) { char p[400]; int n; (void)fs; ng_map_path(name, p, sizeof(p)); n = ng_strlen(p); if (n > 1 && p[n - 1] == '/') p[n - 1] = 0; host_rmdir(p); return 0; }
static int e_RFs_SetSessionPath(int *fs, const void *name)
{
    (void)fs;
    ng_map_path(name, g_session, sizeof(g_session) - 2);
    int n = ng_strlen(g_session);
    if (n && g_session[n - 1] != '/') { g_session[n] = '/'; g_session[n + 1] = 0; }
    ng_log("session path -> %s", g_session);
    return 0;
}
static int e_RFs_SessionPath(int *fs, void *des)
{
    static const char sp[] = "C:\\system\\apps\\";
    u16 *o = (u16 *)d_ptr(des); int n = 0, i; (void)fs;
    for (i = 0; sp[i]; i++) o[n++] = (u16)sp[i];
    for (i = 0; ng_appname[i]; i++) o[n++] = (u16)ng_appname[i];
    o[n++] = '\\';
    d_setlen(des, n);
    return 0;
}
// Symbian RFs::Rename does not replace: an existing target gives KErrAlreadyExists (RFs::Replace is the replacing one)
static int e_RFs_Rename(int *fs, const void *a, const void *b)
{
    char pa[400], pb[400]; (void)fs;
    ng_map_path(a, pa, sizeof(pa)); ng_map_path(b, pb, sizeof(pb));
    int r = host_rename(pa, pb);
    ng_log("rename %s -> %s: %d", pa, pb, r);
    return r == 0 ? 0 : (r == -1 ? KErrNotFound : (r == -11 ? KErrAlreadyExists : KErrGeneral));
}
static int e_RFs_Replace(int *fs, const void *a, const void *b)      // like Rename, but an existing target is replaced
{
    char pa[400], pb[400]; (void)fs;
    ng_map_path(a, pa, sizeof(pa)); ng_map_path(b, pb, sizeof(pb));
    int r = host_rename(pa, pb);
    if (r == -11) { host_delete(pb); r = host_rename(pa, pb); }
    ng_log("replace %s -> %s: %d", pa, pb, r);
    return r == 0 ? 0 : (r == -1 ? KErrNotFound : KErrGeneral);
}
static int e_RFs_Att(int *fs, const void *name, u32 *att)
{
    char p[400]; (void)fs;
    ng_map_path(name, p, sizeof(p));
    int fd = host_fopen(p, 0);
    if (fd < 0) return KErrNotFound;
    host_fclose(fd); *att = 0x20;
    return 0;
}
static int e_RFs_SetAtt(int *fs, const void *name, u32 set, u32 clr) { (void)fs; (void)name; (void)set; (void)clr; return 0; }
// TVolumeInfo: TDriveInfo(16) iUniqueID(4) TInt64 iSize(8) TInt64 iFree(8) TBufC<256> iName
static u32 *e_TVolumeInfo_ctor(u32 *v) { ng_memset(v, 0, 16 + 4 + 8 + 8 + 4 + 512); return v; }
static int e_RFs_Volume(const int *fs, u32 *v, int drive)
{
    (void)fs; (void)drive;
    v[0] = 3; v[1] = 0; v[2] = 0x10; v[3] = 0;
    v[5] = 64u << 20; v[6] = 0; v[7] = 48u << 20; v[8] = 0;
    return 0;
}
// TDriveList is TBuf8<26>: one attribute byte per drive letter, 0 = no such drive. C: and the card E:
static int e_RFs_DriveList(const int *fs, void *des)
{
    u8 *p = (u8 *)d_ptr(des); (void)fs;
    if (d_max(des) < 26) return KErrArgument;
    ng_memset(p, 0, 26); p[2] = 0x01; p[4] = 0x09;
    d_setlen(des, 26); return 0;
}
static int e_RFs_Drive(const int *fs, u32 *d, int drive) { (void)fs; (void)drive; d[0] = 3; d[1] = 0; d[2] = 0x10; d[3] = 0; return 0; }

// ---------------------------------------------------------------- CDir / TEntry
#define TENTRY_SIZE 544
typedef struct { void **vt; int count; u8 *entries; } CDirOld;
static void *cdir_dtor(CDirOld *d, int flags) { ng_free(d->entries); d->entries = 0; if (flags & 1) ng_free(d); return d; }
static void *vt_CDir[] = { 0, 0, cdir_dtor };
static int e_CDir_Count(const CDirOld *d) { return d->count; }
static const void *e_CDir_at(const CDirOld *d, int i) { if (i < 0 || i >= d->count) ng_fatal("CDir index %d of %d", i, d->count); return d->entries + i * TENTRY_SIZE; }
static int e_CDir_Sort(CDirOld *d, u32 key) { (void)d; (void)key; return 0; }
static CDirOld *list_dir(const void *name, int want_dirs)
{
    char p[400], pat[100], *buf; int n, cap = 16384, cnt, i;
    ng_map_path(name, p, sizeof(p));
    n = ng_strlen(p);
    while (n > 0 && p[n - 1] != '/') n--;
    ng_snprintf(pat, sizeof(pat), "%s", p + n);
    if (!pat[0]) { pat[0] = '*'; pat[1] = 0; }
    if (n > 0) p[n - 1] = 0;
    buf = (char *)ng_alloc(cap);
    cnt = host_listdir(p, buf, cap);
    if (cnt < 0) { ng_free(buf); ng_log("GetDir: no such dir %s", p); return 0; }
    CDirOld *d = (CDirOld *)ng_allocz(sizeof(CDirOld));
    d->vt = vt_CDir;
    d->entries = (u8 *)ng_allocz((u32)(cnt + 1) * TENTRY_SIZE);
    char *s = buf;
    for (i = 0; i < cnt && *s; i++) {
        char *nm = s; int size = 0, isdir = 0;
        while (*s && *s != '\t') s++;
        if (*s) *s++ = 0;
        while (*s >= '0' && *s <= '9') size = size * 10 + (*s++ - '0');
        if (*s == '\t') s++;
        isdir = (*s == '1');
        while (*s && *s != '\n') s++;
        if (*s) s++;
        if (nm[0] == '_' && nm[1] == 's' && nm[2] == 'y' && nm[3] == 's') continue;
        if (isdir != want_dirs && !(want_dirs == 2)) continue;
        if (!wild_match(pat, nm)) continue;
        u32 *e = (u32 *)(d->entries + d->count * TENTRY_SIZE);
        e[0] = isdir ? 0x10 : 0x20; e[1] = (u32)size;
        int k = 0; u16 *o = (u16 *)(e + 8);
        while (nm[k] && k < 255) { o[k] = (u8)nm[k]; k++; }
        e[7] = (u32)k;
        d->count++;
    }
    ng_free(buf);
    ng_log("GetDir %s [%s] -> %d entries", p, pat, d->count);
    return d;
}
// TEntry: att, size, modified (8), uid type (16), then TBufC<256> name
static u32 *e_TEntry_ctor(u32 *e) { ng_memset(e, 0, TENTRY_SIZE); return e; }
static int e_RFs_Entry(const int *fs, const void *name, u32 *e)
{
    char p[400]; int fd, k = 0, n, dir = 0, size = 0; u16 *o; const char *base;
    (void)fs;
    ng_map_path(name, p, sizeof(p));
    n = ng_strlen(p);
    while (n > 1 && p[n - 1] == '/') p[--n] = 0;
    fd = host_fopen(p, 0);
    if (fd >= 0) { size = host_fsize(fd); host_fclose(fd); }
    else { char tmp[64]; if (host_listdir(p, tmp, sizeof(tmp)) < 0) return KErrNotFound; dir = 1; }
    e_TEntry_ctor(e);
    e[0] = dir ? 0x10 : 0x20; e[1] = (u32)(size < 0 ? 0 : size);
    for (base = p + n; base > p && base[-1] != '/'; base--) ;
    o = (u16 *)(e + 8);
    while (base[k] && k < 255) { o[k] = (u8)base[k]; k++; }
    e[7] = (u32)k;
    return 0;
}
static int e_RFs_GetDir5(const int *fs, const void *name, u32 att, u32 sort, CDirOld **list, CDirOld **dirs)
{
    (void)fs; (void)sort;
    CDirOld *d = list_dir(name, (att & 0x10) ? 2 : 0);
    if (!d) { *list = 0; if (dirs) *dirs = 0; return KErrPathNotFound; }
    *list = d;
    if (dirs) { *dirs = list_dir(name, 1); }
    return 0;
}
static int e_RFs_GetDir4(const int *fs, const void *name, u32 att, u32 sort, CDirOld **list) { return e_RFs_GetDir5(fs, name, att, sort, list, 0); }

// ---------------------------------------------------------------- TParse  (our layout: 8 bytes reserved, then TBuf<256>)
static u32 *e_TParse_ctor(u32 *t) { t[0] = 0; t[1] = 0; t[2] = 3u << 28; t[3] = 256; return t; }
static void split(const u16 *s, int n, int *dl, int *pl, int *nl)   // drive len, path len, name(+ext) len
{
    int d = (n >= 2 && s[1] == ':') ? 2 : 0, last = -1, i;
    for (i = d; i < n; i++) if (s[i] == '\\') last = i;
    *dl = d; *pl = (last >= 0) ? last + 1 - d : 0; *nl = n - d - *pl;
}
static int e_TParse_Set(u32 *t, const void *name, const void *related, const void *def)
{
    const void *src[3]; int i, k; u16 out[260]; int o = 0;
    const u16 *part[4] = { 0, 0, 0, 0 }; int plen[4] = { 0, 0, 0, 0 };  // drive, path, name, extension: each filled separately
    src[0] = name; src[1] = related; src[2] = def;
    for (i = 0; i < 3; i++) {
        if (!src[i]) continue;
        const u16 *s = (const u16 *)d_ptr(src[i]); int n = d_len(src[i]), dl, pl, nl, dot;
        split(s, n, &dl, &pl, &nl);
        for (dot = nl - 1; dot >= 0 && s[dl + pl + dot] != '.'; dot--) ;
        if (dot < 0) dot = nl;
        if (dl && !plen[0]) { part[0] = s; plen[0] = dl; }
        if (pl && !plen[1]) { part[1] = s + dl; plen[1] = pl; }
        if (dot && !plen[2]) { part[2] = s + dl + pl; plen[2] = dot; }
        if (nl > dot && !plen[3]) { part[3] = s + dl + pl + dot; plen[3] = nl - dot; }
    }
    for (i = 0; i < 4; i++) for (k = 0; k < plen[i] && o < 256; k++) out[o++] = part[i][k];
    e_TParse_ctor(t);
    ng_memcpy(t + 4, out, (u32)o * 2);
    t[2] = (3u << 28) | (u32)o;
    return 0;
}
static const void *e_TParse_FullName(const u32 *t) { return t + 2; }
// RFs::Parse(name, [related,] TParse&): the session path fills in what the names leave out
static int e_RFs_Parse2(int *fs, const void *name, const void *related, u32 *t)
{
    u32 sp[2 + 130]; sp[0] = 3u << 28; sp[1] = 256;
    e_RFs_SessionPath(fs, sp);
    return e_TParse_Set(t, name, related, sp);
}
static int e_RFs_Parse1(int *fs, const void *name, u32 *t) { return e_RFs_Parse2(fs, name, 0, t); }
// TFindFile (our layout: RFs* then our TParse iFile; File() is inline in games and returns iFile = this + 4).
// Only one "drive" here, so Find()/FindWild() - the next drive - always say KErrNotFound
static u32 *e_TFindFile_ctor(u32 *t, int *fs) { t[0] = (u32)fs; e_TParse_ctor(t + 1); return t; }
static int e_TFindFile_FindByDir(u32 *t, const void *name, const void *dir)
{
    char p[400]; int fd;
    e_TParse_Set(t + 1, name, dir, 0);
    ng_map_path(t + 3, p, sizeof(p));
    fd = host_fopen(p, 0);
    if (fd < 0) return KErrNotFound;
    host_fclose(fd);
    return 0;
}
static int e_TFindFile_FindByPath(u32 *t, const void *name, const void *path) { return e_TFindFile_FindByDir(t, name, path); }
static int e_TFindFile_FindWildByDir(u32 *t, const void *name, const void *dir, CDirOld **list)
{
    e_TParse_Set(t + 1, name, dir, 0);
    CDirOld *d = list_dir(t + 3, 0);
    if (!d || !d->count) { if (d) cdir_dtor(d, 1); *list = 0; return KErrNotFound; }
    *list = d;
    return 0;
}
static int e_TFindFile_FindWildByPath(u32 *t, const void *name, const void *path, CDirOld **list) { return e_TFindFile_FindWildByDir(t, name, path, list); }
static int e_TFindFile_next(u32 *t) { (void)t; return KErrNotFound; }
static int e_TFindFile_FindWild(u32 *t, CDirOld **list) { (void)t; *list = 0; return KErrNotFound; }
static int e_RFs_SetDefaultPath(int *fs, const void *p) { (void)fs; (void)p; return 0; }
static int e_RFs_ReadFileSection(const int *fs, const void *name, int pos, void *des, int len)
{
    char p[400]; int fd, n; (void)fs;
    ng_map_path(name, p, sizeof(p));
    fd = host_fopen(p, 0);
    if (fd < 0) { d_setlen(des, 0); return KErrNotFound; }
    if (len > d_max(des)) len = d_max(des);
    host_fseek(fd, pos, 0);
    n = host_fread(fd, d_ptr(des), len);
    host_fclose(fd);
    d_setlen(des, n < 0 ? 0 : n);
    return 0;
}
static u32 *e_TParsePtr_ctor(u32 *t, const void *des) { t[0] = 1; t[1] = 0; t[2] = (2u << 28) | (u32)d_len(des); t[3] = (u32)d_max(des); t[4] = (u32)d_ptr(des); return t; }
static u32 *e_TParsePtrC_ctor(u32 *t, const void *des) { t[0] = 2; t[1] = 0; t[2] = (1u << 28) | (u32)d_len(des); t[3] = (u32)d_ptr(des); return t; }
static u64 parse_part(const u32 *t, int which)       // TPtrC returned in r0:r1
{
    const u16 *s = (const u16 *)d_ptr(t + 2); int n = d_len(t + 2), dl, pl, nl, i, dot = -1;
    u32 len = 0; const u16 *ptr = s;
    split(s, n, &dl, &pl, &nl);
    const u16 *nm = s + dl + pl;
    for (i = 0; i < nl; i++) if (nm[i] == '.') dot = i;
    switch (which) {
    case 0: len = (u32)(dl + pl); break;                                  // DriveAndPath
    case 1: len = (u32)dl; break;                                         // Drive
    case 2: len = (u32)pl; ptr = s + dl; break;                           // Path
    case 3: len = (u32)(dot >= 0 ? dot : nl); ptr = nm; break;            // Name
    case 4: len = (u32)(dot >= 0 ? nl - dot : 0); ptr = nm + (dot >= 0 ? dot : nl); break;   // Ext
    case 5: len = (u32)nl; ptr = nm; break;                               // NameAndExt
    }
    return (u64)((1u << 28) | len) | ((u64)(u32)ptr << 32);
}
static u64 e_TParse_DriveAndPath(const u32 *t) { return parse_part(t, 0); }
static u64 e_TParse_Drive(const u32 *t) { return parse_part(t, 1); }
static u64 e_TParse_Path(const u32 *t) { return parse_part(t, 2); }
static u64 e_TParse_Name(const u32 *t) { return parse_part(t, 3); }
static u64 e_TParse_Ext(const u32 *t) { return parse_part(t, 4); }
static u64 e_TParse_NameAndExt(const u32 *t) { return parse_part(t, 5); }

// ---------------------------------------------------------------- BAFL
static int file_exists(const void *name) { char p[400]; ng_map_path(name, p, sizeof(p)); int fd = host_fopen(p, 0); if (fd < 0) return 0; host_fclose(fd); return 1; }
static int e_Bafl_FileExists(const int *fs, const void *name) { (void)fs; return file_exists(name); }
// cover.png is ours (the picture in the list), not the game's: a game clearing its own "*.png" (Puyo Pop) must not take it along
static int is_cover(const char *s)
{
    const char *c = "cover.png";
    while (*c && (*s == *c || (*s >= 'A' && *s <= 'Z' && *s + 32 == *c))) { s++; c++; }
    return !*c && !*s;
}
static int e_Bafl_DeleteFile(int *fs, const void *name, u32 sw)
{
    char p[400], pat[100], *buf; int n, cnt, i; (void)fs; (void)sw;
    ng_map_path(name, p, sizeof(p));
    if (!has_wild(p)) { host_delete(p); return 0; }
    n = ng_strlen(p);
    while (n > 0 && p[n - 1] != '/') n--;
    ng_snprintf(pat, sizeof(pat), "%s", p + n);
    if (n > 0) p[n - 1] = 0;
    buf = (char *)ng_alloc(16384);
    cnt = host_listdir(p, buf, 16384);
    char *s = buf;
    for (i = 0; i < cnt && *s; i++) {
        char *nm = s; char full[400];
        while (*s && *s != '\t') s++;
        if (*s) *s++ = 0;
        while (*s && *s != '\n') s++;
        if (*s) s++;
        if (is_cover(nm)) continue;
        if (wild_match(pat, nm)) { ng_snprintf(full, sizeof(full), "%s/%s", p, nm); host_delete(full); }
    }
    ng_free(buf);
    return 0;
}
static void e_Bafl_NearestLanguageFile(const int *fs, void *name)
{
    // name is a TFileName ending in ".rsc"; prefer the English ".r01" when the plain file is absent
    u16 *s = (u16 *)d_ptr(name); int n = d_len(name); (void)fs;
    if (file_exists(name) || n < 4) return;
    u16 a = s[n - 2], b = s[n - 1];
    s[n - 2] = '0'; s[n - 1] = '1';
    if (!file_exists(name)) { s[n - 2] = a; s[n - 1] = b; }
}
static int e_Bafl_EnsurePathExists(int *fs, const void *name) { return e_RFs_MkDirAll(fs, name); }

// RResourceFile: word 0 -> our RscFile
typedef struct { u8 *data; u32 size; u32 count; u32 index; } RscFile;
static RscFile *g_rsc_app = 0;      // the application's own resource file (opened by the framework)
static u32 *e_RRes_ctor(u32 *r) { r[0] = 0; r[1] = 0; return r; }
RscFile *ng_rsc_open(const char *hostpath)
{
    u32 size = 0; u8 *ng_read_file(const char *path, u32 *size);
    u8 *d = ng_read_file(hostpath, &size);
    if (!d || size < 6) { ng_free(d); return 0; }
    RscFile *f = (RscFile *)ng_allocz(sizeof(RscFile));
    f->data = d; f->size = size;
    f->index = (u32)(d[0] | (d[1] << 8));
    if (f->index >= size) { ng_log("resource file %s: unsupported format (first word 0x%x)", hostpath, f->index); f->count = 0; }
    else f->count = (size - f->index) / 2 - 1;
    ng_log("resource file %s: %u resources", hostpath, f->count);
    return f;
}
static const u8 *rsc_get(RscFile *f, int id, int *len)
{
    u32 i = (u32)id & 0xfff;
    if (!f || i < 1 || i > f->count) return 0;
    const u8 *ix = f->data + f->index + 2 * (i - 1);
    u32 a = (u32)(ix[0] | (ix[1] << 8)), b = (u32)(ix[2] | (ix[3] << 8));
    if (b < a || b > f->size) return 0;
    *len = (int)(b - a);
    return f->data + a;
}
void ng_rsc_set_app(RscFile *f) { g_rsc_app = f; }
void *ng_rsc_alloc_read(RscFile *f, int id)      // -> HBufC8*
{
    int len = 0; const u8 *p = rsc_get(f ? f : g_rsc_app, id, &len);
    if (!p) { ng_log("resource 0x%x not found", id); return 0; }
    u32 *h = (u32 *)ng_alloc(4 + (u32)len + 4);
    h[0] = (u32)len; ng_memcpy(h + 1, p, (u32)len);
    return h;
}
static void e_RRes_OpenL(u32 *r, int *fs, const void *name)
{
    char p[400]; (void)fs;
    ng_map_path(name, p, sizeof(p));
    RscFile *f = ng_rsc_open(p);
    if (!f) { ng_log("resource file open failed: %s", p); ng_leave(KErrNotFound); }
    r[0] = (u32)f;
}
static void e_RRes_Close(u32 *r) { RscFile *f = (RscFile *)r[0]; if (f && f != g_rsc_app) { ng_free(f->data); ng_free(f); } r[0] = 0; }
static void e_RRes_ConfirmSignatureL(u32 *r, int sig) { (void)r; (void)sig; }
static void *e_RRes_AllocReadL(const u32 *r, int id) { void *h = ng_rsc_alloc_read((RscFile *)r[0], id); if (!h) ng_leave(KErrNotFound); return h; }
static void *e_RRes_AllocReadLC(const u32 *r, int id) { void *h = e_RRes_AllocReadL(r, id); ng_cleanup_push(2, h, 0); return h; }
static int e_RRes_OwnsResourceId(const u32 *r, int id) { int len; return rsc_get((RscFile *)r[0], id, &len) != 0; }
static int e_RRes_Offset(const u32 *r) { (void)r; return 0; }

// TResourceReader { const TUint8* iPtr; const TUint8* iEndPtr; const TDesC8* iBuffer; }
static void e_TRR_SetBuffer(u32 *t, const void *des) { t[0] = (u32)d_ptr(des); t[1] = t[0] + (u32)d_len(des); t[2] = (u32)des; }
static int rr_avail(u32 *t, int n) { if (t[0] + (u32)n > t[1]) { ng_log("TResourceReader: read past end"); return 0; } return 1; }
static int e_TRR_ReadInt8(u32 *t) { if (!rr_avail(t, 1)) return 0; s8 v = *(s8 *)t[0]; t[0] += 1; return v; }
static u32 e_TRR_ReadUint8(u32 *t) { if (!rr_avail(t, 1)) return 0; u8 v = *(u8 *)t[0]; t[0] += 1; return v; }
static int e_TRR_ReadInt16(u32 *t) { if (!rr_avail(t, 2)) return 0; const u8 *p = (const u8 *)t[0]; t[0] += 2; return (s16)(p[0] | (p[1] << 8)); }
static u32 e_TRR_ReadUint16(u32 *t) { if (!rr_avail(t, 2)) return 0; const u8 *p = (const u8 *)t[0]; t[0] += 2; return (u32)(p[0] | (p[1] << 8)); }
static int e_TRR_ReadInt32(u32 *t) { if (!rr_avail(t, 4)) return 0; const u8 *p = (const u8 *)t[0]; t[0] += 4; return (int)(p[0] | (p[1] << 8) | (p[2] << 16) | ((u32)p[3] << 24)); }
static const u16 *rr_text(u32 *t, int *len)
{
    if (!rr_avail(t, 1)) { *len = 0; return 0; }
    const u8 *p = (const u8 *)t[0]; int n = *p++;
    if (n == 0) { t[0] = (u32)p; *len = 0; return 0; }
    if (((u32)p & 1) || *p == 0xab) { if (*p == 0xab) p++; }      // alignment padding byte
    *len = n; t[0] = (u32)(p + 2 * n);
    return (const u16 *)p;
}
static void *e_TRR_ReadHBufC16L(u32 *t)
{
    int n; const u16 *s = rr_text(t, &n);
    if (!s) return 0;
    u32 *h = (u32 *)ng_alloc(4 + (u32)n * 2 + 4);
    if (!h) ng_leave(KErrNoMemory);
    h[0] = (u32)n; ng_memcpy(h + 1, s, (u32)n * 2);
    return h;
}
static u64 e_TRR_ReadTPtrC16(u32 *t) { int n; const u16 *s = rr_text(t, &n); return (u64)((1u << 28) | (u32)n) | ((u64)(u32)s << 32); }
static void e_TRR_Advance(u32 *t, int n) { t[0] += (u32)n; }

// ---------------------------------------------------------------- CHARCONV (Unicode -> 8-bit, Latin-1 only)
typedef struct { void **vt; int dummy; } CCnvOld;
static void *cnv_dtor(CCnvOld *c, int flags) { if (flags & 1) ng_free(c); return c; }
static void *vt_CCnv[] = { 0, 0, cnv_dtor };
static void *e_Cnv_NewLC(void) { CCnvOld *c = (CCnvOld *)ng_new_cbase(sizeof(CCnvOld)); c->vt = vt_CCnv; ng_cleanup_push(1, c, 0); return c; }
static void *e_Cnv_NewL(void) { CCnvOld *c = (CCnvOld *)ng_new_cbase(sizeof(CCnvOld)); c->vt = vt_CCnv; return c; }
static int e_Cnv_PrepareL(CCnvOld *c, u32 charset, int *fs) { (void)c; (void)charset; (void)fs; return 0; }
static int e_Cnv_FromUnicode(const CCnvOld *c, void *out8, const void *in16)
{
    const u16 *s = (const u16 *)d_ptr(in16); int n = d_len(in16), i; u8 *o = (u8 *)d_ptr(out8); (void)c;
    if (n > d_max(out8)) n = d_max(out8);
    for (i = 0; i < n; i++) o[i] = (u8)(s[i] > 255 ? '?' : s[i]);
    d_setlen(out8, n);
    return d_len(in16) - n;
}
static int e_Cnv_ToUnicode(const CCnvOld *c, void *out16, const void *in8, int *state)
{
    const u8 *s = (const u8 *)d_ptr(in8); int n = d_len(in8), i; u16 *o = (u16 *)d_ptr(out16); (void)c; (void)state;
    if (n > d_max(out16)) n = d_max(out16);
    for (i = 0; i < n; i++) o[i] = s[i];
    d_setlen(out16, n);
    return d_len(in8) - n;
}

// ---------------------------------------------------------------- ESTLIB (a few C functions)
static int e_atoi(const char *s) { int v = 0, neg = 0; while (*s == ' ') s++; if (*s == '-') { neg = 1; s++; } while (*s >= '0' && *s <= '9') v = v * 10 + (*s++ - '0'); return neg ? -v : v; }
static int e_strlen(const char *s) { return ng_strlen(s); }
static int e_strcmp(const char *a, const char *b) { return ng_strcmp(a, b); }
static char *e_strcpy(char *d, const char *s) { char *r = d; while ((*d++ = *s++)) {} return r; }
static char *e_strcat(char *d, const char *s) { char *r = d; while (*d) d++; while ((*d++ = *s++)) {} return r; }
static char *e_strncpy(char *d, const char *s, u32 n) { u32 i = 0; for (; i < n && s[i]; i++) d[i] = s[i]; for (; i < n; i++) d[i] = 0; return d; }
static int e_strncmp(const char *a, const char *b, u32 n) { u32 i; for (i = 0; i < n; i++) { if (a[i] != b[i]) return (u8)a[i] - (u8)b[i]; if (!a[i]) break; } return 0; }
static int e_memcmp(const u8 *a, const u8 *b, u32 n) { u32 i; for (i = 0; i < n; i++) if (a[i] != b[i]) return a[i] - b[i]; return 0; }
static char *e_strchr(const char *s, int c) { for (;; s++) { if (*s == (char)c) return (char *)s; if (!*s) return 0; } }
static char *e_strrchr(const char *s, int c) { const char *r = 0; for (;; s++) { if (*s == (char)c) r = s; if (!*s) return (char *)r; } }
// <ctype.h>, a few <string.h> calls and the standard streams (a dummy FILE: our calls refuse it by its magic)
static int e_isdigit(int c) { return c >= '0' && c <= '9'; }
static int e_islower(int c) { return c >= 'a' && c <= 'z'; }
static int e_isupper(int c) { return c >= 'A' && c <= 'Z'; }
static int e_isalpha(int c) { return e_islower(c) || e_isupper(c); }
static int e_isalnum(int c) { return e_isalpha(c) || e_isdigit(c); }
static int e_isspace(int c) { return c == ' ' || (c >= 9 && c <= 13); }
static int e_iscntrl(int c) { return (c >= 0 && c < 32) || c == 127; }
static int e_isprint(int c) { return c >= 32 && c < 127; }
static int e_isgraph(int c) { return c > 32 && c < 127; }
static int e_ispunct(int c) { return e_isgraph(c) && !e_isalnum(c); }
static int e_isxdigit(int c) { return e_isdigit(c) || (c >= 'a' && c <= 'f') || (c >= 'A' && c <= 'F'); }
static u32 g_stdfile[3][16];
static void *e_stdin(void) { return g_stdfile[0]; }
static void *e_stdout(void) { return g_stdfile[1]; }
static void *e_stderr(void) { return g_stdfile[2]; }
static void e_CloseSTDLIB(void) { }
static int in_set(int c, const char *d) { while (*d) if (*d++ == c) return 1; return 0; }
static char *e_strtok(char *str, const char *delim)
{
    static char *next; char *tok;
    if (!str) str = next;
    if (!str) return 0;
    while (*str && in_set(*str, delim)) str++;
    if (!*str) { next = 0; return 0; }
    for (tok = str; *str && !in_set(*str, delim); str++) ;
    if (*str) { *str = 0; next = str + 1; } else next = 0;
    return tok;
}
static int e_wcscmp(const u16 *a, const u16 *b) { while (*a && *a == *b) { a++; b++; } return (int)*a - (int)*b; }
static char *e_strdup(const char *s) { u32 n = 0; char *d; while (s[n]) n++; d = (char *)ng_alloc(n + 1); if (d) ng_memcpy(d, s, n + 1); return d; }
static int e_tolower(int c) { return (c >= 'A' && c <= 'Z') ? c + 32 : c; }
static int e_toupper(int c) { return (c >= 'a' && c <= 'z') ? c - 32 : c; }
static int e_abs(int v) { return v < 0 ? -v : v; }
static void *e_realloc(void *p, u32 n) { void *q = ng_alloc(n); if (q && p) { ng_memcpy(q, p, n); ng_free(p); } return q; }
static int e_rand(void) { static u32 s = 12345; s = s * 1103515245u + 12345u; return (int)((s >> 16) & 0x7fff); }
static void e_srand(u32 v) { (void)v; }
// C stdio on top of the host file calls. FILE = { 'FILE', host fd, eof flag, unget }
typedef struct { u32 magic; int fd; int eof; int unget; } NgFile;
static int e_wcslen(const u16 *s);
static int e_mbstowcs(u16 *d, const char *s, int n) { int i = 0; if (!d) { while (s[i]) i++; return i; } for (; i < n; i++) { d[i] = (u8)s[i]; if (!s[i]) break; } return i; }
static int e_wcstombs(char *d, const u16 *s, int n) { int i = 0; if (!d) return e_wcslen(s); for (; i < n; i++) { d[i] = (char)(s[i] < 256 ? s[i] : '?'); if (!s[i]) break; } return i; }
static NgFile *e_fopen(const char *path, const char *mode)
{
    char p[400]; int hm = 0, fd;
    map_utf8(path, p, sizeof(p));
    if (mode[0] == 'w') hm = 1; else if (mode[0] == 'a' || mode[1] == '+' || (mode[1] && mode[2] == '+')) hm = 2;
    fd = host_fopen(p, hm);
    if (fd < 0 && mode[0] == 'a') fd = host_fopen(p, 1);
    ng_log("fopen(%s, %s) -> %s [%s]", p, mode, fd >= 0 ? "ok" : "failed", path);
    if (fd < 0) return 0;
    NgFile *f = (NgFile *)ng_allocz(sizeof(NgFile));
    if (!f) { host_fclose(fd); return 0; }
    f->magic = 0x454c4946; f->fd = fd; f->unget = -1;
    if (mode[0] == 'a') host_fseek(fd, 0, 2);
    return f;
}
static int e_wcslen(const u16 *s) { int n = 0; while (s[n]) n++; return n; }
static u16 *e_wcscpy(u16 *d, const u16 *s) { int i = 0; do { d[i] = s[i]; } while (s[i++]); return d; }
static u16 *e_wcscat(u16 *d, const u16 *s) { e_wcscpy(d + e_wcslen(d), s); return d; }
static NgFile *e_wfopen(const u16 *path, const u16 *mode)
{
    char p[300], m[8]; int i;
    for (i = 0; i < 299 && path[i]; i++) p[i] = (char)path[i];
    p[i] = 0;
    for (i = 0; i < 7 && mode[i]; i++) m[i] = (char)mode[i];
    m[i] = 0;
    return e_fopen(p, m);
}
static void *e_e32memcpy(void *d, const void *s, u32 n) { ng_memcpy(d, s, n); return d; }
static int *e_localtime(const u32 *t) { static int tmv[12]; u32 s = t ? *t : 0; tmv[0] = (int)(s % 60); tmv[1] = (int)(s / 60 % 60); tmv[2] = (int)(s / 3600 % 24); tmv[3] = 1; tmv[4] = 0; tmv[5] = 103; return tmv; }
// sscanf: %d %i %u %x %s %c with optional width; enough for configuration strings
static int *e_errno(void) { static int v; return &v; }
static int e_ferror(void *f) { (void)f; return 0; }
static int e_mkdir(const char *path, int mode) { char p[400]; (void)mode; map_utf8(path, p, sizeof(p)); host_mkdir(p); return 0; }
static int scan_core(const char *str, const char *fmt, void **args, int *consumed)
{
    int na = 0, n = 0; const char *p = str;
    while (*fmt) {
        if (*fmt == ' ' || *fmt == '\t' || *fmt == '\n') { while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++; fmt++; continue; }
        if (*fmt != '%') { if (*p != *fmt) break; p++; fmt++; continue; }
        fmt++;
        int width = 0, skip = 0;
        if (*fmt == '*') { skip = 1; fmt++; }
        while (*fmt >= '0' && *fmt <= '9') width = width * 10 + (*fmt++ - '0');
        while (*fmt == 'l' || *fmt == 'h') fmt++;
        char c = *fmt++;
        if (c != 'c') while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r') p++;
        if (!*p) break;
        if (c == 'd' || c == 'i' || c == 'u' || c == 'x' || c == 'X') {
            int neg = 0, base = (c == 'x' || c == 'X') ? 16 : 10, got = 0; u32 v = 0;
            if (*p == '-') { neg = 1; p++; } else if (*p == '+') p++;
            if (base == 16 && p[0] == '0' && (p[1] == 'x' || p[1] == 'X')) p += 2;
            for (;;) {
                int dgt = (*p >= '0' && *p <= '9') ? *p - '0' : ((*p >= 'a' && *p <= 'f') ? *p - 'a' + 10 : ((*p >= 'A' && *p <= 'F') ? *p - 'A' + 10 : 99));
                if (dgt >= base) break;
                v = v * (u32)base + (u32)dgt; p++; got = 1;
            }
            if (!got) break;
            if (!skip && na < 6) { *(int *)args[na++] = neg ? -(int)v : (int)v; n++; }
        } else if (c == 's') {
            char *o = (!skip && na < 6) ? (char *)args[na++] : 0; int k = 0;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r' && (!width || k < width)) { if (o) o[k] = *p; k++; p++; }
            if (o) { o[k] = 0; n++; }
        } else if (c == 'c') {
            if (!skip && na < 6) { *(char *)args[na++] = *p; n++; }
            p++;
        } else break;
    }
    if (consumed) *consumed = (int)(p - str);
    return n;
}
static int e_sscanf(const char *str, const char *fmt, void *a0, void *a1, void *a2, void *a3, void *a4, void *a5)
{
    void *args[6]; args[0] = a0; args[1] = a1; args[2] = a2; args[3] = a3; args[4] = a4; args[5] = a5;
    return scan_core(str, fmt, args, 0);
}
static int e_ftell(NgFile *f); static int e_fseek(NgFile *f, int off, int whence); static u32 e_fread(void *ptr, u32 size, u32 n, NgFile *f);
static int e_fscanf(NgFile *f, const char *fmt, void *a0, void *a1, void *a2, void *a3, void *a4, void *a5)
{
    void *args[6]; char buf[513]; int pos, got, used = 0, n;
    args[0] = a0; args[1] = a1; args[2] = a2; args[3] = a3; args[4] = a4; args[5] = a5;
    pos = e_ftell(f);
    got = (int)e_fread(buf, 1, 512, f);
    if (got <= 0) return -1;
    buf[got] = 0;
    n = scan_core(buf, fmt, args, &used);
    e_fseek(f, pos + used, 0);
    return n;
}
static int e_fclose(NgFile *f) { if (!f || f->magic != 0x454c4946) return -1; host_fclose(f->fd); f->magic = 0; ng_free(f); return 0; }
static u32 e_fread(void *ptr, u32 size, u32 n, NgFile *f)
{
    if (!f || f->magic != 0x454c4946 || !size || !n) return 0;
    u32 want = size * n; int got = 0; u8 *d = (u8 *)ptr;
    if (f->unget >= 0 && want) { *d++ = (u8)f->unget; f->unget = -1; want--; got = 1; }
    int r = want ? host_fread(f->fd, d, (int)want) : 0;
    if (r < 0) r = 0;
    if ((u32)r < want) f->eof = 1;
    return (u32)(got + r) / size;
}
static u32 e_fwrite(const void *ptr, u32 size, u32 n, NgFile *f)
{
    if (!f || f->magic != 0x454c4946 || !size || !n) return 0;
    int r = host_fwrite(f->fd, ptr, (int)(size * n));
    return r < 0 ? 0 : (u32)r / size;
}
static int e_fseek(NgFile *f, int off, int whence) { if (!f || f->magic != 0x454c4946) return -1; f->eof = 0; f->unget = -1; host_fseek(f->fd, off, whence); return 0; }
static int e_ftell(NgFile *f) { if (!f || f->magic != 0x454c4946) return -1; return host_fseek(f->fd, 0, 1) - (f->unget >= 0 ? 1 : 0); }
static void e_rewind(NgFile *f) { e_fseek(f, 0, 0); }
static int e_feof(NgFile *f) { return f && f->eof; }
static int e_fgetc(NgFile *f) { u8 c; if (e_fread(&c, 1, 1, f) != 1) return -1; return c; }
static int e_ungetc(int c, NgFile *f) { if (f) f->unget = c; return c; }
static char *e_fgets(char *s, int n, NgFile *f)
{
    int i = 0, c;
    while (i < n - 1) { c = e_fgetc(f); if (c < 0) break; s[i++] = (char)c; if (c == 10) break; }
    if (!i) return 0;
    s[i] = 0;
    return s;
}
static int e_fputc(int c, NgFile *f) { u8 b = (u8)c; return e_fwrite(&b, 1, 1, f) == 1 ? c : -1; }
static int e_fputs(const char *s, NgFile *f) { e_fwrite(s, 1, (u32)ng_strlen(s), f); return 0; }
static int e_fflush(NgFile *f) { if (!f || f->magic != 0x454c4946) return 0; return host_fflush(f->fd) < 0 ? -1 : 0; }
static int e_remove(const char *path) { char p[400]; map_utf8(path, p, sizeof(p)); return host_delete(p) ? -1 : 0; }
static int e_sprintf(char *out, const char *fmt, ...) { __builtin_va_list ap; __builtin_va_start(ap, fmt); int n = ng_vsnprintf(out, 1024, fmt, ap); __builtin_va_end(ap); return n; }
static int e_vsprintf(char *out, const char *fmt, void *args) { __builtin_va_list ap; *(void **)&ap = args; return ng_vsnprintf(out, 1024, fmt, ap); }
static int e_printf(const char *fmt, ...) { char b[300]; __builtin_va_list ap; __builtin_va_start(ap, fmt); int n = ng_vsnprintf(b, sizeof(b), fmt, ap); __builtin_va_end(ap); ng_log("printf: %s", b); return n; }
static int e_fprintf(NgFile *f, const char *fmt, ...) { char b[600]; __builtin_va_list ap; __builtin_va_start(ap, fmt); int n = ng_vsnprintf(b, sizeof(b), fmt, ap); __builtin_va_end(ap); e_fwrite(b, 1, (u32)n, f); return n; }
static char *e_strstr(const char *h, const char *n) { int i, j; if (!*n) return (char *)h; for (i = 0; h[i]; i++) { for (j = 0; n[j] && h[i + j] == n[j]; j++) {} if (!n[j]) return (char *)h + i; } return 0; }
static char *e_strncat(char *d, const char *s, u32 n) { char *r = d; while (*d) d++; while (n-- && *s) *d++ = *s++; *d = 0; return r; }
static void *e_memchr(const u8 *s, int c, u32 n) { u32 i; for (i = 0; i < n; i++) if (s[i] == (u8)c) return (void *)(s + i); return 0; }
static int e_stricmp(const char *a, const char *b) { return ng_stricmp(a, b); }
static int e_strnicmp(const char *a, const char *b, u32 n) { u32 i; for (i = 0; i < n; i++) { int x = a[i], y = b[i]; if (x >= 'A' && x <= 'Z') x += 32; if (y >= 'A' && y <= 'Z') y += 32; if (x != y) return x - y; if (!x) break; } return 0; }
static u32 e_time(u32 *t) { u32 lo, hi; host_wall(&lo, &hi); u64 us = ((u64)hi << 32) | lo; u32 sec = (u32)(us / 1000000); if (t) *t = sec; return sec; }
static u32 e_clock(void) { return host_time_ms(); }
static void e_qsort(u8 *base, u32 n, u32 size, int (*cmp)(const void *, const void *))
{
    u32 i, j, k; u8 tmp[256];
    if (size > sizeof(tmp) || n < 2) return;
    for (i = 1; i < n; i++) {                       // insertion sort: stable, fine for the small tables games sort
        ng_memcpy(tmp, base + i * size, size);
        for (j = i; j > 0 && cmp(base + (j - 1) * size, tmp) > 0; j--) ng_memcpy(base + j * size, base + (j - 1) * size, size);
        ng_memcpy(base + j * size, tmp, size);
        (void)k;
    }
}
static void e_exit(int code) { ng_log("exit(%d)", code); ng_state = 3; ng_sched_stop(); ng_exit_all(); }
static void *e_malloc(u32 n) { return ng_alloc(n); }
static void *e_calloc(u32 a, u32 b) { return ng_allocz(a * b); }
static void e_free(void *p) { ng_free(p); }

#define I(n, f) { n, (void *)f, 0 }
const NgImp ng_imps_fs[] = {
    I("Connect__3RFsi", e_RFs_Connect), I("Close__7RFsBase", e_RFsBase_Close),
    I("Open__5RFileR3RFsRC7TDesC16Ui", e_RFile_Open), I("Create__5RFileR3RFsRC7TDesC16Ui", e_RFile_Create), I("Replace__5RFileR3RFsRC7TDesC16Ui", e_RFile_Replace),
    I("Temp__5RFileR3RFsRC7TDesC16Rt4TBuf1i256Ui", e_RFile_Temp),
    I("__9TFileText", e_TFileText_ctor), I("Set__9TFileTextR5RFile", e_TFileText_Set), I("Read__9TFileTextR6TDes16", e_TFileText_Read), I("Read__C5RFileR5TDes8", e_RFile_Read), I("Read__C5RFileR5TDes8i", e_RFile_ReadN), I("Read__C5RFileiR5TDes8", e_RFile_ReadPos), I("Read__C5RFileiR5TDes8i", e_RFile_ReadPosN),
    I("Write__5RFileRC6TDesC8", e_RFile_Write), I("Write__5RFileRC6TDesC8i", e_RFile_WriteN), I("Write__5RFileiRC6TDesC8", e_RFile_WritePos),
    I("Flush__5RFile", e_RFile_Flush), I("Seek__C5RFile5TSeekRi", e_RFile_Seek), I("Size__C5RFileRi", e_RFile_Size), I("SetSize__5RFilei", e_RFile_SetSize),
    I("Delete__3RFsRC7TDesC16", e_RFs_Delete), I("MkDirAll__3RFsRC7TDesC16", e_RFs_MkDirAll), I("MkDir__3RFsRC7TDesC16", e_RFs_MkDir), I("RmDir__3RFsRC7TDesC16", e_RFs_RmDir),
    I("SetSessionPath__3RFsRC7TDesC16", e_RFs_SetSessionPath), I("SessionPath__C3RFsR6TDes16", e_RFs_SessionPath), I("DriveList__C3RFsRt5TBuf81i26", e_RFs_DriveList), I("DefaultPath__C3RFsR6TDes16", e_RFs_SessionPath),
    I("Rename__3RFsRC7TDesC16T1", e_RFs_Rename), I("__9TFindFileR3RFs", e_TFindFile_ctor), I("FindByDir__9TFindFileRC7TDesC16T1", e_TFindFile_FindByDir), I("FindByPath__9TFindFileRC7TDesC16PC7TDesC16", e_TFindFile_FindByPath), I("FindWildByDir__9TFindFileRC7TDesC16T1RP4CDir", e_TFindFile_FindWildByDir), I("FindWildByPath__9TFindFileRC7TDesC16PC7TDesC16RP4CDir", e_TFindFile_FindWildByPath), I("FindWild__9TFindFileRP4CDir", e_TFindFile_FindWild), I("Find__9TFindFile", e_TFindFile_next), I("SetDefaultPath__3RFsRC7TDesC16", e_RFs_SetDefaultPath), I("ReadFileSection__C3RFsRC7TDesC16iR5TDes8i", e_RFs_ReadFileSection), I("Parse__C3RFsRC7TDesC16T1R6TParse", e_RFs_Parse2), I("Parse__C3RFsRC7TDesC16R6TParse", e_RFs_Parse1), I("Replace__3RFsRC7TDesC16T1", e_RFs_Replace), I("Att__C3RFsRC7TDesC16RUi", e_RFs_Att), I("SetAtt__3RFsRC7TDesC16UiUi", e_RFs_SetAtt),
    I("__11TVolumeInfo", e_TVolumeInfo_ctor), I("__6TEntry", e_TEntry_ctor), I("Entry__C3RFsRC7TDesC16R6TEntry", e_RFs_Entry), I("Volume__C3RFsR11TVolumeInfoi", e_RFs_Volume), I("Drive__C3RFsR10TDriveInfoi", e_RFs_Drive),
    I("Count__C4CDir", e_CDir_Count), I("__vc__C4CDiri", e_CDir_at), I("Sort__4CDirUi", e_CDir_Sort),
    I("GetDir__C3RFsRC7TDesC16UiUiRP4CDirT4", e_RFs_GetDir5), I("GetDir__C3RFsRC7TDesC16UiUiRP4CDir", e_RFs_GetDir4),
    I("__6TParse", e_TParse_ctor), I("__9TParsePtrR6TDes16", e_TParsePtr_ctor), I("__10TParsePtrCRC7TDesC16", e_TParsePtrC_ctor), I("Set__6TParseRC7TDesC16PC7TDesC16T2", e_TParse_Set), I("FullName__C10TParseBase", e_TParse_FullName),
    I("DriveAndPath__C10TParseBase", e_TParse_DriveAndPath), I("Drive__C10TParseBase", e_TParse_Drive), I("Path__C10TParseBase", e_TParse_Path),
    I("Name__C10TParseBase", e_TParse_Name), I("Ext__C10TParseBase", e_TParse_Ext), I("NameAndExt__C10TParseBase", e_TParse_NameAndExt),
    I("FileExists__9BaflUtilsRC3RFsRC7TDesC16", e_Bafl_FileExists), I("DeleteFile__9BaflUtilsR3RFsRC7TDesC16Ui", e_Bafl_DeleteFile),
    I("NearestLanguageFile__9BaflUtilsRC3RFsRt4TBuf1i256", e_Bafl_NearestLanguageFile), I("EnsurePathExistsL__9BaflUtilsR3RFsRC7TDesC16", e_Bafl_EnsurePathExists),
    I("__13RResourceFile", e_RRes_ctor), I("OpenL__13RResourceFileR3RFsRC7TDesC16", e_RRes_OpenL), I("Close__13RResourceFile", e_RRes_Close),
    I("ConfirmSignatureL__13RResourceFilei", e_RRes_ConfirmSignatureL), I("ConfirmSignatureL__13RResourceFile", e_RRes_ConfirmSignatureL),
    I("AllocReadL__C13RResourceFilei", e_RRes_AllocReadL), I("AllocReadLC__C13RResourceFilei", e_RRes_AllocReadLC),
    I("OwnsResourceId__C13RResourceFilei", e_RRes_OwnsResourceId), I("Offset__C13RResourceFile", e_RRes_Offset),
    I("SetBuffer__15TResourceReaderPC6TDesC8", e_TRR_SetBuffer), I("ReadInt8__15TResourceReader", e_TRR_ReadInt8), I("ReadUint8__15TResourceReader", e_TRR_ReadUint8),
    I("ReadInt16__15TResourceReader", e_TRR_ReadInt16), I("ReadUint16__15TResourceReader", e_TRR_ReadUint16), I("ReadInt32__15TResourceReader", e_TRR_ReadInt32),
    I("ReadUint32__15TResourceReader", e_TRR_ReadInt32), I("ReadHBufC16L__15TResourceReader", e_TRR_ReadHBufC16L), I("ReadHBufCL__15TResourceReader", e_TRR_ReadHBufC16L),
    I("ReadTPtrC16__15TResourceReader", e_TRR_ReadTPtrC16), I("ReadTPtrC__15TResourceReader", e_TRR_ReadTPtrC16), I("Advance__15TResourceReaderi", e_TRR_Advance),
    I("NewLC__25CCnvCharacterSetConverter", e_Cnv_NewLC), I("NewL__25CCnvCharacterSetConverter", e_Cnv_NewL),
    I("PrepareToConvertToOrFromL__25CCnvCharacterSetConverterUiR3RFs", e_Cnv_PrepareL),
    I("ConvertFromUnicode__C25CCnvCharacterSetConverterR5TDes8RC7TDesC16", e_Cnv_FromUnicode),
    I("ConvertToUnicode__C25CCnvCharacterSetConverterR6TDes16RC6TDesC8Ri", e_Cnv_ToUnicode),
    I("__8RFileBufi", e_RFileBuf_ctor), I("Open__8RFileBufR3RFsRC7TDesC16Ui", e_RFileBuf_Open), I("Replace__8RFileBufR3RFsRC7TDesC16Ui", e_RFileBuf_Replace), I("Close__8RFileBuf", fb_close), I("__16RFileWriteStreamR5RFilei", e_FileW_ctor), I("WriteL__12RWriteStreamRC7TDesC16", e_FileW_WriteDes16), I("WriteL__12RWriteStreamRC6TDesC8", e_FileW_WriteDes8), I("WriteL__12RWriteStreamPCUci", e_FileW_WritePtr), I("CommitL__12RWriteStream", e_FileW_Commit), I("NewLC__9CBufStorei", e_BufStore_NewLC), I("CreateLC__17RStoreWriteStreamR12CStreamStore", e_StoreW_CreateLC), I("WriteInt32L__12RWriteStreaml", e_StoreW_Int32), I("Close__12RWriteStream", e_FileW_Close), I("Release__12RWriteStream", e_FileW_Close), I("FormatL__C5TTimeR6TDes16RC7TDesC16", e_TTime_FormatL), I("fopen", e_fopen), I("sscanf", e_sscanf), I("__errno", e_errno), I("ferror", e_ferror), I("mkdir", e_mkdir), I("fscanf", e_fscanf), I("wfopen", e_wfopen), I("wcslen", e_wcslen), I("mbstowcs", e_mbstowcs), I("wcstombs", e_wcstombs), I("wcscpy", e_wcscpy), I("wcscat", e_wcscat), I("_e32memcpy", e_e32memcpy), I("localtime", e_localtime), I("fclose", e_fclose), I("fread", e_fread), I("fwrite", e_fwrite), I("fseek", e_fseek), I("ftell", e_ftell), I("rewind", e_rewind),
    I("feof", e_feof), I("fgetc", e_fgetc), I("getc", e_fgetc), I("ungetc", e_ungetc), I("fgets", e_fgets), I("fputc", e_fputc), I("putc", e_fputc), I("fputs", e_fputs),
    I("fflush", e_fflush), I("remove", e_remove), I("unlink", e_remove), I("sprintf", e_sprintf), I("vsprintf", e_vsprintf), I("printf", e_printf), I("fprintf", e_fprintf),
    I("strstr", e_strstr), I("strncat", e_strncat), I("memchr", e_memchr), I("stricmp", e_stricmp), I("strcasecmp", e_stricmp), I("strnicmp", e_strnicmp),
    I("strncasecmp", e_strnicmp), I("time", e_time), I("NewL__8CFileManR3RFs", e_CFileMan_NewL), I("NewL__8CFileManR3RFsP12MFileManObserver", e_CFileMan_NewL2), I("Copy__8CFileManRC7TDesC16T1Ui", e_CFileMan_Copy), I("Delete__8CFileManRC7TDesC16Ui", e_CFileMan_Delete), I("Move__8CFileManRC7TDesC16T1Ui", e_CFileMan_Move), I("Rename__8CFileManRC7TDesC16T1Ui", e_CFileMan_Move), I("getenv", e_zero_ptr), I("clock", e_clock), I("qsort", e_qsort), I("exit", e_exit), I("atol", e_atoi),
    I("atoi", e_atoi), I("strcat", e_strcat), I("strncpy", e_strncpy), I("strncmp", e_strncmp), I("memcmp", e_memcmp), I("strchr", e_strchr), I("strrchr", e_strrchr),
    I("tolower", e_tolower), I("isdigit", e_isdigit), I("islower", e_islower), I("isupper", e_isupper), I("isalpha", e_isalpha), I("isalnum", e_isalnum), I("isspace", e_isspace), I("iscntrl", e_iscntrl), I("isprint", e_isprint), I("isgraph", e_isgraph), I("ispunct", e_ispunct), I("isxdigit", e_isxdigit), I("CloseSTDLIB", e_CloseSTDLIB), I("strtok", e_strtok), I("wcscmp", e_wcscmp), I("strdup", e_strdup), I("__stdin", e_stdin), I("__stdout", e_stdout), I("__stderr", e_stderr), I("toupper", e_toupper), I("abs", e_abs), I("realloc", e_realloc), I("rand", e_rand), I("srand", e_srand), I("strlen", e_strlen), I("strcmp", e_strcmp), I("strcpy", e_strcpy), I("malloc", e_malloc), I("calloc", e_calloc), I("free", e_free),
    { 0, 0, 0 }
};
