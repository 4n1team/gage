// N-Gage layer - Symbian host side of the core (files, time, executable memory, key queue, frame hand-over).
// The game runs on its own RThread; everything Qt stays in the GUI thread.
#include <e32std.h>
#include <e32base.h>
#include <e32svr.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>
#include <unistd.h>
#include <dirent.h>
#include <sys/stat.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
#include "nghost.h"
#include "ng_host.h"

static RFastLock gLock;
static bool gLockReady = false;
static FILE *gLog = 0;
static TUint32 gT0 = 0;
static volatile int gQuit = 0;
static RChunk gCodeChunk;
static bool gCodeOpen = false;

// frame hand-over
static unsigned short gFrame[176 * 208];
static volatile unsigned gFrameSeq = 0;

// key queue
static int gKeys[64][2];
static volatile int gKeyHead = 0, gKeyTail = 0;

// image decode request (served by the GUI thread)
static volatile int gDecState = 0;      // 0 idle, 1 requested, 2 done
static char gDecPath[400];
static int gDecW = 0, gDecH = 0, gDecErr = 0;
static unsigned *gDecData = 0;

static FILE *gFiles[32];
static RHeap *gHeap = 0;                // private heap of the running game (dropped as a whole when the game ends)

// ---------------------------------------------------------------- audio: PCM ring filled by the game thread, played by the GUI thread
#define RING_SIZE 32768
static unsigned char gRing[RING_SIZE];
static volatile int gRingHead = 0, gRingTail = 0;
static volatile int gAudOpenReq = 0, gAudRate = 8000, gAudCh = 1, gAudGameVol = 9, gAudGameVolMax = 9, gAudVolDirty = 0, gAudFlush = 0;
static volatile int gAudStreamUp = 0;
static int gUserVolume = 60;            // percent
static bool gMute = false;              // autotest runs and background: no sound at all
static bool gBackground = false;
// 0.0.12: what happened to the sound of the last game, kept after it ends (log and "Report a bug")
static volatile int gAsAsked = 0, gAsBytes = 0; static int gAsOpenErr = 0, gAsPropErr = 0, gAsPlayErr = 0, gAsWrites = 0, gAsErrors = 0, gAsVol = 0, gAsMax = 0, gAsTries = 0; static bool gAsOpen = false;

class NgAudioOut : public MMdaAudioOutputStreamCallback
{
public:
    NgAudioOut() : iWrites(0), iErrors(0), iStream(0), iRetryAt(0), iOpen(false), iOpening(false), iBusy(false), iPrimed(false), iDes(0, 0) {}
    virtual ~NgAudioOut() { Close(); }
    void Close() { if (iStream) { if (iOpen) iStream->Stop(); delete iStream; iStream = 0; } iOpen = iOpening = iBusy = false; }
    void Pump()
    {
        // another program held the sound, or the phone refused: ask again, 5 times 1.5 s apart, then every 5 s while the game runs
        if (iRetryAt && (TInt)(User::NTickCount() - iRetryAt) >= 0) { iRetryAt = 0; if (gAudStreamUp) { host_log("audio: trying again"); gAudOpenReq = 1; } }
        if (gAudOpenReq) {
            gAudOpenReq = 0; iRetryAt = 0;
            Close();
            TRAPD(err, iStream = CMdaAudioOutputStream::NewL(*this));
            if (err != KErrNone || !iStream) { char b[80]; sprintf(b, "audio: stream create failed %d", err); host_log(b); iStream = 0; gAsOpenErr = err; Retry(); return; }
            iSettings.iSampleRate = RateEnum(gAudRate);
            iSettings.iChannels = gAudCh == 2 ? TMdaAudioDataSettings::EChannelsStereo : TMdaAudioDataSettings::EChannelsMono;
            iSettings.iCaps = TMdaAudioDataSettings::ESampleRateFixed | iSettings.iSampleRate;
            iSettings.iFlags = TMdaAudioDataSettings::ENoNetworkRouting;
            iOpening = true;
            iStream->Open(&iSettings);
        }
        if (gAudFlush) { gAudFlush = 0; gRingTail = gRingHead; }
        if (!iOpen) return;
        if (gAudVolDirty) { gAudVolDirty = 0; ApplyVolume(); }
        Feed();
    }
    void ApplyVolume()
    {
        if (!iOpen) return;
        TInt maxVol = iStream->MaxVolume();
        TInt gm = gAudGameVolMax > 0 ? gAudGameVolMax : 9;
        TInt v = (gMute || gBackground || gAudGameVol <= 0) ? 0 : (TInt)(((TInt64)maxVol * gUserVolume * (gm + gAudGameVol)) / (200 * gm));
        if (v == 0 && !gMute && !gBackground && gAudGameVol > 0 && gUserVolume > 0) v = 1;      // phones with a 0..10 scale: a low setting is quiet, not silent
        iStream->SetVolume(v); gAsVol = v; gAsMax = maxVol;
    }
    virtual void MaoscOpenComplete(TInt aError)
    {
        iOpening = false;
        char b[160];
        if (aError != KErrNone) { sprintf(b, "audio: open failed %d at %d Hz ch %d", aError, (int)gAudRate, (int)gAudCh); host_log(b); gAsOpenErr = aError; gAsOpen = false; Retry(); return; }
        TRAPD(err, iStream->SetAudioPropertiesL(iSettings.iSampleRate, iSettings.iChannels));
        iStream->SetPriority(EMdaPriorityNormal, EMdaPriorityPreferenceTimeAndQuality);
        gRingTail = gRingHead; iPrimed = false;       // what piled up while there was no stream is old: do not play it late
        iOpen = true; gAsOpen = true; gAsOpenErr = 0; gAsPropErr = err;
        ApplyVolume();
        sprintf(b, "audio: stream open %d Hz ch %d, SetAudioProperties %d, device max volume %d, stream volume %d%s", (int)gAudRate, (int)gAudCh, err,
                iStream->MaxVolume(), iStream->Volume(), gMute ? " (muted)" : "");
        host_log(b);
    }
    virtual void MaoscBufferCopied(TInt aError, const TDesC8 &) { iBusy = false; if (aError != KErrNone && aError != KErrAbort) iErrors++; if (aError == KErrNone) { gAsTries = 0; Feed(); } }
    virtual void MaoscPlayComplete(TInt aError)
    {
        iBusy = false;
        if (aError == KErrNone || aError == KErrUnderflow || aError == KErrCancel || aError == KErrAbort) return;     // the normal ends
        char b[80]; sprintf(b, "audio: playback stopped by the phone, err %d", aError); host_log(b); gAsPlayErr = aError; iOpen = false; Retry();
    }
    int iWrites, iErrors;
private:
    void Retry() { { iRetryAt = User::NTickCount() + (gAsTries++ < 5 ? 1500 : 5000); if (!iRetryAt) iRetryAt = 1; } }
    TUint32 iRetryAt;
    static TInt RateEnum(int hz)
    {
        switch (hz) {
        case 11025: return TMdaAudioDataSettings::ESampleRate11025Hz; case 16000: return TMdaAudioDataSettings::ESampleRate16000Hz;
        case 22050: return TMdaAudioDataSettings::ESampleRate22050Hz; case 32000: return TMdaAudioDataSettings::ESampleRate32000Hz;
        case 44100: return TMdaAudioDataSettings::ESampleRate44100Hz; case 48000: return TMdaAudioDataSettings::ESampleRate48000Hz;
        }
        return TMdaAudioDataSettings::ESampleRate8000Hz;
    }
    void Feed()
    {
        if (!iOpen || iBusy) return;
        int head = gRingHead, tail = gRingTail, n = (head - tail) & (RING_SIZE - 1);
        if (n < 2) { iPrimed = false; return; }
        if (!iPrimed) { if (n < 3200) return; iPrimed = true; }      // cushion after a start / an underrun
        if (n > (int)sizeof(iBuf)) n = sizeof(iBuf);
        n &= ~1;
        for (int i = 0; i < n; i++) iBuf[i] = gRing[(tail + i) & (RING_SIZE - 1)];
        gRingTail = (tail + n) & (RING_SIZE - 1);
        iDes.Set(iBuf, n);
        TRAPD(err, iStream->WriteL(iDes));
        if (err == KErrNone) { iBusy = true; iWrites++; gAsWrites++; } else { iErrors++; if (gAsErrors++ < 3) { char b[64]; sprintf(b, "audio: write failed %d", err); host_log(b); } }
    }
    CMdaAudioOutputStream *iStream;
    TMdaAudioDataSettings iSettings;
    bool iOpen, iOpening, iBusy, iPrimed;
    TPtrC8 iDes;
    TUint8 iBuf[4096];
};
static NgAudioOut *gAudio = 0;
void nghostAudioPump() { if (!gAudio) gAudio = new NgAudioOut(); if (gAudio) gAudio->Pump(); }
void nghostAudioClose()
{
    if (gAudio) { char b[80]; sprintf(b, "audio: closed, %d writes, %d errors", gAudio->iWrites, gAudio->iErrors); host_log(b); gAudio->Close(); gAudio->iWrites = gAudio->iErrors = 0; }
    gRingHead = gRingTail = 0; gAudStreamUp = 0;
}
void nghostAudioNewGame() { gBackground = false; gAsAsked = gAsBytes = 0; gAsOpenErr = gAsPropErr = gAsPlayErr = gAsWrites = gAsErrors = gAsVol = gAsMax = gAsTries = 0; gAsOpen = false; }
const char *nghostAudioStatus()
{
    static char s[128];
    if (!gAsAsked) sprintf(s, "not used by the game");
    else if (gAsOpenErr) sprintf(s, "refused by phone, %d Hz, err %d", (int)gAudRate, gAsOpenErr);
    else if (gAsPlayErr && !gAsOpen) sprintf(s, "stopped by phone, err %d", gAsPlayErr);
    else sprintf(s, "%d Hz %s, level %d/%d, %s%d-%d-%d-%d", (int)gAudRate, gAudCh == 2 ? "st" : "mono", gAsVol, gAsMax, gAsBytes ? "data " : "NO DATA ", gAsWrites, gAsErrors, gAsPropErr, gAsPlayErr);
    return s;
}
void nghostSetMute(bool m) { gMute = m; gAudVolDirty = 1; }
void nghostSetBackground(bool b) { gBackground = b; gAudVolDirty = 1; nghostPushKey(b ? -1 : -2, 0); }
void nghostSetVolume(int percent) { gUserVolume = percent < 0 ? 0 : (percent > 100 ? 100 : percent); gAudVolDirty = 1; }
void *nghostAlloc(unsigned n) { return gHeap ? gHeap->Alloc(n) : User::Alloc(n); }

// Memory with addresses below 32 MB for games that keep 24-bit pointers (their data lived at 0x00400000 on the original
// phone). The process heap is the lowest chunk of the process, so a block taken from it first thing is low enough.
static void *gLow = 0;
static const TUint KLowSize = 0x800000;
void *host_low_alloc(u32 size) { return (gLow && size <= KLowSize && (TUint)gLow + KLowSize <= 0x02000000u) ? gLow : 0; }
// 12.12: GAGE installs to the drive the user picks ("!:"); its data lives in <drive>:/private/e0a11841
extern "C" char gNgDrive = 0;
extern "C" char nghostDrive()
{
    if (!gNgDrive) {
        static const char cand[] = "EFDGC"; struct stat st; char b[64];
        for (int i = 0; cand[i] && !gNgDrive; i++) { sprintf(b, "%c:/private/e0a11841/data/_skin/ui", cand[i]); if (stat(b, &st) == 0) gNgDrive = cand[i]; }
        if (!gNgDrive) gNgDrive = 'C';
    }
    return gNgDrive;
}
// settings and log: on the card (E:) when there is one, else on C:
extern "C" const char *nghostStore()
{
    static char p[32];
    if (!p[0]) { struct stat st; sprintf(p, "%c:/private/e0a11841", stat("E:/", &st) == 0 ? 'E' : 'C'); }
    return p;
}
void nghostInit()
{
    if (!gLow) gLow = User::Alloc(KLowSize);
    if (!gLockReady) { gLock.CreateLocal(); gLockReady = true; }
    if (!gLog) {
        char a[64], l[64], o[64];
        struct stat st;
        mkdir(nghostStore(), 0777); sprintf(a, "%s/logs", nghostStore()); mkdir(a, 0777);
        sprintf(l, "%s/logs/ngage.log", nghostStore()); sprintf(o, "%s/logs/ngage.log.old", nghostStore());
        if (stat(l, &st) == 0 && st.st_size > 400 * 1024) { remove(o); rename(l, o); }
        gLog = fopen(l, "a");
        gT0 = User::NTickCount();
        if (gLog) { fprintf(gLog, "low memory block at %p%c", gLow, 10); fflush(gLog); }
    }
}
void nghostLog(const char *s) { host_log(s); }
void nghostResetRun() { gQuit = 0; gKeyHead = gKeyTail = 0; gDecState = 0; }
void nghostRequestQuit() { gQuit = 1; }
void nghostPushKey(int scan, int down)
{
    gLock.Wait();
    int n = (gKeyHead + 1) & 63;
    if (n != gKeyTail) { gKeys[gKeyHead][0] = scan; gKeys[gKeyHead][1] = down; gKeyHead = n; }
    gLock.Signal();
}
unsigned nghostFrameSeq() { return gFrameSeq; }
void nghostCopyFrame(unsigned short *dst)
{
    gLock.Wait();
    memcpy(dst, gFrame, sizeof(gFrame));
    gLock.Signal();
}
bool nghostDecodePending(char *path, int size)
{
    if (gDecState != 1) return false;
    strncpy(path, gDecPath, size - 1); path[size - 1] = 0;
    return true;
}
void nghostDecodeDone(int err, int w, int h, unsigned *rgba)
{
    gDecErr = err; gDecW = w; gDecH = h; gDecData = rgba;
    gDecState = 2;
}
void nghostFreeCode()
{
    if (gCodeOpen) { gCodeChunk.Close(); gCodeOpen = false; }
}

extern "C" {

void host_log(const char *s)
{
    if (!gLog) return;
    if (gLockReady) gLock.Wait();
    TUint32 ms = User::NTickCount() - gT0;
    fprintf(gLog, "[%5u.%03u] %s\r\n", (unsigned)(ms / 1000), (unsigned)(ms % 1000), s);
    fflush(gLog);
    if (gLockReady) gLock.Signal();
}
void *host_alloc(u32 n) { return gHeap ? gHeap->Alloc(n) : User::Alloc(n); }
void host_free(void *p) { if (gHeap) gHeap->Free(p); else User::Free(p); }
void *host_code_alloc(u32 size)
{
    nghostFreeCode();
    size = (size + 0xfff) & ~0xfffu;
    TInt r = gCodeChunk.CreateLocalCode(size, size);
    if (r != KErrNone) { char b[80]; sprintf(b, "CreateLocalCode(%u) failed: %d", (unsigned)size, r); host_log(b); return 0; }
    gCodeOpen = true;
    return gCodeChunk.Base();
}
void host_code_flush(void *p, u32 size) { User::IMB_Range(p, (TUint8 *)p + size); }

int host_fopen(const char *path, int mode)
{
    int i;
    for (i = 0; i < 32; i++) if (!gFiles[i]) break;
    if (i == 32) return -4;
    FILE *f = fopen(path, mode == 0 ? "rb" : (mode == 1 ? "w+b" : "r+b"));
    if (!f) return -1;
    gFiles[i] = f;
    return i;
}
int host_fread(int fd, void *buf, int n)
{
    if (fd < 0 || fd >= 32 || !gFiles[fd]) return -1;
    int total = 0;                                  // big single reads are not reliable here: go in 64 KB steps
    while (total < n) {
        int want = n - total; if (want > 65536) want = 65536;
        int got = (int)fread((char *)buf + total, 1, want, gFiles[fd]);
        if (got <= 0) break;
        total += got;
    }
    return total;
}
int host_fwrite(int fd, const void *buf, int n)
{
    if (fd < 0 || fd >= 32 || !gFiles[fd]) return -1;
    int total = 0;
    while (total < n) {
        int want = n - total; if (want > 65536) want = 65536;
        int put = (int)fwrite((const char *)buf + total, 1, want, gFiles[fd]);
        if (put <= 0) break;
        total += put;
    }
    return total;
}
int host_fseek(int fd, int off, int whence)
{
    if (fd < 0 || fd >= 32 || !gFiles[fd]) return -1;
    fseek(gFiles[fd], off, whence == 0 ? SEEK_SET : (whence == 1 ? SEEK_CUR : SEEK_END));
    return (int)ftell(gFiles[fd]);
}
int host_fsize(int fd)
{
    if (fd < 0 || fd >= 32 || !gFiles[fd]) return -1;
    long cur = ftell(gFiles[fd]);
    fseek(gFiles[fd], 0, SEEK_END);
    long n = ftell(gFiles[fd]);
    fseek(gFiles[fd], cur, SEEK_SET);
    return (int)n;
}
int host_fflush(int fd) { if (fd < 0 || fd >= 32 || !gFiles[fd]) return -1; fflush(gFiles[fd]); return 0; }   // a read-only file is fine too (Rayman 3 flushes those)
int host_ftrunc(int fd, int size)
{
    if (fd < 0 || fd >= 32 || !gFiles[fd] || size < 0) return -1;
    fflush(gFiles[fd]);
    return ftruncate(fileno(gFiles[fd]), size) == 0 ? 0 : -2;
}
int host_rename(const char *from, const char *to)
{
    FILE *t = fopen(from, "rb"); if (!t) return -1; fclose(t);
    t = fopen(to, "rb"); if (t) { fclose(t); return -11; }
    return rename(from, to) == 0 ? 0 : -2;
}
void host_fclose(int fd) { if (fd >= 0 && fd < 32 && gFiles[fd]) { fclose(gFiles[fd]); gFiles[fd] = 0; } }
int host_delete(const char *path) { return remove(path) == 0 ? 0 : -1; }
int host_mkdir(const char *path)
{
    char b[400]; int i, n = (int)strlen(path);
    if (n >= 399) return -1;
    strcpy(b, path);
    for (i = 3; i < n; i++) if (b[i] == '/') { b[i] = 0; mkdir(b, 0777); b[i] = '/'; }
    mkdir(b, 0777);
    return 0;
}
int host_rmdir(const char *path) { return rmdir(path) == 0 ? 0 : -1; }
int host_listdir(const char *dir, char *out, int outsize)
{
    DIR *d = opendir(dir);
    if (!d) return -12;
    int cnt = 0, o = 0;
    struct dirent *e;
    while ((e = readdir(d)) != 0) {
        if (!strcmp(e->d_name, ".") || !strcmp(e->d_name, "..")) continue;
        char full[500]; struct stat st; int isdir = 0; long size = 0;
        snprintf(full, sizeof(full), "%s/%s", dir, e->d_name);
        if (stat(full, &st) == 0) { isdir = S_ISDIR(st.st_mode) ? 1 : 0; size = (long)st.st_size; }
        int need = (int)strlen(e->d_name) + 24;
        if (o + need >= outsize) break;
        o += sprintf(out + o, "%s\t%ld\t%d\n", e->d_name, size, isdir);
        cnt++;
    }
    out[o] = 0;
    closedir(d);
    return cnt;
}
u32 host_time_ms(void) { return User::NTickCount() - gT0; }
void host_wall(u32 *lo, u32 *hi)
{
    TTime t; t.HomeTime();
    TInt64 us = t.Int64() - MAKE_TINT64(0x00dcddb3, 0x0f2f8000);      // 62168256000000000 us: year 0 -> 1970
    *lo = I64LOW(us); *hi = I64HIGH(us);
}
void host_wait_ms(u32 ms) { User::AfterHighRes(ms ? ms * 1000 : 1000); }
int host_poll_key(int *scan, int *down)
{
    int r = 0;
    gLock.Wait();
    if (gKeyTail != gKeyHead) { *scan = gKeys[gKeyTail][0]; *down = gKeys[gKeyTail][1]; gKeyTail = (gKeyTail + 1) & 63; r = 1; }
    gLock.Signal();
    return r;
}
void host_present(const u16 *fb, int w, int h)
{
    if (w != 176 || h != 208) return;
    gLock.Wait();
    for (int i = 0; i < 176 * 208; i++) {
        unsigned v = fb[i];                                  // 0x0RGB -> RGB565
        unsigned r = (v >> 8) & 15, g = (v >> 4) & 15, b = v & 15;
        gFrame[i] = (unsigned short)(((r << 1 | r >> 3) << 11) | ((g << 2 | g >> 2) << 5) | (b << 1 | b >> 3));
    }
    gFrameSeq++;
    gLock.Signal();
}
int host_decode_image(const char *path, int *w, int *h, u32 **rgba)
{
    strncpy(gDecPath, path, sizeof(gDecPath) - 1); gDecPath[sizeof(gDecPath) - 1] = 0;
    gDecState = 1;
    int guard = 0;
    while (gDecState != 2 && !gQuit && guard++ < 5000) User::AfterHighRes(2000);
    if (gDecState != 2) { gDecState = 0; return -1; }
    gDecState = 0;
    if (gDecErr) return gDecErr;
    *w = gDecW; *h = gDecH; *rgba = (u32 *)gDecData;
    return 0;
}
int host_quit(void) { return gQuit; }
void host_audio(int op, const void *data, int a, int b)
{
    switch (op) {
    case 0: gAsAsked = 1; if (gAudStreamUp && gAudRate == a && gAudCh == b) break;      // some games re-create their stream several times a second: keep ours
            gAudRate = a; gAudCh = b; gAudOpenReq = 1; gAudStreamUp = 1; break;
    case 1: {
        const unsigned char *p = (const unsigned char *)data; gAsBytes = 1;
        int head = gRingHead, space = (gRingTail - head - 1) & (RING_SIZE - 1);
        if (a > space) a = space & ~1;                       // device is behind: drop the tail of this buffer
        for (int i = 0; i < a; i++) gRing[(head + i) & (RING_SIZE - 1)] = p[i];
        gRingHead = (head + a) & (RING_SIZE - 1);
        break; }
    case 2: break;                                   // a stop lets the few queued milliseconds play out
    case 3: gAudGameVol = a; gAudGameVolMax = b; gAudVolDirty = 1; break;
    }
}

}

// ---------------------------------------------------------------- hold: orientation sensor (discrete events)
// raw 4 = the window's landscape (earpiece on the left), raw 3 = reversed landscape; other values keep the last hold
#include <sensrvchannelfinder.h>
#include <sensrvchannel.h>
#include <sensrvchannelinfo.h>
#include <sensrvdatalistener.h>
#include <sensrvorientationsensor.h>
static volatile int gHoldRaw = 0;
class NgHold : public MSensrvDataListener
{
public:
    NgHold() : ch(0), on(false), failed(false) {}
    CSensrvChannel *ch; bool on, failed;
    void DataReceived(CSensrvChannel &c, TInt count, TInt)
    {
        TPckgBuf<TSensrvOrientationData> pkg;
        for (TInt i = 0; i < count; i++) { if (c.GetData(pkg) != KErrNone) break; gHoldRaw = (int)pkg().iDeviceOrientation; }
    }
    void DataError(CSensrvChannel &, TSensrvErrorSeverity) {}
    void GetDataListenerInterfaceL(TUid, TAny *&aInterface) { aInterface = 0; }
    void openL()
    {
        CSensrvChannelFinder *finder = CSensrvChannelFinder::NewLC();
        RSensrvChannelInfoList list;
        CleanupClosePushL(list);
        TSensrvChannelInfo crit;
        crit.iChannelType = KSensrvChannelTypeIdOrientationData;
        finder->FindChannelsL(list, crit);
        if (list.Count() == 0) User::Leave(KErrNotFound);
        ch = CSensrvChannel::NewL(list[0]);
        CleanupStack::PopAndDestroy(2);
        ch->OpenChannelL();
        ch->StartDataListeningL(this, 1, 1, 0);
    }
};
static NgHold *gHold = 0;
void nghostHoldStart()
{
    if (!gHold) gHold = new NgHold();
    if (!gHold || gHold->on || gHold->failed) return;
    TRAPD(e, gHold->openL());
    char b[100];
    if (e != KErrNone) {
        sprintf(b, "hold: orientation sensor open failed %d - picture stays in the landscape position", e); host_log(b);
        if (gHold->ch) { gHold->ch->CloseChannel(); delete gHold->ch; gHold->ch = 0; }
        gHold->failed = true;
        return;
    }
    gHold->on = true;
    host_log("hold: orientation sensor listening");
}
void nghostHoldStop()
{
    if (!gHold || !gHold->ch) return;
    if (gHold->on) gHold->ch->StopDataListening();
    gHold->ch->CloseChannel();
    delete gHold->ch; gHold->ch = 0; gHold->on = false;
}
int nghostHoldRaw() { return gHoldRaw; }

// ---------------------------------------------------------------- test input at window-server level (same route as a finger)
#include <w32std.h>
#include <coemain.h>
void nghostRawTouch(int type, int ptr, int x, int y)       // type 0 down, 1 move, 2 up
{
    TRawEvent ev;
    ev.Set(type == 0 ? TRawEvent::EButton1Down : (type == 1 ? TRawEvent::EPointerMove : TRawEvent::EButton1Up), x, y, 0, (TUint8)ptr);
    RWsSession &ws = CCoeEnv::Static()->WsSession();
    ws.SimulateRawEvent(ev);
    ws.Flush();
}

void nghostRawKey(int scan, int down)
{
    TRawEvent ev;
    ev.Set(down ? TRawEvent::EKeyDown : TRawEvent::EKeyUp, scan);
    RWsSession &ws = CCoeEnv::Static()->WsSession();
    ws.SimulateRawEvent(ev);
    ws.Flush();
}

// ---------------------------------------------------------------- hardware volume keys (remote-control target API)
#include <remconcoreapitargetobserver.h>
#include <remconcoreapitarget.h>
#include <remconinterfaceselector.h>
static volatile int gVolSteps = 0;
class NgRemCon : public CActive, public MRemConCoreApiTargetObserver
{
public:
    NgRemCon() : CActive(EPriorityStandard), iSel(0), iCore(0) { CActiveScheduler::Add(this); }
    ~NgRemCon() { Cancel(); delete iSel; }
    void OpenL() { iSel = CRemConInterfaceSelector::NewL(); iCore = CRemConCoreApiTarget::NewL(*iSel, *this); iSel->OpenTargetL(); }
    void MrccatoCommand(TRemConCoreApiOperationId aOp, TRemConCoreApiButtonAction aAct)
    {
        if (aOp != ERemConCoreApiVolumeUp && aOp != ERemConCoreApiVolumeDown) return;
        if (aAct == ERemConCoreApiButtonPress || aAct == ERemConCoreApiButtonClick) gVolSteps += (aOp == ERemConCoreApiVolumeUp) ? 1 : -1;
        if (!IsActive()) {
            if (aOp == ERemConCoreApiVolumeUp) iCore->VolumeUpResponse(iStatus, KErrNone); else iCore->VolumeDownResponse(iStatus, KErrNone);
            SetActive();
        }
    }
    void RunL() {}
    void DoCancel() {}
private:
    CRemConInterfaceSelector *iSel;
    CRemConCoreApiTarget *iCore;
};
static NgRemCon *gRemCon = 0;
void nghostVolumeKeysStart()
{
    if (gRemCon) return;
    gRemCon = new NgRemCon();
    TRAPD(e, gRemCon->OpenL());
    char b[80]; sprintf(b, "keys: volume keys target open %d", e); host_log(b);
}
void nghostVolumeInject(int n) { gVolSteps += n; }   // autotest: as if the side keys were pressed
int nghostVolumeSteps() { int n = gVolSteps; gVolSteps = 0; return n; }

// ---------------------------------------------------------------- game thread
static char gRunDir[300], gRunApp[100], gRunNames[300];
static RThread gThread;
static bool gThreadOpen = false;

extern "C" void ng_fault_report(void *sp, int type);
// a fault (bad memory access, undefined instruction) in old game code: log where it happened before the thread dies
static void gameExcHandler(TExcType aType)
{
    static int once = 0;
    if (!once++) { int marker; ng_fault_report(&marker, (int)aType); }
    User::Panic(_L("NG-FAULT"), (TInt)aType);
}
static TInt gameThreadFn(TAny *)
{
    CTrapCleanup *tc = CTrapCleanup::New();
    User::SetExceptionHandler(gameExcHandler, 0xffffffff);
    int r = ng_run(gRunDir, gRunApp, gRunNames);
    delete tc;
    return r;
}
bool nghostStart(const char *dir, const char *app, const char *names)
{
    if (gThreadOpen) return false;
    strncpy(gRunDir, dir, sizeof(gRunDir) - 1); strncpy(gRunApp, app, sizeof(gRunApp) - 1); strncpy(gRunNames, names, sizeof(gRunNames) - 1);
    nghostResetRun();
    if (gHeap) { gHeap->Close(); gHeap = 0; }
    // The game's heap lives in an executable chunk: some old games copy or generate code into allocated memory and run it
    // (Crash Nitro Kart's sound mixer), which an ordinary heap on this phone does not allow.
    gHeap = 0;
    {
        RChunk hc;
        TInt hr = hc.CreateLocalCode(0x1000000, 0x3000000);
        if (hr == KErrNone) {
            gHeap = UserHeap::ChunkHeap(hc, 0x1000000, 0x100000, 0x3000000);
            if (!gHeap) { hc.Close(); host_log("heap in an executable chunk failed - ordinary heap"); }
        } else { char hb[80]; sprintf(hb, "executable heap chunk failed: %d - ordinary heap", (int)hr); host_log(hb); }
    }
    if (!gHeap) gHeap = UserHeap::ChunkHeap(NULL, 0x100000, 0x3000000);
    if (!gHeap) host_log("private game heap could not be created - using the process heap");
    ng_state = 1;
    static int seq = 0;
    TBuf<32> name; name.Format(_L("NGageGame%d"), ++seq);
    TInt r = gThread.Create(name, gameThreadFn, 0x40000, &User::Allocator(), 0);
    if (r != KErrNone) { char b[80]; sprintf(b, "game thread create failed: %d", r); host_log(b); ng_state = 4; return false; }
    gThreadOpen = true;
    gThread.SetPriority(EPriorityLess);          // below the interface thread: touch, screen updates and sound feeding always get the CPU first
    gThread.Resume();
    return true;
}
// 0 = still running, 1 = ended (details logged)
extern "C" void ng_fault_regs(const unsigned *regs, int n);
int nghostPoll()
{
    if (!gThreadOpen) return 1;
    if (gThread.ExitType() == EExitPending) return 0;
    char b[200]; TBuf8<40> cat; cat.Copy(gThread.ExitCategory());
    sprintf(b, "game thread ended: exit type %d reason %d category '%s' (type 0 kill, 1 terminate, 2 panic)", (int)gThread.ExitType(), (int)gThread.ExitReason(), (const char *)cat.PtrZ());
    host_log(b);
    if (gThread.ExitType() == EExitPanic) { TBuf8<256> c; gThread.Context(c); if (c.Length() >= 4) ng_fault_regs((const unsigned *)c.Ptr(), c.Length() / 4); else host_log("FAULT registers: thread context not available"); }
    if (gThread.ExitType() == EExitPanic) { host_log("last imports called before the panic (newest first):"); ng_dump_trace(); ng_state = 4; }
    gThread.Close();
    gThreadOpen = false;
    for (int i = 0; i < 32; i++) if (gFiles[i]) { fclose(gFiles[i]); gFiles[i] = 0; }
    nghostAudioClose();
    if (gHeap) { char b2[80]; TInt biggest = 0; sprintf(b2, "game heap at exit: %d bytes in use", (int)(gHeap->Size() - gHeap->Available(biggest))); host_log(b2); gHeap->Close(); gHeap = 0; }
    return 1;
}
void nghostStop()
{
    if (!gThreadOpen) return;
    gQuit = 1;
    for (int i = 0; i < 150 && gThread.ExitType() == EExitPending; i++) User::AfterHighRes(20000);
    if (gThread.ExitType() == EExitPending) { host_log("game thread did not stop in 3 s - killing it"); gThread.Kill(-1); }
    nghostPoll();
}
bool nghostRunning() { return gThreadOpen; }
