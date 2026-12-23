// EZLIB (the OS copy of zlib) as far as the games use it: a streaming inflate with the z_stream interface, uncompress,
// gzip header reading. Deflate, RFC 1951; input is accumulated so that a symbol that is cut by the end of
// the supplied input can simply be retried on the next call.
//
// ALTERED SOURCE: the Huffman table building, symbol decoding and dynamic-table reading (build, decode, dynamic_tables and the
// tables they use) are adapted from puff.c 2.3 by Mark Adler (zlib, contrib/puff). Changed by the ΔN1 team in 2026: input may
// stop at any point and be continued, output goes through a history window, and the z_stream interface was added. This is not
// the original puff. The original notice:
//
//   Copyright (C) 2002-2013 Mark Adler, all rights reserved
//   version 2.3, 21 Jan 2013
//
//   This software is provided 'as-is', without any express or implied
//   warranty.  In no event will the author be held liable for any damages
//   arising from the use of this software.
//
//   Permission is granted to anyone to use this software for any purpose,
//   including commercial applications, and to alter it and redistribute it
//   freely, subject to the following restrictions:
//
//   1. The origin of this software must not be misrepresented; you must not
//      claim that you wrote the original software. If you use this software
//      in a product, an acknowledgment in the product documentation would be
//      appreciated but is not required.
//   2. Altered source versions must be plainly marked as such, and must not be
//      misrepresented as being the original software.
//   3. This notice may not be removed or altered from any source distribution.
//
//   Mark Adler    madler@alumni.caltech.edu
#include "ng.h"

typedef struct { u8 *next_in; u32 avail_in; u32 total_in; u8 *next_out; u32 avail_out; u32 total_out; char *msg; void *state;
                 void *zalloc; void *zfree; void *opaque; int data_type; u32 adler; u32 reserved; } z_stream;      // 0x38 bytes
#define Z_OK 0
#define Z_STREAM_END 1
#define Z_DATA_ERROR (-3)
#define Z_MEM_ERROR (-4)
#define Z_BUF_ERROR (-5)
#define Z_STREAM_ERROR (-2)

typedef struct { u16 count[16]; u16 symbol[288]; } Huff;
typedef struct {
    u8 *in; u32 in_len, in_cap; u32 bit;              // accumulated input, read position in bits
    u8 win[32768]; u32 wpos;                          // history window
    int raw, hdr_done, last, in_block, btype, done, err;
    u32 stored_left; u32 pend_len, pend_dist;
    Huff len, dist;
} Inf;

static const u16 lbase[29] = { 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
static const u16 lext[29] = { 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
static const u16 dbase[30] = { 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
static const u16 dext[30] = { 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

// read n bits at *pos; returns -1 when the input does not hold them yet
static int getbits(Inf *s, u32 *pos, int n)
{
    u32 p = *pos, v = 0; int i;
    if (p + (u32)n > s->in_len * 8) return -1;
    for (i = 0; i < n; i++, p++) v |= (u32)((s->in[p >> 3] >> (p & 7)) & 1) << i;
    *pos = p;
    return (int)v;
}
static int build(Huff *h, const u16 *length, int n)
{
    int sym, len, left; u16 offs[16];
    for (len = 0; len <= 15; len++) h->count[len] = 0;
    for (sym = 0; sym < n; sym++) h->count[length[sym]]++;
    if (h->count[0] == n) return 0;
    left = 1;
    for (len = 1; len <= 15; len++) { left <<= 1; left -= h->count[len]; if (left < 0) return left; }
    offs[1] = 0;
    for (len = 1; len < 15; len++) offs[len + 1] = (u16)(offs[len] + h->count[len]);
    for (sym = 0; sym < n; sym++) if (length[sym] != 0) h->symbol[offs[length[sym]]++] = (u16)sym;
    return left;
}
// decode one symbol; -1 = need more input, -2 = bad code
static int decode(Inf *s, u32 *pos, const Huff *h)
{
    int code = 0, first = 0, index = 0, len;
    u32 p = *pos;
    for (len = 1; len <= 15; len++) {
        if (p >= s->in_len * 8) return -1;
        code |= (s->in[p >> 3] >> (p & 7)) & 1; p++;
        int count = h->count[len];
        if (code - count < first) { *pos = p; return h->symbol[index + (code - first)]; }
        index += count; first += count; first <<= 1; code <<= 1;
    }
    return -2;
}
static void fixed_tables(Inf *s)
{
    u16 l[288]; int i;
    for (i = 0; i < 144; i++) l[i] = 8;
    for (; i < 256; i++) l[i] = 9;
    for (; i < 280; i++) l[i] = 7;
    for (; i < 288; i++) l[i] = 8;
    build(&s->len, l, 288);
    for (i = 0; i < 30; i++) l[i] = 5;
    build(&s->dist, l, 30);
}
// read the dynamic tables of a block; 0 ok, -1 need input, -2 error. *pos is only advanced on success.
static int dynamic_tables(Inf *s, u32 *pos)
{
    static const u8 order[19] = { 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    u16 lengths[320]; Huff lencode; u32 p = *pos; int nlen, ndist, ncode, index, v;
    if ((nlen = getbits(s, &p, 5)) < 0) return -1; nlen += 257;
    if ((ndist = getbits(s, &p, 5)) < 0) return -1; ndist += 1;
    if ((ncode = getbits(s, &p, 4)) < 0) return -1; ncode += 4;
    if (nlen > 286 || ndist > 30) return -2;
    for (index = 0; index < ncode; index++) { if ((v = getbits(s, &p, 3)) < 0) return -1; lengths[order[index]] = (u16)v; }
    for (; index < 19; index++) lengths[order[index]] = 0;
    if (build(&lencode, lengths, 19) != 0) return -2;
    index = 0;
    while (index < nlen + ndist) {
        int sym = decode(s, &p, &lencode), len, rep;
        if (sym < 0) return sym;
        if (sym < 16) lengths[index++] = (u16)sym;
        else {
            len = 0;
            if (sym == 16) { if (index == 0) return -2; len = lengths[index - 1]; if ((v = getbits(s, &p, 2)) < 0) return -1; rep = 3 + v; }
            else if (sym == 17) { if ((v = getbits(s, &p, 3)) < 0) return -1; rep = 3 + v; }
            else { if ((v = getbits(s, &p, 7)) < 0) return -1; rep = 11 + v; }
            if (index + rep > nlen + ndist) return -2;
            while (rep--) lengths[index++] = (u16)len;
        }
    }
    if (lengths[256] == 0) return -2;
    v = build(&s->len, lengths, nlen);
    if (v < 0 || (v > 0 && nlen - s->len.count[0] != 1)) return -2;
    v = build(&s->dist, lengths + nlen, ndist);
    if (v < 0 || (v > 0 && ndist - s->dist.count[0] != 1)) return -2;
    *pos = p;
    return 0;
}
static void emit(Inf *s, z_stream *z, u8 c)
{
    s->win[s->wpos & 32767] = c; s->wpos++;
    *z->next_out++ = c; z->avail_out--; z->total_out++;
}
// run the decoder until the output is full, the input runs dry or the stream ends
static int run(Inf *s, z_stream *z)
{
    for (;;) {
        if (s->done) return Z_STREAM_END;
        if (s->pend_len) {                                  // unfinished copy from the window
            while (s->pend_len && z->avail_out) { emit(s, z, s->win[(s->wpos - s->pend_dist) & 32767]); s->pend_len--; }
            if (s->pend_len) return Z_OK;
        }
        if (s->hdr_done && !s->in_block && s->last) { s->done = 1; return Z_STREAM_END; }
        if (!z->avail_out) {
            // output full: still swallow an end-of-block code so that the end of the stream is reported with the last byte
            if (s->hdr_done && s->in_block && s->btype != 0) { u32 q = s->bit; if (decode(s, &q, &s->len) == 256) { s->in_block = 0; s->bit = q; continue; } }
            return Z_OK;
        }
        u32 p = s->bit; int v;
        if (!s->hdr_done) {
            if (!s->raw) { if (getbits(s, &p, 16) < 0) return Z_OK; }           // zlib header: CMF, FLG
            s->bit = p; s->hdr_done = 1;
            continue;
        }
        if (!s->in_block) {
            if (s->last) {
                s->done = 1;
                return Z_STREAM_END;
            }
            int last, type;
            if ((last = getbits(s, &p, 1)) < 0) return Z_OK;
            if ((type = getbits(s, &p, 2)) < 0) return Z_OK;
            if (type == 0) {
                p = (p + 7) & ~7u;
                u32 q = p; int len, nlen;
                if ((len = getbits(s, &q, 16)) < 0 || (nlen = getbits(s, &q, 16)) < 0) return Z_OK;
                if ((len ^ 0xffff) != nlen) { s->err = 1; return Z_DATA_ERROR; }
                s->stored_left = (u32)len; p = q;
            } else if (type == 1) fixed_tables(s);
            else if (type == 2) { v = dynamic_tables(s, &p); if (v == -1) return Z_OK; if (v < 0) { s->err = 1; return Z_DATA_ERROR; } }
            else { s->err = 1; return Z_DATA_ERROR; }
            s->last = last; s->btype = type; s->in_block = 1; s->bit = p;
            continue;
        }
        if (s->btype == 0) {
            while (s->stored_left && z->avail_out) {
                if ((s->bit >> 3) >= s->in_len) return Z_OK;
                emit(s, z, s->in[s->bit >> 3]); s->bit += 8; s->stored_left--;
            }
            if (!s->stored_left) s->in_block = 0;
            continue;
        }
        // one literal or one length/distance pair, atomically
        int sym = decode(s, &p, &s->len);
        if (sym == -1) return Z_OK;
        if (sym < 0) { s->err = 1; return Z_DATA_ERROR; }
        if (sym < 256) { emit(s, z, (u8)sym); s->bit = p; continue; }
        if (sym == 256) { s->in_block = 0; s->bit = p; continue; }
        sym -= 257;
        if (sym >= 29) { s->err = 1; return Z_DATA_ERROR; }
        if ((v = getbits(s, &p, lext[sym])) < 0) return Z_OK;
        u32 len = lbase[sym] + (u32)v;
        int ds = decode(s, &p, &s->dist);
        if (ds == -1) return Z_OK;
        if (ds < 0 || ds >= 30) { s->err = 1; return Z_DATA_ERROR; }
        if ((v = getbits(s, &p, dext[ds])) < 0) return Z_OK;
        u32 dist = dbase[ds] + (u32)v;
        if (dist > s->wpos) { s->err = 1; return Z_DATA_ERROR; }
        s->bit = p; s->pend_len = len; s->pend_dist = dist;
    }
}
static int inf_feed(Inf *s, const u8 *data, u32 n)
{
    // drop fully consumed input now and then, keep the rest
    u32 used = s->bit >> 3;
    if (used > 65536) { ng_memmove(s->in, s->in + used, s->in_len - used); s->in_len -= used; s->bit -= used * 8; }
    if (s->in_len + n > s->in_cap) {
        u32 nc = (s->in_len + n) * 2 + 4096; u8 *nb = (u8 *)ng_alloc(nc);
        if (!nb) return Z_MEM_ERROR;
        if (s->in) { ng_memcpy(nb, s->in, s->in_len); ng_free(s->in); }
        s->in = nb; s->in_cap = nc;
    }
    ng_memcpy(s->in + s->in_len, data, n); s->in_len += n;
    return 0;
}
static int z_inflateInit2(z_stream *z, int windowBits, const char *version, int size)
{
    (void)version; (void)size;
    Inf *s = (Inf *)ng_allocz(sizeof(Inf));
    if (!s) return Z_MEM_ERROR;
    s->raw = windowBits < 0;
    z->state = s; z->total_in = 0; z->total_out = 0; z->msg = 0;
    return Z_OK;
}
static int z_inflateInit(z_stream *z, const char *version, int size) { return z_inflateInit2(z, 15, version, size); }
static int z_inflate(z_stream *z, int flush)
{
    Inf *s = (Inf *)z->state; (void)flush;
    if (!s) return Z_STREAM_ERROR;
    if (s->err) return Z_DATA_ERROR;
    if (z->avail_in) {
        if (inf_feed(s, z->next_in, z->avail_in)) return Z_MEM_ERROR;
        z->next_in += z->avail_in; z->total_in += z->avail_in; z->avail_in = 0;
    }
    u32 before = z->total_out;
    int r = run(s, z);
    if (r == Z_OK && z->total_out == before && z->avail_out && flush == 4) return Z_BUF_ERROR;
    return r;
}
static int z_inflateEnd(z_stream *z) { Inf *s = (Inf *)z->state; if (s) { ng_free(s->in); ng_free(s); } z->state = 0; return Z_OK; }
static int z_inflateReset(z_stream *z)
{
    Inf *s = (Inf *)z->state; int raw;
    if (!s) return Z_STREAM_ERROR;
    raw = s->raw; ng_free(s->in); ng_memset(s, 0, sizeof(Inf)); s->raw = raw;
    z->total_in = z->total_out = 0;
    return Z_OK;
}
static int z_uncompress(u8 *dest, u32 *destLen, const u8 *src, u32 srcLen)
{
    z_stream z; int r;
    ng_memset(&z, 0, sizeof(z));
    if (z_inflateInit2(&z, 15, 0, 0)) return Z_MEM_ERROR;
    z.next_in = (u8 *)src; z.avail_in = srcLen; z.next_out = dest; z.avail_out = *destLen;
    r = z_inflate(&z, 4);
    if (r != Z_STREAM_END) ng_log("uncompress: result %d, in %u bytes (%x %x %x %x), out room %u, produced %u", r, srcLen, src[0], src[1], src[2], src[3], *destLen, z.total_out);
    *destLen = z.total_out;
    z_inflateEnd(&z);
    return r == Z_STREAM_END ? Z_OK : (r == Z_OK ? Z_BUF_ERROR : r);
}
static u32 z_crc32(u32 crc, const u8 *buf, u32 len)
{
    static u32 tab[256]; u32 i, k;
    if (!buf) return 0;
    if (!tab[1]) for (i = 0; i < 256; i++) { u32 c = i; for (k = 0; k < 8; k++) c = (c & 1) ? 0xedb88320u ^ (c >> 1) : c >> 1; tab[i] = c; }
    crc = ~crc;
    for (i = 0; i < len; i++) crc = tab[(crc ^ buf[i]) & 255] ^ (crc >> 8);
    return ~crc;
}
static u32 z_adler32(u32 adler, const u8 *buf, u32 len)
{
    u32 a = adler & 0xffff, b = adler >> 16, i;
    if (!buf) return 1;
    for (i = 0; i < len; i++) { a = (a + buf[i]) % 65521; b = (b + a) % 65521; }
    return (b << 16) | a;
}

// gzip header: TEZGZipHeader { id1, id2, method, flags (4 bytes); time; xflags, os (2 bytes); xlen (2); HBufC8* extra, fname, comment; crc }
static u32 *e_GzHeader_ctor(u32 *h) { ng_memset(h, 0, 32); return h; }
static u32 *e_GzHeader_dtor(u32 *h, int flags) { ng_free((void *)h[3]); ng_free((void *)h[4]); ng_free((void *)h[5]); h[3] = h[4] = h[5] = 0; (void)flags; return h; }
static int rd1(int fd) { u8 c; return host_fread(fd, &c, 1) == 1 ? c : -1; }
static u32 *gz_str(int fd)
{
    u8 tmp[300]; int n = 0, c;
    while ((c = rd1(fd)) > 0 && n < 299) tmp[n++] = (u8)c;
    u32 *hb = (u32 *)ng_alloc(4 + (u32)n + 4);
    if (hb) { hb[0] = (u32)n; ng_memcpy(hb + 1, tmp, (u32)n); }
    return hb;
}
static void e_GzReadHeaderL(const int *rfile, u32 *h)
{
    int fd = rfile[1] - 1; u8 b[10];
    if (rfile[1] <= 0 || host_fread(fd, b, 10) != 10 || b[0] != 0x1f || b[1] != 0x8b) { ng_log("EZGZipFile::ReadHeaderL: not a gzip stream"); ng_leave(-20); }
    u8 *hb = (u8 *)h;
    hb[0] = b[0]; hb[1] = b[1]; hb[2] = b[2]; hb[3] = b[3];
    h[1] = (u32)(b[4] | (b[5] << 8) | (b[6] << 16) | ((u32)b[7] << 24));
    hb[8] = b[8]; hb[9] = b[9];
    if (b[3] & 4) {
        int lo = rd1(fd), hi = rd1(fd), xl = (lo | (hi << 8));
        u32 *x = (u32 *)ng_alloc(4 + (u32)xl + 4);
        hb[10] = (u8)lo; hb[11] = (u8)hi;
        if (x) { x[0] = (u32)xl; host_fread(fd, x + 1, xl); h[3] = (u32)x; }
    }
    if (b[3] & 8) h[4] = (u32)gz_str(fd);
    if (b[3] & 16) h[5] = (u32)gz_str(fd);
    if (b[3] & 2) { rd1(fd); rd1(fd); }
}

#define I(n, f) { n, (void *)f, 0 }
// CEZDecompressor::DecompressL(TDes8& out, const TDesC8& in): one-shot inflate of a zlib stream
static void e_EZ_DecompressL(void *out, const void *in)
{
    u32 n = (u32)d_max(out);
    int r = z_uncompress((u8 *)d_ptr(out), &n, (const u8 *)d_ptr(in), (u32)d_len(in));
    if (r != Z_OK) ng_leave(-20);
    d_setlen(out, (int)n);
}
static void e_EZ_CompressL(void *out, const void *in, int level) { (void)out; (void)in; (void)level; ng_log("CEZCompressor::CompressL is not implemented"); ng_leave(KErrNotSupported); }
const NgImp ng_imps_zlib[] = {
    I("DecompressL__15CEZDecompressorR5TDes8RC6TDesC8", e_EZ_DecompressL), I("CompressL__13CEZCompressorR5TDes8RC6TDesC8i", e_EZ_CompressL),
    I("inflateInit2___FP10z_stream_siPCci", z_inflateInit2), I("inflateInit___FP10z_stream_sPCci", z_inflateInit), I("inflate__FP10z_stream_si", z_inflate),
    I("inflateEnd__FP10z_stream_s", z_inflateEnd), I("inflateReset__FP10z_stream_s", z_inflateReset),
    I("uncompress__FPUcPUlPCUcUl", z_uncompress), I("crc32__FUlPCUcUi", z_crc32), I("adler32__FUlPCUcUi", z_adler32),
    I("__13TEZGZipHeader", e_GzHeader_ctor), I("_._13TEZGZipHeader", e_GzHeader_dtor),
    I("ReadHeaderL__10EZGZipFileR5RFileR13TEZGZipHeader", e_GzReadHeaderL),
    { 0, 0, 0 }
};
