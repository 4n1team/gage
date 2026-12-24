/* GΔGE game import: find N-Gage games the user put anywhere on the phone and lay them out as <dest>/<Game>/.
 * Sources: a game folder (anywhere, also a memory card dump: System/Apps/<game>), a .zip with such folders, an original .sis.
 * Plain C over stdio/dirent so that the same code runs on the phone (Open C) and on the PC test stand.
 * "Library": the kind of a file is read from its content, not its name; MMC card images (FAT) are read in place;
 * installers the phone itself handles (.sis/.sisx of Symbian 9, Java .jar/.jad) are copied into <library>/packages.
 * Nothing is deleted or moved: sources stay where they are, games are copied (zip/sis: unpacked) into <dest>. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>    /* rmdir */
#include <errno.h>
#include <zlib.h>      /* the phone: Open C libz.dll */
#include "ngimport.h"

#define MAXP 512
static ngi_log_fn g_log; static void *g_ctx;
static void say(const char *fmt, const char *a, const char *b)
{
    char m[1024]; snprintf(m, sizeof m, fmt, a ? a : "", b ? b : "");
    if (g_log) g_log(g_ctx, m);
}
static unsigned u16le(const unsigned char *p) { return p[0] | (p[1] << 8); }
static unsigned u32le(const unsigned char *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
static int is_dir(const char *p) { struct stat st; return stat(p, &st) == 0 && S_ISDIR(st.st_mode); }
static long fsize(const char *p) { struct stat st; return stat(p, &st) == 0 ? (long)st.st_size : -1; }
static int ends_with(const char *s, const char *suf) { size_t a = strlen(s), b = strlen(suf); return a >= b && !strcasecmp_ngi(s + a - b, suf); }
int strcasecmp_ngi(const char *a, const char *b) { while (*a && *b) { int d = tolower((unsigned char)*a) - tolower((unsigned char)*b); if (d) return d; a++; b++; } return (unsigned char)*a - (unsigned char)*b; }
static void mkdirs(const char *path)
{
    char t[MAXP]; size_t i; snprintf(t, sizeof t, "%s", path);
    for (i = 3; t[i]; i++) if (t[i] == '/') { t[i] = 0; mkdir(t, 0777); t[i] = '/'; }
    mkdir(t, 0777);
}
/* ------------------------------------------------------------------ 0.0.12: where the library is; why a copy failed, in plain words */
static const char *const LIB[] = { "E:", "F:", "C:/Data", 0 };                     /* mass memory or card, second card, phone memory */
const char *ngi_library(void)
{
    static char p[MAXP]; int i;
    if (p[0]) return p;
    for (i = 0; LIB[i]; i++) {
        char root[16]; snprintf(root, sizeof root, "%s/", LIB[i]);
        if (LIB[i + 1] && !is_dir(root)) continue;                                  /* no such drive */
        snprintf(p, sizeof p, "%s/GAGE/games", LIB[i]); mkdirs(p);
        if (is_dir(p)) break;                                                       /* a card that cannot be written: the next drive */
    }
    return p;
}
const char *ngi_games_dir(int i)                                                    /* every place that is searched for games, 0 at the end */
{
    static const char *const d[] = { "E:/GAGE/games", "F:/GAGE/games", "C:/Data/GAGE/games", "C:/GAGE/games", 0 };
    return d[i];
}
static const char *const INBOX[] = { "E:/GAGE/inbox", "F:/GAGE/inbox", "C:/Data/GAGE/inbox", "C:/GAGE/inbox", 0 };   /* the last one: the installer's, when the app goes to C: */
static ngi_free_fn g_free;
void ngi_set_free(ngi_free_fn f) { g_free = f; }
enum { W_NONE, W_SPACE, W_WRITE, W_RAM };
static int g_why;
static void why_write(const char *path) { const int e = errno; if (g_why) return; g_why = (e == ENOSPC || (g_free && g_free(path) >= 0 && g_free(path) < 256 * 1024)) ? W_SPACE : W_WRITE; }
static void drive_of(const char *p, char *o, size_t n) { snprintf(o, n, "%.2s", p); }
/* what the user reads on the screen; what = the file, dest = where it had to go */
static void say_fail(const char *what, const char *dest)
{
    char d[8]; drive_of(dest, d, sizeof d);
    if (g_why == W_SPACE) say("Not enough free space on drive %s for '%s'. Free some space and start again.", d, what);
    else if (g_why == W_WRITE) say("'%s' could not be saved to %s. Is the memory card locked or removed?", what, dest);
    else if (g_why == W_RAM) say("The phone has not enough free RAM to unpack '%s'. Close other apps and start again.", what, 0);
    else say("'%s' is damaged or was not downloaded completely. Copy it to the phone again.", what, 0);
}
/* checked before the first file is written, so that a full memory does not leave half a game */
static int fits(const char *dest, double need, const char *what)
{
    double fr = g_free ? g_free(dest) : -1; char d[8], m[64];
    if (fr < 0 || fr >= need + 512 * 1024) return 1;
    drive_of(dest, d, sizeof d); snprintf(m, sizeof m, "%s (%d MB needed, %d MB free)", d, (int)(need / 1048576) + 1, (int)(fr / 1048576));
    say("Not enough free space on drive %s for '%s'. Free some space and start again.", m, what); return 0;
}
static void slashes(char *s) { for (; *s; s++) if (*s == '\\') *s = '/'; }
static const char *base_name(const char *p) { const char *s = strrchr(p, '/'); return s ? s + 1 : p; }
/* a ".." component would let a name from an archive leave the game's folder */
static int has_dotdot(const char *p)
{
    for (;;) { if (p[0] == '.' && p[1] == '.' && (!p[2] || p[2] == '/')) return 1; p = strchr(p, '/'); if (!p) return 0; p++; }
}

/* An S60v1 application: UID1 0x10000079 (DLL), UID2 0x100039CE (application). Returns UID3 or 0. */
static unsigned app_uid_mem(const unsigned char *b, long n) { return n >= 12 && u32le(b) == 0x10000079 && u32le(b + 4) == 0x100039CE ? u32le(b + 8) : 0; }
static unsigned app_uid(const char *path)
{
    unsigned char b[12]; FILE *f = fopen(path, "rb"); unsigned r = 0;
    if (f) { if (fread(b, 1, 12, f) == 12) r = app_uid_mem(b, 12); fclose(f); }
    return r;
}
/* games of one publisher ship a second program (GSBAPP.APP, the network lobby) next to their own */
static int skip_app(const char *name) { return !strcasecmp_ngi(name, "gsbapp.app"); }

static int write_file(const char *path, const unsigned char *d, long n)
{
    char dir[MAXP]; FILE *f; snprintf(dir, sizeof dir, "%s", path);
    { char *s = strrchr(dir, '/'); if (s) { *s = 0; mkdirs(dir); } }
    errno = 0; f = fopen(path, "wb"); if (!f) { why_write(path); return -1; }
    if (n && fwrite(d, 1, (size_t)n, f) != (size_t)n) { why_write(path); fclose(f); return -1; }
    if (fclose(f)) { why_write(path); return -1; }
    return 0;
}
static int copy_file(const char *src, const char *dst)
{
    FILE *a = fopen(src, "rb"), *b; char dir[MAXP]; static unsigned char buf[65536]; size_t n; int bad = 0;
    if (!a) return -1;
    snprintf(dir, sizeof dir, "%s", dst); { char *s = strrchr(dir, '/'); if (s) { *s = 0; mkdirs(dir); } }
    errno = 0; b = fopen(dst, "wb"); if (!b) { why_write(dst); fclose(a); return -1; }
    while ((n = fread(buf, 1, sizeof buf, a)) > 0) if (fwrite(buf, 1, n, b) != n) { why_write(dst); bad = 1; break; }
    fclose(a); if (fclose(b)) { why_write(dst); bad = 1; }
    return bad ? -1 : 0;
}
static int copy_tree(const char *src, const char *dst, int depth)
{
    DIR *d = opendir(src); struct dirent *e; int bad = 0;
    if (!d) return -1;
    mkdirs(dst);
    while ((e = readdir(d)) != NULL) {
        char s[MAXP], t[MAXP];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(s, sizeof s, "%s/%s", src, e->d_name); snprintf(t, sizeof t, "%s/%s", dst, e->d_name);
        if (is_dir(s)) { if (depth < 6) bad |= copy_tree(s, t, depth + 1); }
        else bad |= copy_file(s, t);
    }
    closedir(d);
    return bad;
}

static double tree_size(const char *src, int depth)
{
    DIR *d = opendir(src); struct dirent *e; double t = 0;
    if (!d) return 0;
    while ((e = readdir(d)) != NULL) {
        char s[MAXP];
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        snprintf(s, sizeof s, "%s/%s", src, e->d_name);
        if (is_dir(s)) { if (depth < 6) t += tree_size(s, depth + 1); } else { long n = fsize(s); if (n > 0) t += n; }
    }
    closedir(d); return t;
}
/* the folder name a game gets in <dest>: the .app's name without extension (the same as the game's own folder on the N-Gage) */
static void game_folder(const char *dest, const char *appname, char *out, size_t n)
{
    char b[128]; size_t i; snprintf(b, sizeof b, "%s", appname);
    { char *dot = strrchr(b, '.'); if (dot) *dot = 0; }
    for (i = 0; b[i]; i++) if (!isalnum((unsigned char)b[i]) && b[i] != '_' && b[i] != '-') b[i] = '_';
    snprintf(out, n, "%s/%s", dest, b);
}
/* already there: some <dest>/<folder>/ holds an .app of this name and size (games copied by hand keep their own folder names) */
static unsigned file_crc(const char *path)
{
    static unsigned char b[32768]; FILE *f = fopen(path, "rb"); uLong c = crc32(0L, Z_NULL, 0); size_t n;
    if (!f) return 0;
    while ((n = fread(b, 1, sizeof b, f)) > 0) c = crc32(c, b, (uInt)n);
    fclose(f); return (unsigned)c;
}
static int already_in(const char *dest, const char *appname, long size, unsigned crc)   /* crc 0 = name and size are enough */
{
    DIR *d = opendir(dest), *g; struct dirent *e, *f; int hit = 0;
    if (!d) return 0;
    while (!hit && (e = readdir(d)) != NULL) {
        char p[MAXP];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dest, e->d_name);
        if (!(g = opendir(p))) continue;
        while ((f = readdir(g)) != NULL) if (!strcasecmp_ngi(f->d_name, appname)) { char q[MAXP]; snprintf(q, sizeof q, "%s/%s", p, f->d_name); hit = fsize(q) == size && (!crc || file_crc(q) == crc); break; }
        closedir(g);
    }
    closedir(d);
    return hit;
}

/* the games of every drive are listed, so a copy on another drive counts too */
static int already(const char *dest, const char *appname, long size, unsigned crc)
{
    int i; const char *g;
    if (already_in(dest, appname, size, crc)) return 1;
    for (i = 0; (g = ngi_games_dir(i)) != NULL; i++) if (strcasecmp_ngi(g, dest) && already_in(g, appname, size, crc)) return 1;
    return 0;
}

/* ------------------------------------------------------------------ zip (stored and deflate) */
static int inflate_raw(const unsigned char *src, unsigned long sn, unsigned char *dst, unsigned long dn)
{
    z_stream z; int r; memset(&z, 0, sizeof z);
    if (inflateInit2(&z, -15) != Z_OK) return -1;
    z.next_in = (Bytef *)src; z.avail_in = sn; z.next_out = dst; z.avail_out = dn;
    r = inflate(&z, Z_FINISH); inflateEnd(&z);
    return (r == Z_STREAM_END && z.total_out == dn) ? 0 : -1;
}
static int inflate_zlib(const unsigned char *src, unsigned long sn, unsigned char *dst, unsigned long dn)
{
    z_stream z; int r; memset(&z, 0, sizeof z);
    if (inflateInit(&z) != Z_OK) return -1;
    z.next_in = (Bytef *)src; z.avail_in = sn; z.next_out = dst; z.avail_out = dn;
    r = inflate(&z, Z_FINISH); inflateEnd(&z);
    return (r == Z_STREAM_END && z.total_out == dn) ? 0 : -1;
}
typedef struct { char name[MAXP]; unsigned method, csize, usize, local, crc; } ZEnt;
static ZEnt *zip_dir(FILE *f, int *count)
{
    unsigned char t[22], *cd = 0; long sz, pos; unsigned n, cdsize, cdoff, i, o = 0; ZEnt *v;
    fseek(f, 0, SEEK_END); sz = ftell(f); *count = 0;
    for (pos = sz - 22; pos >= 0 && pos >= sz - 22 - 65535; pos--) {          /* end of central directory */
        fseek(f, pos, SEEK_SET); if (fread(t, 1, 22, f) != 22) return 0;
        if (u32le(t) == 0x06054b50) break;
    }
    if (pos < 0 || pos < sz - 22 - 65535) return 0;
    n = u16le(t + 10); cdsize = u32le(t + 12); cdoff = u32le(t + 16);
    if ((long)cdoff + (long)cdsize > sz || n == 0) return 0;
    cd = (unsigned char *)malloc(cdsize); v = (ZEnt *)calloc(n, sizeof(ZEnt));
    if (!cd || !v) { free(cd); free(v); return 0; }
    fseek(f, cdoff, SEEK_SET);
    if (fread(cd, 1, cdsize, f) != cdsize) { free(cd); free(v); return 0; }
    for (i = 0; i < n && o + 46 <= cdsize && u32le(cd + o) == 0x02014b50; i++) {
        unsigned nl = u16le(cd + o + 28), el = u16le(cd + o + 30), cl = u16le(cd + o + 32);
        v[i].method = u16le(cd + o + 10); v[i].crc = u32le(cd + o + 16); v[i].csize = u32le(cd + o + 20); v[i].usize = u32le(cd + o + 24); v[i].local = u32le(cd + o + 42);
        if (nl >= MAXP) nl = MAXP - 1;
        memcpy(v[i].name, cd + o + 46, nl); v[i].name[nl] = 0; slashes(v[i].name);
        if (has_dotdot(v[i].name)) v[i].name[0] = 0;          /* unsafe name: the entry is ignored */
        o += 46 + nl + el + cl;
    }
    free(cd); *count = (int)i; return v;
}
static unsigned char *zip_read(FILE *f, const ZEnt *e)
{
    unsigned char h[30], *c, *u; long off;
    if (e->usize > 64u * 1024 * 1024 || e->csize > 64u * 1024 * 1024) return 0;
    fseek(f, e->local, SEEK_SET); if (fread(h, 1, 30, f) != 30 || u32le(h) != 0x04034b50) return 0;
    off = (long)e->local + 30 + u16le(h + 26) + u16le(h + 28);
    c = (unsigned char *)malloc(e->csize + 1); u = (unsigned char *)malloc(e->usize + 1);
    if (!c || !u) { g_why = W_RAM; free(c); free(u); return 0; }
    fseek(f, off, SEEK_SET);
    if (fread(c, 1, e->csize, f) != e->csize) { free(c); free(u); return 0; }
    if (e->method == 0 && e->csize == e->usize) memcpy(u, c, e->usize);
    else if (e->method != 8 || inflate_raw(c, e->csize, u, e->usize)) { free(c); free(u); return 0; }
    free(c); return u;
}
static int import_sis(const char *path, const char *dest, ngi_stats *st);
static int import_zip(const char *path, const char *dest, ngi_stats *st);

/* ------------------------------------------------------------------ what a file is: by its first bytes, the name only for .jad (plain text) */
enum { K_NONE, K_ZIP, K_JAR, K_SIS, K_PKG, K_JAD, K_IMAGE, K_PACKED };
static int zip_is_midlet(const char *path)
{
    FILE *f = fopen(path, "rb"); int n = 0, i, hit = 0; ZEnt *v;
    if (!f) return 0;
    v = zip_dir(f, &n);
    for (i = 0; v && i < n; i++) if (!strcasecmp_ngi(v[i].name, "META-INF/MANIFEST.MF") && v[i].usize < 65536) {
        unsigned char *d = zip_read(f, &v[i]);
        if (d) { d[v[i].usize] = 0; hit = strstr((char *)d, "MIDlet-") != 0; free(d); }
        break; }
    free(v); fclose(f); return hit;
}
static int is_fat_boot(const unsigned char *b)
{
    unsigned bps = u16le(b + 11), spc = b[13];
    return b[510] == 0x55 && b[511] == 0xAA && (b[0] == 0xEB || b[0] == 0xE9) && (bps == 512 || bps == 1024 || bps == 2048)
        && spc && !(spc & (spc - 1)) && u16le(b + 14) && b[16] >= 1 && b[16] <= 2;
}
/* offset of the FAT volume inside a card image (bare volume or first partition of an MBR), -1 = not an image */
static long image_base(FILE *f)
{
    unsigned char m[512], b[512]; int i;
    fseek(f, 0, SEEK_SET); if (fread(m, 1, 512, f) != 512) return -1;
    if (is_fat_boot(m)) return 0;
    if (m[510] != 0x55 || m[511] != 0xAA) return -1;
    for (i = 0; i < 4; i++) {
        const unsigned char *p = m + 446 + 16 * i; unsigned lba = u32le(p + 8);
        if (!p[4] || !lba || lba > 0x3FFFFF) continue;
        fseek(f, (long)lba * 512, SEEK_SET); if (fread(b, 1, 512, f) == 512 && is_fat_boot(b)) return (long)lba * 512;
    }
    return -1;
}
static int sniff(const char *path)
{
    unsigned char h[16]; FILE *f = fopen(path, "rb"); size_t n; int k = K_NONE;
    if (!f) return K_NONE;
    n = fread(h, 1, sizeof h, f);
    if (n >= 4 && u32le(h) == 0x04034b50) k = K_ZIP;
    else if (n >= 16 && u32le(h) == 0x10201A7A) k = K_PKG;                              /* Symbian 9 installer */
    else if (n >= 16 && u32le(h + 8) == 0x10000419 && u32le(h + 4) == 0x10201A7A) k = K_PKG;
    else if (n >= 16 && u32le(h + 8) == 0x10000419 && (u32le(h + 4) == 0x1000006D || u32le(h + 4) == 0x10003A12)) k = K_SIS;
    else if (n >= 7 && (!memcmp(h, "Rar!\x1a\x07", 6) || !memcmp(h, "7z\xbc\xaf\x27\x1c", 6))) k = K_PACKED;
    else if (ends_with(path, ".jad")) k = K_JAD;
    else if (image_base(f) >= 0) k = K_IMAGE;
    fclose(f);
    if (k == K_ZIP && zip_is_midlet(path)) k = K_JAR;
    return k;
}
/* the library's packages folder: next to "games"; the whole-memory search (dest elsewhere) does not collect installers */
static int packages_dir(const char *dest, char *out, size_t n)
{
    size_t l = strlen(dest);
    if (l < 6 || strcasecmp_ngi(dest + l - 6, "/games")) return 0;
    snprintf(out, n, "%.*s/packages", (int)(l - 6), dest); return 1;
}
static int keep_package(const char *path, const char *dest, ngi_stats *st, const char *what)
{
    char dir[MAXP], out[MAXP], stem[MAXP]; const char *bn = base_name(path), *dot = strrchr(bn, '.'); int k;
    if (!packages_dir(dest, dir, sizeof dir)) { st->foreign++; return 0; }
    mkdirs(dir);
    snprintf(stem, sizeof stem, "%.*s", dot ? (int)(dot - bn) : (int)strlen(bn), bn);
    snprintf(out, sizeof out, "%s/%s", dir, bn);
    for (k = 2; k < 20 && fsize(out) >= 0; k++) {
        if (fsize(out) == fsize(path) && file_crc(out) == file_crc(path)) { st->known++; return 0; }
        snprintf(out, sizeof out, "%s/%s_%d%s", dir, stem, k, dot ? dot : "");
    }
    g_why = W_NONE; if (!fits(dest, (double)fsize(path), bn)) { st->broken++; return 0; }
    if (copy_file(path, out)) { remove(out); say_fail(bn, dir); st->broken++; return 0; }
    say("'%s': %s, kept in the library's packages folder", bn, what); st->packages++;
    return 1;
}

/* ------------------------------------------------------------------ MMC card image: FAT12/16/32, read only */
typedef struct { FILE *f; long base, fat_off, data_off, root_off; unsigned bps, spc, rootents, rootclus, nclus, bits; unsigned char *fat; unsigned fatbytes; } Fat;
typedef struct { char name[256]; unsigned attr, clus, size; } FEnt;
static unsigned fat_next(const Fat *v, unsigned c)
{
    unsigned o, x;
    if (v->bits == 32) { o = c * 4; if (o + 4 > v->fatbytes) return 0; x = u32le(v->fat + o) & 0x0FFFFFFF; return x >= 0x0FFFFFF7 ? 0 : x; }
    if (v->bits == 16) { o = c * 2; if (o + 2 > v->fatbytes) return 0; x = u16le(v->fat + o); return x >= 0xFFF7 ? 0 : x; }
    o = c + c / 2; if (o + 2 > v->fatbytes) return 0; x = u16le(v->fat + o); x = (c & 1) ? x >> 4 : x & 0xFFF; return x >= 0xFF7 ? 0 : x;
}
static int fat_open(Fat *v, FILE *f)
{
    unsigned char b[512]; unsigned res, nf, fsz, total, rootsec;
    memset(v, 0, sizeof *v); v->f = f; v->base = image_base(f);
    if (v->base < 0) return 0;
    fseek(f, v->base, SEEK_SET); if (fread(b, 1, 512, f) != 512) return 0;
    v->bps = u16le(b + 11); v->spc = b[13]; res = u16le(b + 14); nf = b[16]; v->rootents = u16le(b + 17);
    total = u16le(b + 19) ? u16le(b + 19) : u32le(b + 32); fsz = u16le(b + 22) ? u16le(b + 22) : u32le(b + 36);
    rootsec = (v->rootents * 32 + v->bps - 1) / v->bps;
    if (!fsz || fsz > 32768 || total <= res + nf * fsz + rootsec) return 0;
    v->nclus = (total - res - nf * fsz - rootsec) / v->spc;
    v->bits = v->nclus < 4085 ? 12 : v->nclus < 65525 ? 16 : 32;
    v->fat_off = v->base + (long)res * v->bps; v->root_off = v->fat_off + (long)nf * fsz * v->bps; v->data_off = v->root_off + (long)rootsec * v->bps;
    v->rootclus = v->bits == 32 ? u32le(b + 44) : 0;
    v->fatbytes = fsz * v->bps; v->fat = (unsigned char *)malloc(v->fatbytes);
    if (!v->fat) return 0;
    fseek(f, v->fat_off, SEEK_SET); if (fread(v->fat, 1, v->fatbytes, f) != v->fatbytes) { free(v->fat); return 0; }
    return 1;
}
static int fat_read_clus(const Fat *v, unsigned c, unsigned char *buf, unsigned n)
{
    if (c < 2 || c >= v->nclus + 2) return 0;
    if (fseek(v->f, v->data_off + (long)(c - 2) * v->spc * v->bps, SEEK_SET)) return 0;
    return fread(buf, 1, n, v->f) == n;
}
/* entries of a directory (clus 0 = the root); *count entries, caller frees */
static FEnt *fat_dir(const Fat *v, unsigned clus, int *count)
{
    unsigned csz = v->spc * v->bps, len = 0, i, guard = 0; unsigned char *raw = 0; FEnt *out; int n = 0, k; unsigned short lfn[261]; int havel = 0;
    *count = 0;
    if (!clus && v->bits != 32) {
        len = v->rootents * 32; raw = (unsigned char *)malloc(len + 1); if (!raw) return 0;
        fseek(v->f, v->root_off, SEEK_SET); if (fread(raw, 1, len, v->f) != len) { free(raw); return 0; }
    } else {
        unsigned c = clus ? clus : v->rootclus;
        for (; c && guard < 512; c = fat_next(v, c), guard++) {
            unsigned char *r = (unsigned char *)realloc(raw, len + csz); if (!r) break; raw = r;
            if (!fat_read_clus(v, c, raw + len, csz)) break; len += csz; }
        if (!len) { free(raw); return 0; }
    }
    out = (FEnt *)calloc(len / 32 + 1, sizeof *out); if (!out) { free(raw); return 0; }
    memset(lfn, 0, sizeof lfn);
    for (i = 0; i + 32 <= len; i += 32) {
        const unsigned char *e = raw + i; FEnt *o = &out[n];
        if (!e[0]) break;
        if (e[0] == 0xE5) { havel = 0; continue; }
        if ((e[11] & 0x3F) == 0x0F) {                                                   /* long name part */
            static const int at[13] = { 1, 3, 5, 7, 9, 14, 16, 18, 20, 22, 24, 28, 30 }; int seq = e[0] & 0x1F;
            if (e[0] & 0x40) { memset(lfn, 0, sizeof lfn); havel = 1; }
            if (seq >= 1 && seq <= 20) for (k = 0; k < 13; k++) lfn[(seq - 1) * 13 + k] = (unsigned short)u16le(e + at[k]);
            continue; }
        if (e[11] & 0x08) { havel = 0; continue; }
        if (havel && lfn[0]) { for (k = 0; k < 255 && lfn[k] && lfn[k] != 0xFFFF; k++) o->name[k] = lfn[k] < 128 ? (char)lfn[k] : '_'; o->name[k] = 0; }
        else { int p = 0; for (k = 0; k < 8 && e[k] != ' '; k++) o->name[p++] = (char)tolower(e[k]);
               if (e[8] != ' ') { o->name[p++] = '.'; for (k = 8; k < 11 && e[k] != ' '; k++) o->name[p++] = (char)tolower(e[k]); } o->name[p] = 0; }
        havel = 0;
        if (!strcmp(o->name, ".") || !strcmp(o->name, "..") || strchr(o->name, '/') || strchr(o->name, '\\') || strchr(o->name, ':')) continue;
        o->attr = e[11]; o->clus = u16le(e + 26) | (v->bits == 32 ? u16le(e + 20) << 16 : 0); o->size = u32le(e + 28);
        n++;
    }
    free(raw); *count = n; return out;
}
static int fat_extract(const Fat *v, const FEnt *e, const char *out)
{
    unsigned csz = v->spc * v->bps, left = e->size, c = e->clus, guard = 0; unsigned char *b = (unsigned char *)malloc(csz); FILE *o; int bad = 0;
    if (!b) return -1;
    { char dir[MAXP]; char *s; snprintf(dir, sizeof dir, "%s", out); s = strrchr(dir, '/'); if (s) { *s = 0; mkdirs(dir); } }
    errno = 0; o = fopen(out, "wb"); if (!o) { why_write(out); free(b); return -1; }
    while (left && guard++ <= v->nclus) {
        unsigned n = left < csz ? left : csz;
        if (!fat_read_clus(v, c, b, n)) break;
        if (fwrite(b, 1, n, o) != n) { why_write(out); break; }
        left -= n; c = fat_next(v, c); }
    if (left) bad = -1;
    if (fclose(o)) { why_write(out); bad = -1; }
    free(b); return bad;
}
static int fat_copy_tree(const Fat *v, unsigned clus, const char *dst, const char *last, int depth)
{
    int n, i, bad = 0; FEnt *e = fat_dir(v, clus, &n);
    if (!e) return 1;
    for (i = 0; i < n; i++) {
        char t[MAXP]; snprintf(t, sizeof t, "%s/%s", dst, e[i].name);
        if (e[i].attr & 0x10) { if (depth < 6) bad |= fat_copy_tree(v, e[i].clus, t, 0, depth + 1); }
        else if (!last || strcasecmp_ngi(e[i].name, last)) bad |= fat_extract(v, &e[i], t) != 0;
    }
    free(e); return bad;
}
static void fat_walk(const Fat *v, unsigned clus, const char *dest, int depth, const char *image, ngi_stats *st)
{
    int n, i, app = -1; FEnt *e = fat_dir(v, clus, &n);
    if (!e) return;
    for (i = 0; i < n && app < 0; i++) if (!(e[i].attr & 0x10) && ends_with(e[i].name, ".app") && !skip_app(e[i].name)) app = i;
    if (app >= 0) {
        char tmp[MAXP], gdir[MAXP], q[MAXP]; unsigned crc; int k;
        g_why = W_NONE; mkdirs(dest); snprintf(tmp, sizeof tmp, "%s/.ngi_app", dest);
        if (fat_extract(v, &e[app], tmp)) { say_fail(image, dest); st->broken++; }
        else if (!app_uid(tmp)) { say("'%s': %s is not an N-Gage game", image, e[app].name); st->foreign++; }
        else if (already(dest, e[app].name, (long)e[app].size, crc = file_crc(tmp))) st->known++;
        else {
            game_folder(dest, e[app].name, gdir, sizeof gdir);
            { char base[MAXP]; snprintf(base, sizeof base, "%s", gdir);
              for (k = 2; k < 10; k++) { snprintf(q, sizeof q, "%s/%s", gdir, e[app].name); if (fsize(q) < 0 || (fsize(q) == (long)e[app].size && file_crc(q) == crc)) break; snprintf(gdir, sizeof gdir, "%s_%d", base, k); } }
            snprintf(q, sizeof q, "%s/%s", gdir, e[app].name);
            if (fat_copy_tree(v, clus, gdir, e[app].name, 0) || fat_extract(v, &e[app], q)) { if (g_why) remove(q); say_fail(image, dest); st->broken++; }
            else { say("added %s from %s", e[app].name, image); st->added++; }
        }
        remove(tmp);
    } else if (depth < 6) for (i = 0; i < n; i++) if (e[i].attr & 0x10) fat_walk(v, e[i].clus, dest, depth + 1, image, st);
    free(e);
}
static int import_image(const char *path, const char *dest, ngi_stats *st)
{
    FILE *f = fopen(path, "rb"); Fat v; int before = st->added;
    if (!f) return 0;
    if (!fat_open(&v, f)) { say("'%s': this card image cannot be read", base_name(path), 0); st->broken++; fclose(f); return 0; }
    fat_walk(&v, 0, dest, 0, base_name(path), st);
    free(v.fat); fclose(f);
    return st->added - before;
}
/* one file, whatever it is called; returns 0 = not ours (said nothing) */
static int import_any(const char *path, const char *dest, ngi_stats *st)
{
    switch (sniff(path)) {
    case K_ZIP: import_zip(path, dest, st); return 1;
    case K_SIS: import_sis(path, dest, st); return 1;
    case K_IMAGE: import_image(path, dest, st); return 1;
    case K_PKG: keep_package(path, dest, st, "a Symbian installer, the phone installs it"); return 1;
    case K_JAR: case K_JAD: keep_package(path, dest, st, "a Java game, the phone installs it"); return 1;
    case K_PACKED: say("'%s': unpack this archive on a computer and copy the folder here", base_name(path), 0); st->foreign++; return 1;
    }
    return 0;
}

static int import_zip(const char *path, const char *dest, ngi_stats *st)
{
    FILE *f = fopen(path, "rb"); int n = 0, i, j, added = 0; ZEnt *v;
    /* our own game, put into the inbox by the installer: unpacked over its folder once, then the zip is removed, so a game the user deletes stays deleted */
    const int bundled = !strcasecmp_ngi(base_name(path), "BrickAttack.zip") && strstr(path, "inbox") != NULL; const int broken0 = st->broken;
    if (!f) return 0;
    v = zip_dir(f, &n);
    if (!v) { g_why = W_NONE; say_fail(base_name(path), dest); st->broken++; fclose(f); return 0; }
    { static int depth = 0;                                               /* what is inside the archive: another zip, an installer, a Java game, a card image */
      if (depth < 3) for (i = 0; i < n; i++) {
        static const char *const ext[] = { ".zip", ".sis", ".sisx", ".jar", ".jad", ".img", ".mmc", ".bin", 0 }; int x; const char *bn = base_name(v[i].name);
        for (x = 0; ext[x] && !ends_with(bn, ext[x]); x++) {}
        if (!ext[x] || (x == 7 && v[i].usize < 4u * 1024 * 1024)) continue;      /* small .bin files are game data */
        { unsigned char *d; char dir[MAXP], tmp[MAXP]; g_why = W_NONE; if (!fits(dest, (double)v[i].usize, base_name(path))) { st->broken++; continue; } d = zip_read(f, &v[i]);
          if (!d) { say_fail(base_name(path), dest); st->broken++; continue; }
          snprintf(dir, sizeof dir, "%s/.ngi_inner%d", dest, depth); snprintf(tmp, sizeof tmp, "%s/%s", dir, bn);
          if (!write_file(tmp, d, (long)v[i].usize)) { int before = st->added; depth++; import_any(tmp, dest, st); depth--; added += st->added - before; }
          else { say_fail(base_name(path), dest); st->broken++; }
          remove(tmp); rmdir(dir); free(d); } } }
    for (i = 0; i < n; i++) {                                             /* every .app inside is one game; its folder is the game */
        const char *bn = base_name(v[i].name); unsigned char *d; unsigned uid; char pre[MAXP], gdir[MAXP];
        size_t pl;
        if (!ends_with(v[i].name, ".app") || skip_app(bn)) continue;
        if (!bundled && already(dest, bn, (long)v[i].usize, v[i].crc)) { st->known++; continue; }
        g_why = W_NONE; d = zip_read(f, &v[i]);
        if (!d) { say_fail(base_name(path), dest); st->broken++; continue; }
        uid = app_uid_mem(d, (long)v[i].usize);
        if (!uid) { free(d); say("'%s': %s is not an N-Gage game", base_name(path), bn); st->foreign++; continue; }
        snprintf(pre, sizeof pre, "%s", v[i].name); pl = bn - v[i].name; pre[pl] = 0;   /* "folder/" of the .app */
        { double need = 0; for (j = 0; j < n; j++) if (!strncmp(v[j].name, pre, pl)) need += v[j].usize;
          if (!fits(dest, need, base_name(path))) { free(d); st->broken++; continue; } }
        game_folder(dest, bn, gdir, sizeof gdir);
        { char q[MAXP], base[MAXP]; int k; snprintf(base, sizeof base, "%s", gdir);          /* another version of a game with the same file name gets its own folder */
          for (k = 2; !bundled && k < 10; k++) {   /* the game that ships with the app is updated in its own folder: saves stay */ snprintf(q, sizeof q, "%s/%s", gdir, bn); if (fsize(q) < 0 || (fsize(q) == (long)v[i].usize && file_crc(q) == v[i].crc)) break; snprintf(gdir, sizeof gdir, "%s_%d", base, k); } }
        { int bad = 0;
          for (j = 0; j < n; j++) {
            char out[MAXP]; unsigned char *x;
            if (j == i || strncmp(v[j].name, pre, pl) || !v[j].name[pl] || v[j].name[strlen(v[j].name) - 1] == '/') continue;
            snprintf(out, sizeof out, "%s/%s", gdir, v[j].name + pl);
            x = zip_read(f, &v[j]);
            if (!x || write_file(out, x, (long)v[j].usize)) bad = 1;
            if (x) free(x);
          }
          if (!bad) { char out[MAXP]; snprintf(out, sizeof out, "%s/%s", gdir, v[i].name + pl);   /* the .app last: its presence means the game is complete */
            if (write_file(out, d, (long)v[i].usize)) { bad = 1; remove(out); } }
          if (bad) { say_fail(base_name(path), dest); st->broken++; }
          else { say("added %s from %s", bn, base_name(path)); st->added++; added++; } }
        free(d);
    }
    free(v); fclose(f);
    if (bundled && st->broken == broken0) remove(path);
    return added;
}

/* ------------------------------------------------------------------ original .sis (EPOC 6 / S60v1 installation file) */
static int import_sis(const char *path, const char *dest, ngi_stats *st)
{
    FILE *f = fopen(path, "rb"); long sz; unsigned char *b; unsigned nfiles, nlangs, opts, fptr, i, o; int added = 0;
    char appname[128] = "", appdir[MAXP] = "", gdir[MAXP]; unsigned appsize = 0;
    if (!f) return 0;
    fseek(f, 0, SEEK_END); sz = ftell(f); fseek(f, 0, SEEK_SET);
    if (sz < 0x64 || sz > 96L * 1024 * 1024) { fclose(f); return 0; }
    g_why = W_NONE; b = (unsigned char *)malloc(sz); if (!b) { g_why = W_RAM; say_fail(base_name(path), dest); st->broken++; fclose(f); return 0; }
    if (fread(b, 1, sz, f) != (size_t)sz) { free(b); fclose(f); return 0; }
    fclose(f);
    if (u32le(b + 4) == 0x10201A7A) { say("'%s' is a newer Symbian installer, not an N-Gage game", base_name(path), 0); st->foreign++; free(b); return 0; }
    if ((u32le(b + 4) != 0x1000006D && u32le(b + 4) != 0x10003A12) || u32le(b + 8) != 0x10000419) { free(b); return 0; }
    nlangs = u16le(b + 18); nfiles = u16le(b + 20); opts = u16le(b + 0x24); fptr = u32le(b + 0x34);
    if (!nlangs) nlangs = 1;
    /* pass 1: find the game's .app and the folder it installs into */
    for (o = fptr, i = 0; i < nfiles && o + 4 <= (unsigned)sz; i++) {
        unsigned type = u32le(b + o);
        if (type == 0 || type == 1) {
            unsigned nl = type == 1 ? nlangs : 1, dl = u32le(b + o + 20), dp = u32le(b + o + 24), k;
            char dn[MAXP]; if (dp + dl > (unsigned)sz || dl / 2 >= MAXP) break;
            for (k = 0; k < dl / 2; k++) dn[k] = (char)b[dp + 2 * k];        /* names are 16-bit */
            dn[dl / 2] = 0; slashes(dn);
            if (ends_with(dn, ".app") && !skip_app(base_name(dn)) && u32le(b + o + 28 + nl * 8) > appsize) {   /* the biggest .app is the game (Snakes: a small starter + the game) */
                appsize = u32le(b + o + 28 + nl * 8); snprintf(appname, sizeof appname, "%s", base_name(dn)); snprintf(appdir, sizeof appdir, "%s", dn); appdir[strlen(dn) - strlen(appname)] = 0; }
            o += 28 + nl * 12 + 8;                      /* lengths, pointers, original lengths, MIME length/pointer */
        } else if (type == 2) { unsigned n = u32le(b + o + 4); o += 8 + n * nlangs * 8 + 16; }
        else if (type == 3 || type == 4) o += 8 + u32le(b + o + 4);
        else o += 4;
    }
    if (!appname[0]) { say("'%s': no game inside this installer", base_name(path), 0); st->foreign++; free(b); return 0; }
    { /* already unpacked: same .app size */
      unsigned oo, ii; for (oo = fptr, ii = 0; ii < nfiles && oo + 4 <= (unsigned)sz; ii++) {
        unsigned type = u32le(b + oo);
        if (type == 0 || type == 1) { unsigned nl = type == 1 ? nlangs : 1, dl = u32le(b + oo + 20), dp = u32le(b + oo + 24), k; char dn[MAXP];
            for (k = 0; k < dl / 2 && k < MAXP - 1; k++) dn[k] = (char)b[dp + 2 * k];
            dn[k] = 0; slashes(dn);
            if (!strcasecmp_ngi(base_name(dn), appname) && already(dest, appname, (long)u32le(b + oo + 28 + nl * 8), 0)) { st->known++; free(b); return 0; }
            oo += 28 + nl * 12 + 8; }
        else if (type == 2) { unsigned n = u32le(b + oo + 4); oo += 8 + n * nlangs * 8 + 16; }
        else if (type == 3 || type == 4) oo += 8 + u32le(b + oo + 4);
        else oo += 4; } }
    game_folder(dest, appname, gdir, sizeof gdir);
    /* pass 2: unpack every file under the game's folder; a .sis is packed about 2:1, twice its size is the room it needs */
    if (!fits(dest, (double)sz * ((opts & 0x8) ? 1 : 2), base_name(path))) { st->broken++; free(b); return 0; }
    { int bad = 0, gotapp = 0; char appout[MAXP]; long had; snprintf(appout, sizeof appout, "%s/%s", gdir, appname); had = fsize(appout);
      for (o = fptr, i = 0; i < nfiles && o + 4 <= (unsigned)sz; i++) {
        unsigned type = u32le(b + o);
        if (type == 0 || type == 1) {
            unsigned nl = type == 1 ? nlangs : 1, dl = u32le(b + o + 20), dp = u32le(b + o + 24), k;
            unsigned flen = u32le(b + o + 28), fp = u32le(b + o + 28 + nl * 4), olen = u32le(b + o + 28 + nl * 8);
            const unsigned ftype = u32le(b + o + 4); char dn[MAXP];
            for (k = 0; k < dl / 2 && k < MAXP - 1; k++) dn[k] = (char)b[dp + 2 * k];
            dn[k] = 0; slashes(dn);
            o += 28 + nl * 12 + 8;
            if (strncasecmp_ngi(dn, appdir, strlen(appdir)) || ftype == 4 || ftype == 2) continue;   /* outside the game / created later / nested installer */
            if (has_dotdot(dn)) { bad = 1; continue; }
            if (fp > (unsigned)sz || flen > (unsigned)sz - fp || olen > 0x4000000) { bad = 1; continue; }
            { char out[MAXP]; unsigned char *u; snprintf(out, sizeof out, "%s/%s", gdir, dn + strlen(appdir));
              if (opts & 0x8) { if (write_file(out, b + fp, flen)) bad = 1; else if (ends_with(dn, appname)) gotapp = app_uid_mem(b + fp, flen) != 0; continue; }
              u = (unsigned char *)malloc(olen + 1); if (!u && !g_why) g_why = W_RAM;
              if (!u || inflate_zlib(b + fp, flen, u, olen) || write_file(out, u, olen)) bad = 1;
              else if (ends_with(dn, appname)) gotapp = app_uid_mem(u, olen) != 0;
              free(u); }
        } else if (type == 2) { unsigned n = u32le(b + o + 4); o += 8 + n * nlangs * 8 + 16; }
        else if (type == 3 || type == 4) o += 8 + u32le(b + o + 4);
        else o += 4;
      }
      if (bad || !gotapp) { if (had < 0 && (g_why || !gotapp)) remove(appout); say_fail(base_name(path), dest); st->broken++; }   /* without its .app half a game is not listed */
      else { say("added %s from %s", appname, base_name(path)); st->added++; added = 1; } }
    free(b);
    return added;
}
int strncasecmp_ngi(const char *a, const char *b, size_t n) { while (n--) { int d = tolower((unsigned char)*a) - tolower((unsigned char)*b); if (d || !*a) return d; a++; b++; } return 0; }

/* ------------------------------------------------------------------ folders */

static int import_folder(const char *dir, const char *appname, const char *dest, ngi_stats *st)
{
    char app[MAXP], gdir[MAXP]; snprintf(app, sizeof app, "%s/%s", dir, appname);
    if (already(dest, appname, fsize(app), 0)) { st->known++; return 0; }
    if (!app_uid(app)) { say("%s in %s is not an N-Gage game", appname, dir); st->foreign++; return 0; }
    game_folder(dest, appname, gdir, sizeof gdir);
    g_why = W_NONE; if (!fits(dest, tree_size(dir, 0), appname)) { st->broken++; return 0; }
    { char out[MAXP]; long had; snprintf(out, sizeof out, "%s/%s", gdir, appname); had = fsize(out);
      if (copy_tree(dir, gdir, 0)) { if (had < 0 && (g_why || fsize(out) != fsize(app))) remove(out); say_fail(appname, dest); st->broken++; return 0; } }
    say("added %s from %s", appname, dir); st->added++;
    return 1;
}
static int skip_dir(const char *p, const char *dest, int depth)
{
    static const char *const no[] = { "/private", "/sys", "/resource", "/system/data", "/system/libs", "/system/fonts", "/system/install", "/system/temp", "/an1/logs", "/an1/ngage", 0 };
    int i; size_t dl = strlen(dest);
    if (!strncasecmp_ngi(p, dest, dl) && p[dl]) return 1;                       /* our own games (the folder itself is walked when it is the root) */
    { size_t pl = strlen(p), dl2 = strlen(dest);   /* the user's games folder (E:/GAGE/games or C:/Data/GAGE/games): listed as it is */
      if (pl >= 11 && !strcasecmp_ngi(p + pl - 11, "/gage/games") && (depth > 0 || !(dl2 >= 11 && !strcasecmp_ngi(dest + dl2 - 11, "/gage/games")))) return 1; }   /* the user's games folder: listed as it is */
    for (i = 0; no[i]; i++) if (!strcasecmp_ngi(p + 2, no[i])) return 1;
    return 0;
}
static void walk(const char *dir, const char *dest, int depth, ngi_stats *st)
{
    DIR *d; struct dirent *e; char app[128] = "";
    if (depth > 5 || skip_dir(dir, dest, depth)) return;
    d = opendir(dir); if (!d) return;
    while ((e = readdir(d)) != NULL) {                                          /* files first: a game folder, an archive */
        char p[MAXP];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (is_dir(p)) continue;
        if (ends_with(e->d_name, ".app") && !skip_app(e->d_name) && !app[0]) snprintf(app, sizeof app, "%s", e->d_name);
    }
    closedir(d);
    d = opendir(dir); if (!d) return;
    while ((e = readdir(d)) != NULL) {                                          /* loose files: in a game folder only real archives by name, elsewhere anything by content */
        char p[MAXP];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (is_dir(p)) continue;
        if (app[0] && !ends_with(e->d_name, ".zip") && !ends_with(e->d_name, ".sis")) continue;
        import_any(p, dest, st);
    }
    closedir(d);
    if (app[0]) { import_folder(dir, app, dest, st); return; }                 /* a game folder: do not look inside */
    d = opendir(dir); if (!d) return;
    while ((e = readdir(d)) != NULL) {
        char p[MAXP];
        if (e->d_name[0] == '.') continue;
        snprintf(p, sizeof p, "%s/%s", dir, e->d_name);
        if (is_dir(p)) walk(p, dest, depth + 1, st);
    }
    closedir(d);
}

void ngi_scan(const char *const *roots, const char *dest, ngi_stats *st, ngi_log_fn log, void *ctx)
{
    int i; g_log = log; g_ctx = ctx; memset(st, 0, sizeof *st);
    mkdirs(dest);
    for (i = 0; roots[i]; i++) if (is_dir(roots[i])) walk(roots[i], dest, 0, st);
}
/* 0.0.12: every start - archives in each drive's games folder are unpacked right there, every inbox goes to the library in use */
void ngi_scan_library(ngi_stats *st, ngi_log_fn log, void *ctx)
{
    int i; const char *lib = ngi_library(), *g; g_log = log; g_ctx = ctx; memset(st, 0, sizeof *st);
    for (i = 0; (g = ngi_games_dir(i)) != NULL; i++) if (is_dir(g)) walk(g, g, 0, st);
    for (i = 0; INBOX[i]; i++) if (is_dir(INBOX[i])) walk(INBOX[i], lib, 0, st);
}
int ngi_import_file(const char *path, const char *dest, ngi_stats *st, ngi_log_fn log, void *ctx)
{
    char p[MAXP]; g_log = log; g_ctx = ctx; memset(st, 0, sizeof *st);
    snprintf(p, sizeof p, "%s", path); slashes(p); mkdirs(dest);
    if (ends_with(p, ".app")) { char dir[MAXP]; snprintf(dir, sizeof dir, "%s", p); { char *s = strrchr(dir, '/'); if (s) *s = 0; else snprintf(dir, sizeof dir, "."); } return import_folder(dir, base_name(p), dest, st); }
    if (is_dir(p)) { walk(p, dest, 0, st); return st->added; }
    if (import_any(p, dest, st)) return st->added;
    say("'%s' is not a game: choose the game's folder, its .zip or its .sis", base_name(p), 0); st->foreign++;
    return 0;
}
