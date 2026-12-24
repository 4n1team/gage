// N-Gage - launcher + runner for the N-Gage compatibility layer (Nokia 808 PureView, Symbian Belle).
// UID3 0xE0A11841. One QGLWidget: the 640x360 UI (launcher list or the N-Gage skin) is painted upright into a QImage and
// shown as a texture; the game's 176x208 frame is a second texture drawn at 1.5x inside the skin. Reversed landscape = the
// same quads rotated by 180 degrees. The game itself runs on its own thread (nghost.cpp); nothing here touches it directly.
#include "ngstick.h"
#include <QApplication>
#include <QtOpenGL/QGLWidget>
#include <QPainter>
#include <QPainterPath>
#include <QImage>
#include <QFile>
#include <QDir>
#include <QFileInfo>
#include <QTouchEvent>
#include <QMouseEvent>
#include <QKeyEvent>
#include <QTimerEvent>
#include <QElapsedTimer>
#include <QTime>
#include <QStringList>
#include <QSet>
#include <QDesktopWidget>
#include <QTextStream>
#ifdef GAGE_DEV_NET
#include <QNetworkAccessManager>
#endif
#ifdef GAGE_DEV_NET
#include <QNetworkRequest>
#endif
#ifdef GAGE_DEV_NET
#include <QNetworkReply>
#endif
#include <QEventLoop>
#include <QTimer>
#ifdef GAGE_DEV_NET
#include <QUrl>
#endif
#ifdef GAGE_DEV_NET
#include <QNetworkConfigurationManager>
#endif
#ifdef GAGE_DEV_NET
#include <QNetworkConfiguration>
#endif
#ifdef GAGE_DEV_NET
#include <QNetworkSession>
#endif
#include <hwrmvibra.h>
#include <touchfeedback.h>
#include <mdaaudiooutputstream.h>
#include <mda/common/audio.h>
#include <centralrepository.h>
#include <math.h>
#include <stdio.h>
#include <string.h>
#ifdef Q_OS_SYMBIAN
#include <eikenv.h>
#include <eikappui.h>
#include <aknappui.h>
#include <e32std.h>
#include <e32keys.h>
#include <w32std.h>
#include <hal.h>
static int halState(HALData::TAttribute a) { TInt v = -1; if (HAL::Get(a, v) != KErrNone) v = -1; return v; }   // perf line: is the display on?
#endif
#include "nghost.h"
#include "ngimport.h"
#include <QThread>
#include <QMutex>
#include "ng_host.h"
extern "C" int ng_keylog;
extern "C" int ng_speed_original;                       // core: 0 smooth, 1 original frame pacing; set before every start
extern "C" int ng_speed_has_modes(const char *appname); // 1: both modes checked for this game

static void LOG(const QString &s) { nghostLog(s.toUtf8().constData()); }

static const char *KVs =
    "attribute vec2 aPos;\nattribute vec2 aTex;\nvarying vec2 vTex;\n"
    "void main() { gl_Position = vec4(aPos, 0.0, 1.0); vTex = aTex; }\n";
static const char *KFs =
    "precision mediump float;\nuniform sampler2D uTex;\nvarying vec2 vTex;\n"
    "void main() { gl_FragColor = texture2D(uTex, vTex); }\n";

#include <QHash>
#include "ngkeys.h"
#include "ngkeys_ergo.h"
#include "ngpad.h"
// ---------------------------------------------------------------- 0.6.3: finding games the user put anywhere (ngimport.c), off the UI thread
extern "C" char nghostDrive();
static QString R(const char *rest) { return QString(QChar(nghostDrive())) + ":" + rest; }       // our data drive + path
// 0.6.79: everything of ours lives in the app's private folder, so the phone removes it on uninstall.
// A() = what the package installs (install drive); S() = settings, button maps, log (E: when there is a card).
extern "C" const char *nghostStore();
static QString A(const char *rest) { return R("/private/e0a11841/data") + rest; }
static QString S(const char *rest) { return QString::fromLatin1(nghostStore()) + rest; }
// settings of 0.6.78 and older sat in <drive>:/AN1/ngage: copy each one once, the old files stay as they are
static void migrateSettings()
{
    static const char *const names[] = { "volume", "skin", "scale", "vibra", "bare", "haskeys", "layoutmode", "rotation", "hwkeys", 0 };
    static const char drives[] = "EFDGC";
    QDir().mkpath(S(""));
    for (int i = 0; names[i]; i++) {
        const QString to = S("/") + names[i] + ".txt";
        if (QFile::exists(to)) continue;
        for (int d = 0; drives[d]; d++) {
            const QString from = QString(QChar(drives[d])) + ":/AN1/ngage/" + names[i] + ".txt";
            if (QFile::exists(from)) { const bool ok = QFile::copy(from, to); nghostLog(QString("settings: %1 -> %2 %3").arg(from).arg(to).arg(ok ? "ok" : "FAILED").toUtf8().constData()); break; }
        }
    }
}
// the button map of one game, kept by the game folder's full path; an older pad.txt in that folder is copied once
static QString padFile(const QString &gameDir)
{
    QString key = gameDir; key.replace(':', '_').replace('/', '_');
    const QString to = S("/pads/") + key + ".txt";
    QDir().mkpath(S("/pads"));
    if (!QFile::exists(to) && QFile::exists(gameDir + "/pad.txt")) QFile::copy(gameDir + "/pad.txt", to);
    return to;
}
static QString gGamesDir() { return QString::fromLatin1(ngi_library()); }   // 0.0.12: E:, F: or C:/Data, whichever the phone has
static double freeBytes(const char *path)       // its own file session: called from the import thread
{
    RFs fs; if (fs.Connect() != KErrNone) return -1;
    TVolumeInfo vi; TInt d = 0; const TInt r = RFs::CharToDrive(TChar((TUint)(unsigned char)path[0]), d) == KErrNone ? fs.Volume(vi, d) : KErrNotFound;
    fs.Close(); return r == KErrNone ? (double)vi.iFree : -1.0;
}
static QString gInboxDir() { return QDir::cleanPath(gGamesDir() + "/../inbox"); }   // the library: games, inbox (drop anything here), packages; no ".." on Symbian
static QString gGamesDirShown() { QString t = gGamesDir(); t.replace('/', '\\'); return t; }
// 0.0.12: how to get there. C:/Data is not a USB drive: the phone's File manager shows it as the phone memory
static const char *const *putHints() { static const char *const usb[] = { "Connect the phone by USB", "or use the File manager.", "One folder, .zip or .sis per game.", "Unpack .rar / .7z on a computer.", 0 };
    static const char *const mem[] = { "Open the phone's File manager:", "phone memory, GAGE, games.", "One folder, .zip or .sis per game.", "Unpack .rar / .7z on a computer.", 0 };
    return gGamesDir().startsWith("C:") ? mem : usb; }
class ImportThread : public QThread {
public:
    QMutex mx; QStringList msgs; ngi_stats st; QString one; bool full; ImportThread() : full(false) {}
    static void cb(void *c, const char *m) { ImportThread *t = (ImportThread *)c; QMutexLocker l(&t->mx); t->msgs << QString::fromUtf8(m); nghostLog(m); }
    void run() {
        memset(&st, 0, sizeof st);
        if (!one.isEmpty()) { const QByteArray dd = gGamesDir().toUtf8(); ngi_import_file(one.toUtf8().constData(), dd.constData(), &st, cb, this); return; }
        // 13.12: our own games folder E:/GAGE/games (folders stay where they are, .zip/.sis unpack there)
        if (!full) { ngi_scan_library(&st, cb, this); return; }
        // empty list + OK: the old search over the whole memory card and phone memory (folders, System/Apps dumps, .zip, .sis)
        static const char *const roots[] = { "E:", "F:", "C:/Data", 0 };
        { const QByteArray dd = gGamesDir().toUtf8(); ngi_scan(roots, dd.constData(), &st, cb, this); }
    }
};
// ---------------------------------------------------------------- 0.6.8: the phone's vibra motor - a short tick on every on-screen button press, and the games' own vibration
#include "gage_ver.h"
static bool gOldSet = false; static QString gLastGame, gLastCode;   // for "Report a bug"   // autotest: the pre-09.12 settings look, for before/after shots
static bool gVibraLocked = false;   // the phone refused the last pulse with KErrLocked (the factory lock while a charger is connected)
static CHWRMVibra *gVibra = 0; static bool gVibraTried = false, gTickOn = false, gTickStrong = false, gGameVibraOn = false;
// 13.12: the phone's own switch (profile "Vibrating alert", HWRM cenrep 0x10200C8B key 1); off = every StartVibraL is refused
#include <centralrepository.h>
static int phoneVibraOn()
{
    static CRepository *cr = 0; static bool tried = false;
    if (!tried) { tried = true; TRAPD(e, cr = CRepository::NewL(TUid::Uid(0x10200C8B))); (void)e; }
    TInt v = 1; if (cr) cr->Get(1, v); return v ? 1 : 0;
}
static bool vibra(int ms, int intensity)      // true = the motor took it
{
    if (!gVibraTried) { gVibraTried = true; TRAPD(err, gVibra = CHWRMVibra::NewL()); LOG(QString("vibra: motor %1 (err %2)").arg(gVibra ? "ready" : "not available").arg(err)); }
    if (!gVibra) return false;
    if (ms <= 0) { TRAP_IGNORE(gVibra->StopVibraL()); return true; }   // 0 = stop
    QElapsedTimer vt; vt.start();
    TRAPD(ve, if (intensity > 0) gVibra->StartVibraL(ms, qMin(intensity, 100)); else gVibra->StartVibraL(ms));     // 0 = the phone's own strength
    gVibraLocked = (ve == -22);
    static int nerr = 0; if (ve && nerr++ < 3) LOG(QString("vibra: refused by the phone (err %1), profile vibra %2").arg(ve).arg(phoneVibraOn()));
    if (vt.elapsed() > 8) LOG(QString("vibra: StartVibraL took %1 ms").arg(vt.elapsed()));
    return ve == KErrNone;
}
// 0.0.12: a game's vibration. The game runs on a thread of its own, the motor belongs to the interface thread: the wish is left here
// and carried out by the timer. A new pulse replaces the old one, nothing adds up; it stops with the game and in the background.
static QMutex gGvMx; static bool gGvWish = false; static int gGvMs = 0, gGvInt = 0; static bool gGvOn = false; static QElapsedTimer gGvT; static int gGvLen = 0;
static void gameVibraStop() { { QMutexLocker l(&gGvMx); gGvWish = false; } if (gGvOn) { gGvOn = false; vibra(0, 0); LOG("vibra: game pulse stopped"); } }
static bool gameVibraActive() { if (gGvOn && gGvT.elapsed() >= gGvLen) gGvOn = false; return gGvOn; }
static void gameVibraPump(bool allowed)
{
    int ms, in; { QMutexLocker l(&gGvMx); if (!gGvWish) return; gGvWish = false; ms = gGvMs; in = gGvInt; }
    if (ms <= 0) { if (gGvOn) { gGvOn = false; vibra(0, 0); } return; }
    if (!allowed || !gGameVibraOn) return;
    gGvLen = qMin(ms, 5000); gGvT.start(); gGvOn = vibra(gGvLen, in);
}
// button tick: the system's own touch feedback (short, crisp, follows the phone's tactile setting); vibra 12 ms only if it is not there
static MTouchFeedback *gFb = 0; static bool gFbTried = false;
static void tick()
{
    if (!gFbTried) { gFbTried = true; gFb = MTouchFeedback::Instance(); if (!gFb) { TRAPD(e, gFb = MTouchFeedback::CreateInstanceL()); (void)e; } LOG(QString("tick: touch feedback %1").arg(gFb ? "system" : "missing, vibra fallback")); }
    // 12.12: the owner felt nothing on the pad in games (normal profile). The system feedback depends on the phone's tactile setting and
    // on the control under the finger, so the pad's own tick goes to our motor, always; "Tick" in GAGE settings switches it.
    // 0.0.12: one tick, not two. A user felt "lots of vibration": the system feedback and a full 40 ms motor pulse came together.
    // Soft = the system feedback, a short weak pulse where there is none; Strong = the motor, the feedback only if the motor refuses.
    if (gameVibraActive()) return;       // the game is vibrating right now: do not cut it or add to it
    if (gTickStrong) { if (vibra(40, 100)) return; }
    else if (!gFb || !gFb->TouchFeedbackSupported()) { vibra(12, 40); return; }
    if (gFb) { TRAPD(fe, gFb->InstantFeedback(ETouchFeedbackBasic)); (void)fe; }   // 20.12: the motor refuses (KErrLocked) on the 808; the system feedback is accepted
}

// ---------------------------------------------------------------- 0.6.15: interface sounds and haptic patterns, in step with each other
// Sounds are 16 kHz mono WAVs from _skin/ui/. A pattern's ticks are timed from the sound's real playback position (stream Position()),
// not from a timer, so they land on the sound; with no sound (off, silent profile, autotest) the clock drives them.
static bool gUiSndOn = true, gUiMuted = false; static int gUiVol = 50;
// 10.12: the phone's own volume is the ceiling: the active profile's ringing volume (1..10, Profiles key 0x7E000002), our scale on top.
// We can read it but not write it (that needs WriteDeviceData), so the side keys move our scale under that ceiling.
static int gSysVol = 100;
static int sysVolume()
{
    static CRepository *cr = 0; static bool tried = false;
    if (!tried) { tried = true; TRAPD(e, cr = CRepository::NewL(TUid::Uid(0x101F8798))); (void)e; }
    TInt prof = 0, v = 10; if (!cr) return 100;
    cr->Get(0x7E000001, prof); if (prof == 1) return 0;          // Silent profile: silence
    if (cr->Get(0x7E000002, v) != KErrNone) return 100;
    return v < 0 ? 0 : (v > 10 ? 100 : v * 10);
}
static bool silentProfile()
{
    static CRepository *cr = 0; static bool tried = false;
    if (!tried) { tried = true; TRAPD(e, cr = CRepository::NewL(TUid::Uid(0x101F8798))); (void)e; }
    TInt prof = 0; if (cr) cr->Get(0x7E000001, prof);
    return prof == 1;   // 1 = Silent
}
// The stream runs all the time in the menu, fed 40 ms chunks (silence or the current sound, mixed in software at our volume):
// starting a sound is then just moving a cursor, no device restart (restarting cost 60-160 ms on the 808).
// It stops while a game runs (the game has its own stream) and resumes in the menu.
class UiAudio : public MMdaAudioOutputStreamCallback {
public:
    enum { KChunk = 640 };   // samples, 40 ms at 16 kHz
    CMdaAudioOutputStream *s; bool open, running, paused; QHash<QString, QByteArray> pcm; TMdaAudioDataSettings st;
    QByteArray cur; int curPos; qint64 written, curStartSample; short buf[2][KChunk]; TPtrC8 ptr[2]; int next, inFlight;
    UiAudio() : s(0), open(false), running(false), paused(false), curPos(0), written(0), curStartSample(-1), next(0), inFlight(0), wantPause(false) {}
    void init() {
        static const char *const names[] = { "nav", "select", "back", "play", "error", "hint", "scan_done", "splash", 0 };
        for (int i = 0; names[i]; i++) load(names[i], QString(A("/_skin/ui/gage_%1.wav")).arg(names[i]));
        load("cry", A("/_skin/ui/gage_cry.wav"));
        TRAPD(e, s = CMdaAudioOutputStream::NewL(*this)); if (!s) { LOG(QString("uisnd: no stream (err %1)").arg(e)); return; }
        st.Query(); st.iSampleRate = TMdaAudioDataSettings::ESampleRate16000Hz; st.iChannels = TMdaAudioDataSettings::EChannelsMono; st.iFlags = TMdaAudioDataSettings::ENoNetworkRouting; st.iVolume = 0;
        s->Open(&st);
    }
    void load(const QString &name, const QString &path) {
        QFile f(path); if (!f.open(QIODevice::ReadOnly)) return; QByteArray d = f.readAll(); int i = d.indexOf("data");
        if (i < 0 || i + 8 > d.size()) return; QByteArray a = d.mid(i + 8);
        const int div = (name == "cry") ? 4 : 3;   // live test: the cry -12 dB, menu sounds -9.5 dB (then our volume on top)
        short *q = (short *)a.data(); int pk0 = 0, pk = 0;
        for (int k = 0; k < a.size() / 2; k++) { pk0 = qMax(pk0, qAbs((int)q[k])); q[k] = (short)(q[k] / div); pk = qMax(pk, qAbs((int)q[k])); }
        LOG(QString("uisnd: %1 file peak %2 dB, after gain %3 dB").arg(name).arg(20 * log10(qMax(pk0, 1) / 32768.0), 0, 'f', 1).arg(20 * log10(qMax(pk, 1) / 32768.0), 0, 'f', 1));
        pcm.insert(name, a);
    }
    void fill(short *b) {
        const bool audible = gUiSndOn && !gUiMuted && !silentProfile();
        const int vol = audible ? qMin(100, gUiVol * gSysVol / 50) : 0;   // 0..100: our scale under the phone's volume
        const short *src = (const short *)cur.constData(); const int n = cur.size() / 2;
        for (int k = 0; k < KChunk; k++) {
            int v = 0;
            if (curPos < n) { if (curPos == 0 && curStartSample < 0) curStartSample = written + k; v = src[curPos++] * vol / 100; }
            b[k] = (short)v;
        }
        written += KChunk;
    }
    void pump() {
        while (open && !paused && inFlight < 2) {
            fill(buf[next]); ptr[next].Set((const TUint8 *)buf[next], KChunk * 2);
            TRAPD(e, s->WriteL(ptr[next])); if (e != KErrNone) { LOG(QString("uisnd: write err %1").arg(e)); return; }
            next ^= 1; inFlight++; running = true;
        }
    }
    void MaoscOpenComplete(TInt e) {
        open = (e == KErrNone);
        if (open) { TRAP_IGNORE(s->SetAudioPropertiesL(TMdaAudioDataSettings::ESampleRate16000Hz, TMdaAudioDataSettings::EChannelsMono)); s->SetVolume(s->MaxVolume()); }
        LOG(QString("uisnd: stream %1 (err %2), %3 sounds").arg(open ? "open" : "FAILED").arg(e).arg(pcm.count()));
        pump();
    }
    bool wantPause;
    void MaoscBufferCopied(TInt e, const TDesC8 &) { if (inFlight > 0) inFlight--;
        if (wantPause && curPos >= cur.size() / 2) { wantPause = false; paused = true; if (running) s->Stop(); return; }   // in a game: stop once the sound is out
        if (e == KErrNone) pump(); }
    void MaoscPlayComplete(TInt e) { running = false; inFlight = 0; written = 0; curStartSample = -1; curPos = cur.size() / 2;
        if (!paused && open && e != KErrCancel) { LOG(QString("uisnd: stream ended (err %1), restarting").arg(e)); pump(); } }
    bool play(const QString &name) {
        if (!open || !pcm.contains(name)) return false;
        cur = pcm.value(name); curPos = 0; curStartSample = -1;
        if (name == "cry" || name == "play") LOG(QString("uisnd: play %1 at volume %2% x phone %4%%3").arg(name).arg(gUiVol).arg(gUiSndOn && !gUiMuted && !silentProfile() ? "" : " (silent)").arg(gSysVol));
        if (!running) pump();
        return true;
    }
    // how long the current sound has really been playing (ms), from the stream's own position; -1 before it reaches the speaker
    qint64 posMs() const {
        if (!running || curStartSample < 0) return -1;
        const qint64 played = (qint64)(s->Position().Int64() * 16 / 1000);   // samples
        return played < curStartSample ? 0 : (played - curStartSample) / 16;
    }
    void pause(bool p) { if (p) { if (!paused) wantPause = true; } else { wantPause = false; if (paused) { paused = false; pump(); } } }
};
static UiAudio *gSnd = 0;
// pattern: list of (ms, strength 0 light / 1 basic / 2 strong); runs off the sound's playback position when it plays
struct FxTick { int at, kind; };
static QList<FxTick> gFxQ; static qint64 gFxT0 = 0; static bool gFxOnSound = false;
static void fxHaptic(int kind)
{
    if (!gTickOn) return;
    if (kind >= 2 && gTickStrong) { vibra(25, 100); return; }
    tick();   // system feedback; light uses it too (the 808 plays Basic and Sensitive alike)
    (void)kind;
}
static void fx(const char *sound, const QList<FxTick> &ticks, qint64 now)
{
    QElapsedTimer pt; pt.start();
    gFxOnSound = gSnd && sound && gSnd->play(QString::fromLatin1(sound));
    if (pt.elapsed() > 10) LOG(QString("fx: starting sound %1 took %2 ms").arg(sound).arg(pt.elapsed()));
    gFxT0 = now; gFxQ = ticks;
    while (!gFxQ.isEmpty() && gFxQ.first().at == 0) { fxHaptic(gFxQ.first().kind); gFxQ.removeFirst(); }   // the first tick goes with the touch, at once
}
static void fxStep(qint64 now)
{
    if (gFxQ.isEmpty()) return;
    qint64 t = now - gFxT0;
    if (gFxOnSound) { const qint64 p = gSnd->posMs(); if (p >= 0) t = p; else if (t < 400) return; }
    while (!gFxQ.isEmpty() && gFxQ.first().at <= t) { LOG(QString("fx: tick %1 due %2 ms, at %3 ms (%4)").arg(gFxQ.first().kind).arg(gFxQ.first().at).arg(t).arg(gFxOnSound ? "sound position" : "clock")); fxHaptic(gFxQ.first().kind); gFxQ.removeFirst(); }
}
static QList<FxTick> ticks1(int kind) { QList<FxTick> l; FxTick a = { 0, kind }; l << a; return l; }
static unsigned gOldTex = 0; static qint64 gTransT0 = 0; static int gTransDir = 0;   // menu screen change: old picture slides out, new slides in (180 ms)
static QImage gUiPrev;   // what the UI texture holds now (cleared when GL starts over)
static int gStartIdx = -1; static qint64 gStartAt = 0;
static QList<FxTick> gCryTicks; static int gCryStart = 380;
// called by the core, on the game thread, when a game drives the old vibra API (VibraCtrl): the game's length; its strength, or 0 = the phone's own
extern "C" void nghostVibra(int ms, int intensity) { QMutexLocker l(&gGvMx); gGvMs = ms; gGvInt = intensity; gGvWish = true; }
struct Game { QString name, dir, app, status; int preset; QImage cover; bool coverIsShot; };
static QImage aifIcon(const QString &dir);
// what is known about each game: file name of its .app (lower case), title, key preset, status shown in the list
struct GameInfo { const char *app; const char *title; const char *preset; const char *status; };
#include "nggames.h"
#include "ngtitles.h"
enum { ScanUp = 0x10, ScanDown = 0x11, ScanLeft = 0x0e, ScanRight = 0x0f, ScanOk = 0xa7 };

static int scanByName(const QString &n)
{
    if (n == "up") return ScanUp; if (n == "down") return ScanDown; if (n == "left") return ScanLeft; if (n == "right") return ScanRight;
    if (n == "ok") return ScanOk; if (n == "softleft") return 0xa4; if (n == "softright") return 0xa5;
    if (n == "*") return 0x85; if (n == "#") return 0x7f; if (n == "c") return 0x01;
    if (n.size() == 1 && n[0].isDigit()) return n[0].unicode();
    return 0;
}

class NgView : public QGLWidget
{
public:
    NgView();
    void setVolumePublic(int v) { setVolume(v, false); }
protected:
    void initializeGL();
    void paintEvent(QPaintEvent *);
    bool event(QEvent *e);
    void timerEvent(QTimerEvent *);
private:
    void scanGames();
    void paintUi();
    void uploadUi(); QImage settingsPic(), creditsPic(), reportPic(); void saveReport(); void paintSettings3(QPainter &q);
    void startGame(int idx);
    void startGameDir(const QString &dir);
    void gameEnded();
    void touches(const QList<QPointF> &pts, bool released);
    void setKeys(const QList<int> &scans);
    void drawQuad(float x, float y, float w, float h, float u1, float v1, bool turned = false);
    void paintLauncher(QPainter &p);
    void paintPortraitPad(QPainter &p);
    void paintPortraitPadRaw(QPainter &p);
    QHash<QString, QImage> iPadCache;
    void paintMap(QPainter &p);
    void paintBadges(QPainter &p);
    void mapTouches(const QList<QPointF> &pts, bool released);
    void mapTap(const QPointF &p);
    void setMap(bool on);
    void setLayout(bool portrait);
    void gameFilter();
    bool stickDir(const QPointF &p, QString &id) const;
    int mapDefault(const QString &button) const;
    int uiW() const { return iPortrait ? 360 : 640; }
    int uiH() const { return iPortrait ? 640 : 360; }
    QRect picture() const { return iPortrait ? KPicP : KPicL; }
    bool floating() const { return iPortrait || ergo(); }
    bool full() const { return iPreset >= 0 && iPreset < KPresetCount && !strcmp(KPresets[iPreset].name, "full"); }
    int iLayoutMode; qint64 iTurnSince; bool iPortrait, iMap, iSwallow; int iPreset; qint64 iHoldSince; QString iMapSel; QPointF iMapPoint; bool iMapPress;
    PadMap iPad; QSet<QString> iLit; QHash<QString, qint64> iFade;   // released keys stay drawn pressed until this time (2-3 frames, no fade)
    bool shown(const QString &id) const { return iLit.contains(id) || iFade.value(id) > iClock.elapsed(); }
    QVector<Key> iPortKeys, iPortOv;
    QPointF mapPoint(const QPointF &p) const;

    bool iGlReady, iInGame, iOverlay, iRot180, iUiDirty, iWantShot;
    QString iShotPath;
    unsigned iProg, iUiTex, iGameTex, iUiTexB;   // two UI textures used in turn: writing one the GPU still reads stalled 90 ms
    int iLocTex;
    QImage iUi, iSkinIdle, iSkinPressed, iSkinOvl, iSkinOvlPressed;
    QImage iDpadImg[9]; QPoint iDpadPos[9]; void buildDpad();   // d-pad tilted to 8 sides + OK: the skin's sprites, or cut out of its pressed picture
    const Key *iKeys; int iNKeys; int iVolume; qint64 iVolShowUntil; int iTouchLog; int iTMap;
    void keyPressEvent(QKeyEvent *e);
    void keyReleaseEvent(QKeyEvent *e);
    int hwScan(QKeyEvent *e) const;   // physical key (E6/E7 QWERTY, d-pad) -> N-Gage scancode, 0 = not ours
    QList<int> iHw;                   // scancodes held on the physical keyboard
    QHash<int, QString> iHwMap;       // learned physical keys (Qt key, from iCode) -> N-Gage button id; E:/AN1/ngage/hwkeys.txt
    void loadHwMap();
    QRect fitRect() const { int w = qMax(1, width()), h = qMax(1, height()), vw = w, vh = w * 9 / 16; if (vh > h) { vh = h; vw = h * 16 / 9; } return QRect((w - vw) / 2, (h - vh) / 2, vw, vh); }
    void setVolume(int v, bool save);
    void loadSkin(int preset);
    void loadOverlay();
    QString skinDir() const;
    QList<Game> iGames;
    int iSel;
    // 0.6.2: cartridge carousel (landscape launcher), skin hidden on phones with keys, perf counters
    float iCar; int iCur; bool iHwSeen, iWantMap; int iBareMode; int iPressSlot; int iScaleMode;
    void launcherKey(int sc);
    qint64 iSplashT0; int iSplashF; QImage iSplashImg; QImage iSplashLo[10]; bool iSplashLoOk; qint64 iSplashLast; int iSplashLate; bool splashOn() const { return iSplashF >= 0; }
    bool iM3; QHash<QString, QImage> iA; QHash<int, QImage> iRowCache;
    bool loadMenu3(); void paintMenu3(QPainter &p); void paintMenu3P(QPainter &p); void menu3Key(int sc); void menu3Tap(float x, float y); int menu3Slot(float x, float y) const;
    int menu3Rows() const; int menu3Max() const; void menu3Visible(); void drawLed(QPainter &p, int x, int y, int kind, bool sel); void startImport(const QString &one, bool full = false);
    QString iBrDir, iAddSource; int iBrPage; void openAddGame(); QStringList brItems() const; int brRows() const; void paintFiles(QPainter &p); void paintAsk(QPainter &p); void paintLocked(QPainter &p); QString iProblem, iProblemNext; void showProblem(); void paintProblem(QPainter &p); void filesTap(float x, float y); void askTap(float x, float y);
    bool carousel() const { return iScreen == 0 && (!iPortrait || iM3); }
    bool bare() const { return iInGame && !iPortrait && !iMap && iBareMode == 0 && iHwSeen; }
    ImportThread *iImport; void importDone();
    QImage iShotBest; int iShotScore, iGameIdx; qint64 iGameStart, iShotNext; void saveCover();
    QImage iMBg, iMInfo; QString iMBgSig, iMInfoSig; QHash<int, QImage> iCart;
    int pfFrames, pfUi, pfPaints; qint64 pfT0, pfMaxPaint, pfMaxGap, pfLast, pfPaintSum;
    QList<int> iDown;                 // scancodes currently held
    unsigned iSeq;
    unsigned short iFrame[256 * 208];
    QString iStatus, iTitle;
    int iPaints;
    QElapsedTimer iClock;
    // autotest
    QStringList iAuto; int iAutoPos; qint64 iAutoNext; int iAutoKeyUp; bool iAutoQuit;
    bool iTapDown; int iTapRow; int iMinute; bool iRotForced; int iPage;
    float iScroll, iVel, iPressY, iLastY, iPressX; bool iPress, iDrag; int iScreen; int iRotMode; int iSkin;
    int iDx, iDy, iDr, iDhit, iDok, iDdead; const Key *iOvKeys; bool iStick, iStickOk, iStickArm, iStickRest; QPointF iStickLand; bool stickTouch(const QPointF &p, double leash, double dead); QPointF iStickO, iStickLast; int iStickSec;
    bool ergo() const { return iSkin == 2; }
    int maxScroll() const { int m = iGames.count() * 54 - (uiH() - 56); return m > 0 ? m : 0; }
    void clampScroll() { if (iScroll < 0) { iScroll = 0; iVel = 0; } if (iScroll > maxScroll()) { iScroll = (float)maxScroll(); iVel = 0; } }
    void launcherTap(float x, float y); bool iExitHeld, iToggleHeld, iSeenTouch, iFetching; int iAutoRawUp;
};

static QGLFormat fmt()
{
    QGLFormat f = QGLFormat::defaultFormat();
    f.setDepth(false); f.setStencil(false); f.setAlpha(false); f.setDoubleBuffer(true); f.setSampleBuffers(false); f.setSwapInterval(0);
    return f;
}

NgView::NgView()
    : QGLWidget(fmt()), iGlReady(false), iInGame(false), iOverlay(false), iRot180(false), iUiDirty(true), iWantShot(false),
      iProg(0), iUiTex(0), iGameTex(0), iLocTex(-1), iSel(-1), iSeq(0), iPaints(0), iAutoPos(0), iAutoNext(0), iAutoKeyUp(0), iAutoQuit(false),
      iTapDown(false), iTapRow(-1), iMinute(-1), iRotForced(false), iPage(0)
{
    iExitHeld = iToggleHeld = false; iSeenTouch = false; iFetching = false; iAutoRawUp = 0;
    iScroll = iVel = iPressY = iLastY = iPressX = 0; iPress = iDrag = false; iScreen = 0; iRotMode = 0; iSkin = 0; iBrPage = 0;
    iCar = 0; iCur = 0; iHwSeen = iWantMap = false; iBareMode = 0; iPressSlot = 0; iScaleMode = 0; iImport = 0; iM3 = false; iSplashT0 = 0; iSplashF = QFile::exists(A("/_skin/ui/splash_f9_hold.png")) && true ? 0 : -1; iShotScore = 0; iGameIdx = -1; iGameStart = iShotNext = 0;
    { QFile zf(S("/scale.txt")); if (zf.open(QIODevice::ReadOnly)) iScaleMode = zf.readAll().trimmed().toInt() % 3; }
    pfFrames = pfUi = pfPaints = 0; pfT0 = pfMaxPaint = pfMaxGap = pfLast = pfPaintSum = 0;
    { // 0.0.11: all vibration is off until the user turns it on. The choice is kept in vibra2.txt; of the old vibra.txt only "interface sounds off" is read
      QFile vf(S("/vibra2.txt")), of(S("/vibra.txt"));
      if (vf.open(QIODevice::ReadOnly)) { const int v = vf.readAll().trimmed().toInt(); gTickOn = !(v & 1); gGameVibraOn = !(v & 2); gUiSndOn = !(v & 4); gTickStrong = gTickOn && (v & 8); }
      else if (of.open(QIODevice::ReadOnly)) gUiSndOn = !(of.readAll().trimmed().toInt() & 4); }
    { QFile bf(S("/bare.txt")); if (bf.open(QIODevice::ReadOnly)) iBareMode = bf.readAll().trimmed().toInt() % 2; }
    iHwSeen = QFile::exists(S("/haskeys.txt"));      // this phone has shown game keys before
    iDx = 94; iDy = 130; iDr = 72; iDhit = 86; iDok = 22; iDdead = 28; iOvKeys = KKeysOverlay; iStick = iStickOk = iStickArm = iStickRest = false; iStickSec = -1;
    iPortrait = iMap = iSwallow = iMapPress = false; iPreset = 0; iHoldSince = 0;
    // 13.12: layout follows the phone's turn by default (AUTO); PORTRAIT / LANDSCAPE fix it
    iLayoutMode = 0; iTurnSince = 0;
    { QFile lf(S("/layoutmode.txt")); if (lf.open(QIODevice::ReadOnly)) iLayoutMode = qBound(0, lf.readAll().trimmed().toInt(), 2); }
    iPortrait = iLayoutMode == 1;
    { QFile sf(S("/skin.txt")); if (sf.open(QIODevice::ReadOnly)) iSkin = sf.readAll().trimmed().toInt() % 4; }
    if (iSkin && !QFile::exists(QString(A("/_skin/%1/default_idle.png")).arg(iSkin == 1 ? "qd" : iSkin == 2 ? "ergo" : "classic"))) iSkin = 0;
    { QFile rf(S("/rotation.txt")); if (rf.open(QIODevice::ReadOnly)) { iRotMode = rf.readAll().trimmed().toInt(); if (iRotMode == 1 || iRotMode == 2) { iRotForced = true; iRot180 = iRotMode == 2; } } }
    if (iPortrait) iRot180 = false;
    iKeys = KPresets[0].keys; iNKeys = KPresets[0].count; iVolume = 60; iVolShowUntil = 0; iTouchLog = 0; iTMap = 0;
    setFocusPolicy(Qt::StrongFocus);
    setAttribute(Qt::WA_AcceptTouchEvents);
    setAttribute(Qt::WA_OpaquePaintEvent);
    setAttribute(Qt::WA_NoSystemBackground);
    setAutoFillBackground(false);
    setAutoBufferSwap(true);
    memset(iFrame, 0, sizeof(iFrame));
    iUi = QImage(640, 360, QImage::Format_RGB16);
    loadSkin(0);
    loadOverlay();
    LOG(QString("ui: GL widget valid=%1, skin images %2x%3 %4 %5 %6").arg(isValid()).arg(iSkinIdle.width()).arg(iSkinIdle.height())
        .arg(!iSkinPressed.isNull()).arg(!iSkinOvl.isNull()).arg(!iSkinOvlPressed.isNull()));
    iM3 = loadMenu3();
    scanGames();
    iClock.start();
    startTimer(16);
    if (gTickOn || gGameVibraOn) vibra(0, 0);                // open the vibra motor now: the first press must not pay for it
    gUiVol = iVolume; gSysVol = sysVolume(); LOG(QString("audio: phone volume %1% at start").arg(gSysVol)); gSnd = new UiAudio; gSnd->init();
    {   // fx.txt: when the cry starts on the splash, and its tick times from the cry's own start (ms): change here, not in code
        FxTick a = { 620, 2 }, b = { 810, 1 }, c = { 1140, 1 }; gCryTicks << a << b << c;
        QFile ff(A("/_skin/ui/fx.txt"));
        const QList<QByteArray> lines = ff.open(QIODevice::ReadOnly) ? ff.readAll().split('\n') : QList<QByteArray>();
        for (int li = 0; li < lines.size(); li++) { const QByteArray &ln = lines[li];
            const QList<QByteArray> w = ln.trimmed().split(' ');
            if (w.value(0) == "cry_start") gCryStart = w.value(1).toInt();
            else if (w.value(0) == "cry_ticks") { gCryTicks.clear(); for (int i = 1; i < w.size(); i++) { FxTick t = { w[i].toInt(), i == 1 ? 2 : 1 }; if (!w[i].isEmpty()) gCryTicks << t; } }
        }
    }
    ngi_set_free(freeBytes); QDir().mkpath(gGamesDir()); QDir().mkpath(gInboxDir()); LOG(QString("data drive %1:, games folder %2").arg(QChar(nghostDrive())).arg(gGamesDir()));
    if (true) {          // look for new games in the background
        startImport(QString());
    }
}

static const char *const KSkinNames[4] = { "gage", "qd", "ergo", "classic" };     // 0 = the installed GΔGE skin in _skin/ itself; others only if their folder exists
QString NgView::skinDir() const
{
    QString d = QString(A("/_skin/%1/")).arg(KSkinNames[iSkin % 4]);
    return QFile::exists(d + "default_idle.png") ? d : QString(A("/_skin/"));
}
void NgView::loadOverlay()
{
    iSkinOvl.load(skinDir() + "ovl.png");
    iSkinOvlPressed.load(skinDir() + "ovlpressed.png");
    if (!iSkinOvl.isNull()) iSkinOvl = iSkinOvl.convertToFormat(QImage::Format_RGB16);
    if (!iSkinOvlPressed.isNull()) iSkinOvlPressed = iSkinOvlPressed.convertToFormat(QImage::Format_RGB16);
}
static const char *const KDpadDirs[9] = { "right", "upright", "up", "upleft", "left", "downleft", "down", "downright", "ok" };
void NgView::buildDpad()
{
    for (int d = 0; d < 9; d++) {
        QImage spr(skinDir() + "dpad_" + KDpadDirs[d] + ".png");
        if (!spr.isNull()) { iDpadImg[d] = spr.convertToFormat(QImage::Format_ARGB32_Premultiplied); iDpadPos[d] = QPoint(8, 44); continue; }
        // no sprites: the pressed sector (or the centre disc) of the "all pressed" picture over the idle one, cut once here, not on every press
        iDpadImg[d] = QImage(); if (iSkinIdle.isNull() || iSkinPressed.isNull()) continue;
        const QRect box(iDx - iDr - 2, iDy - iDr - 2, 2 * iDr + 4, 2 * iDr + 4);
        QImage o = iSkinIdle.copy(box).convertToFormat(QImage::Format_RGB16); QPainter q(&o); q.setRenderHint(QPainter::Antialiasing);
        QPainterPath path; const double cx = iDx - box.x(), cy = iDy - box.y();
        if (d == 8) path.addEllipse(QPointF(cx, cy), iDok + 1, iDok + 1);
        else { QPainterPath outer, inner; outer.moveTo(cx, cy); outer.arcTo(QRectF(cx - iDr, cy - iDr, 2 * iDr, 2 * iDr), d * 45.0 - 22.5, 45.0); outer.closeSubpath();
            inner.addEllipse(QPointF(cx, cy), iDdead - 1, iDdead - 1); path = outer.subtracted(inner); }
        q.setClipPath(path); q.drawImage(0, 0, iSkinPressed, box.x(), box.y(), box.width(), box.height()); q.end();
        iDpadImg[d] = o; iDpadPos[d] = box.topLeft();
    }
}
// default skin, games without digits (test layout): soft keys, then a big 5 over a big 7. Pictures: tools/skin57.py
static const Key KKeysGage57[] = { { "end", 0x0, 0, 458, 30, 58, 46, 1, 1 }, { "123", 0x0, 0, 578, 30, 60, 46, 2, 1 }, { "softleft", 0xa4, 0, 458, 78, 90, 52, 0, 1 }, { "softright", 0xa5, 0, 548, 78, 90, 52, 0, 1 }, { "5", 0x35, 1, 548, 182, 48, 0, 0, 0 }, { "7", 0x37, 1, 548, 283, 48, 0, 0, 0 } };
static Key gGageOv[12];
void NgView::loadSkin(int preset)
{
    if (preset < 0 || preset >= KPresetCount) preset = 0;
    QString base = skinDir() + KPresets[preset].name;
    QImage a(base + "_idle.png"), b(base + "_pressed.png");
    if (a.isNull() || b.isNull()) { preset = 0; a.load(A("/_skin/idle.png")); b.load(A("/_skin/pressed.png")); }
    iSkinIdle = a.isNull() ? a : a.convertToFormat(QImage::Format_RGB16); iSkinPressed = b.isNull() ? b : b.convertToFormat(QImage::Format_RGB16);
    const Preset *ps = ergo() ? KPresetsE : KPresets;
    iKeys = ps[preset].keys; iNKeys = ps[preset].count;
    if (ergo()) { iDx = KDpadE[0]; iDy = KDpadE[1]; iDr = KDpadE[2]; iDhit = KDpadE[3]; iDok = KDpadE[4]; iDdead = KDpadE[5]; iOvKeys = KKeysOverlayE; }
    else { iDx = 94; iDy = 130; iDr = 72; iDhit = 86; iDok = 22; iDdead = 28; iOvKeys = KKeysOverlay; }
    iStick = false; iStickSec = -1;
    iPreset = preset;
    if (iSkin == 0 && !iPortrait) {          // the keypad overlay of our skin sits under the soft keys
        for (int i = 0; i < KKeysOverlayCount && i < 12; i++) { gGageOv[i] = KKeysOverlay[i]; gGageOv[i].y += 52; }
        iOvKeys = gGageOv;
        if (preset == 0) { iKeys = KKeysGage57; iNKeys = 6; }
    }
    if (!iPortrait) buildDpad();
    if (iPortrait) {
        iPortKeys = portraitKeys(KPresets[preset].keys, KPresets[preset].count, full());
        iPortOv = portraitOverlay(KKeysOverlay, KKeysOverlayCount);
        iKeys = iPortKeys.constData(); iNKeys = iPortKeys.size(); iOvKeys = iPortOv.constData();
        iDx = full() ? 72 : 80; iDy = full() ? 552 : 548; iDr = full() ? 66 : 74; iDhit = iDr + 8; iDok = 22; iDdead = 28;
    }
    { int kb = (iSkinIdle.byteCount() + iSkinPressed.byteCount() + iSkinOvl.byteCount() + iSkinOvlPressed.byteCount()) / 1024; for (int d = 0; d < 9; d++) kb += iDpadImg[d].byteCount() / 1024;
      LOG(QString("skin: %1 preset %2, pictures in memory %3 KB").arg(KSkinNames[iSkin % 4]).arg(preset).arg(kb)); }
}
void NgView::setLayout(bool portrait)
{
    iPortrait = portrait;
    if (portrait) iRot180 = false; else if (iRotForced) iRot180 = iRotMode == 2;
    iScroll = iVel = 0; iMBgSig = iMInfoSig = QString(); iRowCache.clear(); menu3Visible();
    loadSkin(iPreset);
    if (iInGame) gameFilter();
    iUiDirty = true;
}
void NgView::gameFilter()
{
    if (!iGlReady) return;
    makeCurrent();
    glBindTexture(GL_TEXTURE_2D, iGameTex);
    GLint f = iPortrait ? GL_NEAREST : GL_LINEAR;      // x2 is exact, x1.5 needs smoothing
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, f); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, f);
}
void NgView::setVolume(int v, bool save)
{
    iVolume = v < 0 ? 0 : (v > 100 ? 100 : v);
    nghostSetVolume(qMin(100, iVolume * gSysVol / 50)); gUiVol = iVolume;   // 12.12 "too quiet": our 50% = the phone's level, 100% = twice that (capped)
    if (save) { QFile f(S("/volume.txt")); if (f.open(QIODevice::WriteOnly)) f.write(QByteArray::number(iVolume)); }
}
void NgView::keyPressEvent(QKeyEvent *e)
{
    LOG(QString("keys: hardware key 0x%1").arg(e->key(), 0, 16));
    if (e->key() == Qt::Key_No || e->key() == Qt::Key_Hangup) { if (iInGame) { LOG("keys: End key - leaving the game"); nghostRequestQuit(); } e->accept(); return; }
    if (e->key() == Qt::Key_VolumeUp) { setVolume(iVolume + 10, true); iVolShowUntil = iClock.elapsed() + 1500; iUiDirty = true; e->accept(); return; }
    if (e->key() == Qt::Key_VolumeDown) { setVolume(iVolume - 10, true); iVolShowUntil = iClock.elapsed() + 1500; iUiDirty = true; e->accept(); return; }
    if (iInGame && iMap && !iMapSel.isEmpty() && !e->isAutoRepeat() && e->key() != Qt::Key_VolumeUp && e->key() != Qt::Key_VolumeDown) {
        iHwMap.insert(e->key(), iMapSel);       // two presses: the button on screen, then the phone key
        QFile f(S("/hwkeys.txt"));
        if (f.open(QIODevice::WriteOnly)) for (QHash<int, QString>::const_iterator i = iHwMap.begin(); i != iHwMap.end(); ++i) f.write(QByteArray::number(i.key(), 16) + ' ' + i.value().toLatin1() + "\n");
        LOG(QString("map: phone key 0x%1 -> %2").arg(e->key(), 0, 16).arg(iMapSel));
        iMapSel = QString(); iUiDirty = true; e->accept(); return;
    }
    int sc = hwScan(e);
    if (sc) {
        e->accept();
        if (e->isAutoRepeat()) return;
        if (!iInGame && (iScreen == 7 || iScreen == 8)) { iScreen = 0; iMBgSig = QString(); iUiDirty = true; return; }
        if (!iInGame && carousel()) { if (iM3) menu3Key(sc); else launcherKey(sc); return; }
        if (iInGame && !iHwSeen) {       // first game key from the phone's own keyboard: this phone has keys, hide the skin
            iHwSeen = true; iUiDirty = true;
            QFile hf(S("/haskeys.txt")); if (hf.open(QIODevice::WriteOnly)) hf.write("1");
            LOG("ui: phone keys seen - skin hidden (tap the screen to bring it back)");
        }
        if (!iInGame) {                  // launcher: d-pad / keys choose a game, OK or Enter starts it
            int n = iGames.count();
            if (iScreen == 0 && n) {
                if (sc == ScanDown) iSel = iSel < 0 ? 0 : qMin(n - 1, iSel + 1);
                else if (sc == ScanUp) iSel = iSel < 0 ? 0 : qMax(0, iSel - 1);
                else if (sc == ScanOk && iSel >= 0) { int s2 = iSel; iSel = -1; startGame(s2); return; }
                if (iSel >= 0) { if (iSel * 54 < iScroll) iScroll = iSel * 54; if (iSel * 54 + 54 > iScroll + uiH() - 56) iScroll = iSel * 54 + 54 - (uiH() - 56); clampScroll(); }
                iUiDirty = true;
            }
            return;
        }
        if (!iHw.contains(sc)) { iHw << sc; if (!iDown.contains(sc)) nghostPushKey(sc, 1); }
        return;
    }
    QGLWidget::keyPressEvent(e);
}
void NgView::keyReleaseEvent(QKeyEvent *e)
{
    int sc = hwScan(e);
    if (!sc) { QGLWidget::keyReleaseEvent(e); return; }
    e->accept();
    if (e->isAutoRepeat()) return;
    if (iHw.removeAll(sc) && !iDown.contains(sc)) nghostPushKey(sc, 0);
}
// Physical keys: d-pad and number keys arrive with their Symbian scancode; on QWERTY phones (E6, E7) the number block is
// printed on letter keys, so those letters are sent as the digit they carry (the same keys as on E72/E6: R T Y / F G H / V B N, M = 0,
// U = *, J = #). Space and Enter act as OK, Backspace as Clear. The game's own button map (MAP BUTTONS) is applied on top.
int NgView::hwScan(QKeyEvent *e) const
{
    const int k = e->key();
    int sc = 0; QString id;
    if (iHwMap.contains(k)) { id = iHwMap.value(k); sc = mapDefault(id); if (!sc) sc = id == "up" ? ScanUp : id == "down" ? ScanDown : id == "left" ? ScanLeft : id == "right" ? ScanRight : id == "ok" ? ScanOk : 0; if (sc) return iInGame ? iPad.scan(id, sc) : sc; }
    switch (k) {
    case Qt::Key_Up: sc = ScanUp; id = "up"; break;
    case Qt::Key_Down: sc = ScanDown; id = "down"; break;
    case Qt::Key_Left: sc = ScanLeft; id = "left"; break;
    case Qt::Key_Right: sc = ScanRight; id = "right"; break;
    case Qt::Key_Select: case Qt::Key_Enter: case Qt::Key_Return: case Qt::Key_Space: sc = ScanOk; id = "ok"; break;
    case Qt::Key_Context1: sc = 0xa4; id = "softleft"; break;
    case Qt::Key_Context2: sc = 0xa5; id = "softright"; break;
    case Qt::Key_Call: sc = 0xc4; id = "call"; break;
    case Qt::Key_Backspace: sc = 0x01; id = "clear"; break;
    case Qt::Key_Menu: sc = 0xb4; id = "menu"; break;
    case Qt::Key_Asterisk: sc = 0x85; id = "*"; break;
    case Qt::Key_NumberSign: sc = 0x7f; id = "#"; break;
    default:
        if (k >= Qt::Key_0 && k <= Qt::Key_9) { sc = 0x30 + (k - Qt::Key_0); id = QString(QChar('0' + (k - Qt::Key_0))); }
        else {
            static const char qw[] = "RTYFGHVBNMUJ";
            const char *f = (k >= Qt::Key_A && k <= Qt::Key_Z) ? strchr(qw, 'A' + (k - Qt::Key_A)) : 0;
            if (f) { char c = "1234567890*#"[f - qw]; id = QString(QChar(c)); sc = c == '*' ? 0x85 : (c == '#' ? 0x7f : c); }
        }
    }
    if (!sc) return 0;
    if (iInGame) return iPad.scan(id, sc);
    return sc;
}
void NgView::loadHwMap()
{
    iHwMap.clear();
    QFile f(S("/hwkeys.txt"));
    if (!f.open(QIODevice::ReadOnly)) return;
    foreach (const QByteArray &line, f.readAll().split(10)) {
        QList<QByteArray> w = line.simplified().split(' ');
        bool ok = false; int k = w.value(0).toInt(&ok, 16);
        if (w.size() == 2 && ok) iHwMap.insert(k, QString::fromLatin1(w[1]));
    }
}
// a game nobody has listed, in a folder named by its code: the caption from its .aif (a length byte of len*4, then the text)
static QString aifCaption(const QString &dir)
{
    const QStringList l = QDir(dir).entryList(QStringList() << "*.aif", QDir::Files);
    if (l.isEmpty()) return QString();
    QFile f(dir + "/" + l.first()); if (!f.open(QIODevice::ReadOnly) || f.size() > 400000) return QString();
    const QByteArray a = f.readAll().right(160);
    for (int i = 0; i < a.size(); i++) {
        const int h = (uchar)a[i], n = h / 4; if (h % 4 || n < 3 || i + 1 + n > a.size()) continue;
        int letters = 0; bool ok = true;
        for (int k = 1; k <= n && ok; k++) { const uchar c = (uchar)a[i + k]; if (c < 32 || c > 126) ok = false; else if (QChar(c).isLetter()) letters++; }
        if (ok && letters >= 3) return QString::fromLatin1(a.constData() + i + 1, n).trimmed();
    }
    return QString();
}

static bool byTitle(const Game &a, const Game &b) { return QString::compare(a.name, b.name, Qt::CaseInsensitive) < 0; }
// what tells two copies of a game from two games with the same program (FIFA 2005 and 2006): the .app and the biggest data file
static QString gameSizes(const QString &dir, const QString &app)
{
    qint64 big = 0; foreach (const QFileInfo &f, QDir(dir).entryInfoList(QDir::Files)) if (f.fileName().compare(app, Qt::CaseInsensitive) && f.fileName().compare("cover.png", Qt::CaseInsensitive)) big = qMax(big, f.size());
    return QString("%1 %2").arg(QFileInfo(dir + "/" + app).size()).arg(big);
}
void NgView::scanGames()
{
    iGames.clear();
    QStringList roots; roots << gGamesDir(); for (int k = 0; ngi_games_dir(k); k++) roots << ngi_games_dir(k);
    roots << "F:/NGage" << R("/AN1/ngage") << "E:/AN1/ngage"; roots.removeDuplicates();
    foreach (const QString &root, roots) {
        QDir d(root);
        foreach (const QString &sub, d.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name)) {
            if (sub.startsWith('_')) continue;
            QDir g(root + "/" + sub);
            QStringList apps = g.entryList(QStringList() << "*.app", QDir::Files);
            if (apps.isEmpty()) continue;
            // games of one publisher carry a second application (GSBAPP.APP, the network lobby) next to their own: not the one to start
            if (apps.count() > 1) for (int q = apps.count() - 1; q >= 0; q--) if (apps[q].compare("gsbapp.app", Qt::CaseInsensitive) == 0) apps.removeAt(q);
            if (root != gGamesDir() && root.endsWith("/GAGE/games", Qt::CaseInsensitive)) {      // 0.0.12: the same game on two drives is shown once, the library's copy (it has the saves)
                bool twin = false;
                foreach (const Game &o, iGames) if (o.app.compare(apps.first(), Qt::CaseInsensitive) == 0 && o.dir.contains("/GAGE/games/", Qt::CaseInsensitive) && gameSizes(o.dir, o.app) == gameSizes(root + "/" + sub, apps.first())) twin = true;
                if (twin) { LOG(QString("ui: %1/%2 is a second copy, not listed").arg(root).arg(sub)); continue; }
            }
            Game gm; gm.name = sub; gm.dir = root + "/" + sub; gm.app = apps.first(); gm.preset = KPresetCount - 1; gm.coverIsShot = false;
            if (gm.cover.load(gm.dir + "/cover.png")) gm.coverIsShot = true; else gm.cover = aifIcon(gm.dir);
            gm.status = QString("untested");
            for (unsigned k = 0; k < sizeof(KGameTable) / sizeof(KGameTable[0]); k++) if (gm.app.compare(KGameTable[k].app, Qt::CaseInsensitive) == 0) {
                gm.name = QString::fromUtf8(KGameTable[k].title); gm.status = QString::fromUtf8(KGameTable[k].status);
                for (int q = 0; q < KPresetCount; q++) if (!strcmp(KPresets[q].name, KGameTable[k].preset)) gm.preset = q;
            }
            const bool locked = !g.entryList(QStringList() << "cwp.dat", QDir::Files).isEmpty();   // QDir name filters ignore case
            if (locked) gm.status = QString("copy protected");
            {   // 0.6.28: preset by the game's UID3 (bytes 8..11 of the .app), table from gage-compat in _skin/ui/game_keys.txt; wins over the name table
                static QHash<quint32, QString> byUid; static bool loaded = false;
                if (!loaded) { loaded = true; QFile kf(A("/_skin/ui/game_keys.txt"));
                    if (kf.open(QIODevice::ReadOnly)) { const QList<QByteArray> ls = kf.readAll().split('\n');
                        for (int li = 0; li < ls.size(); li++) { const QList<QByteArray> w = ls[li].trimmed().split(' '); bool ok = false; const quint32 u = w.value(0).toUInt(&ok, 16); if (ok && w.size() == 2) byUid.insert(u, QString::fromLatin1(w[1])); } }
                    LOG(QString("keys: %1 games in the UID table").arg(byUid.size())); }
                QFile af(gm.dir + "/" + gm.app); quint32 uid = 0;
                if (af.open(QIODevice::ReadOnly)) { const QByteArray h = af.read(12); if (h.size() == 12) uid = (uchar)h[8] | ((uchar)h[9] << 8) | ((uchar)h[10] << 16) | ((quint32)(uchar)h[11] << 24); }
                const char *known = 0;
                for (unsigned k = 0; k < sizeof(KTitles) / sizeof(KTitles[0]); k++) if (uid && KTitles[k].uid == uid) known = KTitles[k].title;
                if (known) gm.name = QString::fromUtf8(known);
                else if (gm.name == sub && QRegExp("6r[0-9a-z]{2}(_[0-9]+)?", Qt::CaseInsensitive).exactMatch(sub)) { const QString c = aifCaption(gm.dir); if (!c.isEmpty()) gm.name = c; }
                {   // a title.txt in the game's folder wins (a translated copy has the same UID as the original)
                    QFile tf(gm.dir + "/title.txt");
                    if (tf.open(QIODevice::ReadOnly)) { const QString t = QString::fromUtf8(tf.readLine(80)).remove(QChar(0xfeff)).trimmed(); if (!t.isEmpty()) gm.name = t; }
                }
                const QString pn = byUid.value(uid, QString("full"));
                int found = -1; for (int q = 0; q < KPresetCount; q++) if (pn == QLatin1String(KPresets[q].name)) found = q;
                if (byUid.contains(uid) && found >= 0) gm.preset = found;
                else if (!byUid.contains(uid)) { for (int q = 0; q < KPresetCount; q++) if (!strcmp(KPresets[q].name, "full") && gm.preset == KPresetCount - 1) gm.preset = q; }
                LOG(QString("keys: %1 uid 0x%2 -> %3").arg(sub).arg(uid, 8, 16, QChar('0')).arg(KPresets[gm.preset].name));
            }
            LOG(QString("cover: %1 %2 %3x%4").arg(sub).arg(gm.coverIsShot ? "cover.png" : gm.cover.isNull() ? "none" : "aif").arg(gm.cover.width()).arg(gm.cover.height()));
            iGames << gm;
        }
    }
    qStableSort(iGames.begin(), iGames.end(), byTitle);
    foreach (const Game &g, iGames) LOG(QString("title: %1 <- %2").arg(g.name).arg(g.dir));
    LOG(QString("ui: %1 game(s) found").arg(iGames.count()));
    iCart.clear(); iMInfoSig = QString(); iMBgSig = QString(); iRowCache.clear();
    if (iCur >= iGames.count()) iCur = 0;
    iCar = (float)iCur;
    clampScroll();
    iUiDirty = true;
}

// ---------------------------------------------------------------- 0.6.3: pictures of the games, made from the user's own files only
// 1) cover.png in the game's folder: a frame of the game's own title or menu, saved by GΔGE the first time the game runs;
// 2) until then, the icon from the game's .aif (every N-Gage application carries one).
static unsigned rd32(const uchar *p) { return p[0] | (p[1] << 8) | (p[2] << 16) | ((unsigned)p[3] << 24); }
static QImage epocDecode(const uchar *src, int len, int w, int h, int bpp, int color, int comp)
{
    const int sb = bpp == 12 ? 16 : bpp, stride = ((w * sb + 31) / 32) * 4, total = stride * h;
    QByteArray o; o.reserve(total); int i = 0;
    if (comp == 0) o = QByteArray((const char *)src, qMin(len, total));
    else if (comp == 1) { while (i < len && o.size() < total) { int n = (signed char)src[i++]; if (n >= 0) { if (i >= len) break; o.append(QByteArray(n + 1, (char)src[i++])); } else { n = -n; o.append((const char *)src + i, qMin(n, len - i)); i += n; } } }
    else if (comp == 2) { while (i + 1 < len && o.size() < total) { unsigned v = src[i] | (src[i + 1] << 8); i += 2; int n = (v >> 12) + 1; v &= 0xfff; while (n--) { o.append((char)(v & 255)); o.append((char)(v >> 8)); } } }
    else if (comp == 3 || comp == 4) { const int u = comp == 3 ? 2 : 3; while (i < len && o.size() < total) { int n = (signed char)src[i++]; if (n >= 0) { if (i + u > len) break; for (int k = 0; k <= n; k++) o.append((const char *)src + i, u); i += u; } else { n = -n * u; o.append((const char *)src + i, qMin(n, len - i)); i += n; } } }
    else return QImage();
    if (o.size() < total) o.append(QByteArray(total - o.size(), 0));
    QImage im(w, h, QImage::Format_RGB32);
    for (int y = 0; y < h; y++) {
        const uchar *r = (const uchar *)o.constData() + y * stride; QRgb *d = (QRgb *)im.scanLine(y);
        for (int x = 0; x < w; x++) {
            if (bpp == 16) { unsigned v = r[2 * x] | (r[2 * x + 1] << 8); d[x] = qRgb((v >> 11) << 3, ((v >> 5) & 63) << 2, (v & 31) << 3); }
            else if (bpp == 12) { unsigned v = r[2 * x] | (r[2 * x + 1] << 8); d[x] = qRgb(((v >> 8) & 15) * 17, ((v >> 4) & 15) * 17, (v & 15) * 17); }
            else if (bpp == 24) d[x] = qRgb(r[3 * x + 2], r[3 * x + 1], r[3 * x]);
            else if (bpp == 32) d[x] = qRgb(r[4 * x + 2], r[4 * x + 1], r[4 * x]);
            else if (bpp == 8) { int c = r[x]; d[x] = color ? (c < 216 ? qRgb((c / 36) * 51, ((c / 6) % 6) * 51, (c % 6) * 51) : qRgb((c - 216) * 6, (c - 216) * 6, (c - 216) * 6)) : qRgb(c, c, c); }
            else if (bpp == 4) { int c = (r[x / 2] >> ((x & 1) * 4)) & 15; d[x] = qRgb(c * 17, c * 17, c * 17); }
            else if (bpp == 1) { int c = (r[x / 8] >> (x & 7)) & 1; d[x] = c ? qRgb(255, 255, 255) : qRgb(0, 0, 0); }
        }
    }
    return im;
}
static int colourCount(const QImage &im)
{
    QSet<unsigned> s; const int sx = qMax(1, im.width() / 24), sy = qMax(1, im.height() / 24);
    for (int y = 0; y < im.height(); y += sy) for (int x = 0; x < im.width(); x += sx) s.insert(im.pixel(x, y) & 0xe0e0e0);
    return s.size();
}
static QImage aifIcon(const QString &dir)
{
    QStringList files; QStringList subs; subs << dir;
    foreach (const QString &sd, QDir(dir).entryList(QDir::Dirs | QDir::NoDotAndDotDot)) subs << dir + "/" + sd;
    foreach (const QString &d, subs) foreach (const QString &f, QDir(d).entryList(QStringList() << "*.aif", QDir::Files)) files << d + "/" + f;
    QImage best; int bestScore = 0;
    foreach (const QString &fn, files) {
        QFile f(fn); if (!f.open(QIODevice::ReadOnly) || f.size() > 400000) continue;
        const QByteArray all = f.readAll(); const uchar *b = (const uchar *)all.constData(); const int n = all.size();
        for (int o = 0; o + 40 <= n; o++) {
            if (rd32(b + o + 4) != 40) continue;
            const int bs = (int)rd32(b + o), w = (int)rd32(b + o + 8), h = (int)rd32(b + o + 12), bpp = (int)rd32(b + o + 24), color = (int)rd32(b + o + 28), comp = (int)rd32(b + o + 36);
            if (w < 8 || w > 200 || h < 8 || h > 200 || bs < 40 || o + bs > n || comp > 4 || color > 2) continue;
            if (bpp != 12 && bpp != 16 && bpp != 24 && bpp != 32 && !(bpp == 8 && color)) { o += bs - 1; continue; }
            QImage im = epocDecode(b + o + 40, bs - 40, w, h, bpp, color, comp);
            // the mask (1 or 8 bits, same size) follows the colour picture: key out the masked pixels
            const int m = o + bs;
            if (!im.isNull() && m + 40 <= n && rd32(b + m + 4) == 40 && (int)rd32(b + m + 8) == w && (int)rd32(b + m + 12) == h) {
                const int mb = (int)rd32(b + m + 24), ms = (int)rd32(b + m);
                if ((mb == 1 || mb == 8) && m + ms <= n) {
                    QImage mk = epocDecode(b + m + 40, ms - 40, w, h, mb, 0, (int)rd32(b + m + 36));
                    im = im.convertToFormat(QImage::Format_ARGB32);
                    // polarity differs between files: the middle of an icon is always visible, so whatever the mask says there means "keep"
                    const bool keepDark = qGray(mk.pixel(w / 2, h / 2)) < 128;
                    for (int y = 0; y < h; y++) for (int x = 0; x < w; x++) if ((qGray(mk.pixel(x, y)) < 128) != keepDark) im.setPixel(x, y, 0);
                }
            }
            const int sc = im.isNull() ? 0 : colourCount(im) * w * h;
            if (sc > bestScore) { bestScore = sc; best = im; }
            o += bs - 1;
        }
    }
    return best;
}

// ---------------------------------------------------------------- 0.6.2: the 90s launcher (landscape): a carousel of cartridges
static const QRgb KCartCol[8] = { 0xffe8583a, 0xfff0941e, 0xff3f8a5a, 0xffb7323a, 0xff3a6fc0, 0xff8a5cff, 0xff2a9d9a, 0xffc0567e };
static int statusKind(const QString &s) { return s.startsWith("works") ? 2 : (s.startsWith("untested") ? 1 : 0); }
static void bevel(QPainter &p, const QRect &r, QColor face, bool down)
{
    // Win95 / Amiga frame: light top-left, dark bottom-right, no rounding
    p.fillRect(r, face);
    QColor hi = down ? QColor(40, 30, 60) : QColor(255, 255, 255), lo = down ? QColor(255, 255, 255) : QColor(40, 30, 60);
    p.fillRect(r.x(), r.y(), r.width(), 2, hi); p.fillRect(r.x(), r.y(), 2, r.height(), hi);
    p.fillRect(r.x(), r.bottom() - 1, r.width(), 2, lo); p.fillRect(r.right() - 1, r.y(), 2, r.height(), lo);
}
void NgView::launcherKey(int sc)
{
    const int n = iGames.count();
    if (sc == 0xa5) { iScreen = 1; iUiDirty = true; return; }               // right soft = settings
    if (!n) return;
    const int old = iCur;
    if (sc == ScanLeft || sc == ScanUp) iCur = (iCur + n - 1) % n;
    else if (sc == ScanRight || sc == ScanDown) iCur = (iCur + 1) % n;
    else if (sc == ScanOk) { startGame(iCur); return; }
    else if (sc == 0xa4) { iWantMap = true; startGame(iCur); return; }      // left soft = KEYS
    if (old == n - 1 && iCur == 0) iCar -= n;                                // wrap around without spinning back
    else if (old == 0 && iCur == n - 1) iCar += n;
    iUiDirty = true;
}
// ---------------------------------------------------------------- 0.6.4: menu v3 - graphite, silver bar, game list
// Pieces are PNGs from the installer (E:/AN1/ngage/_skin/ui/), text is drawn from pixel-font atlases (Jersey 10, Silkscreen; OFL).
struct PixFont {
    QImage atlas; QHash<int, QRect> g; QHash<int, int> adv; int h, asc; QHash<QRgb, QImage> tint;
    PixFont() : h(0), asc(0) {}
    bool load(const QString &base) {
        atlas.load(base + ".png"); QFile f(base + ".txt");
        if (atlas.isNull() || !f.open(QIODevice::ReadOnly)) return false;
        atlas = atlas.convertToFormat(QImage::Format_ARGB32_Premultiplied);
        QList<QByteArray> ls = f.readAll().split(10);
        QList<QByteArray> hd = ls.value(0).trimmed().split(' '); h = hd.value(0).toInt(); asc = hd.value(1).toInt();
        for (int i = 1; i < ls.size(); i++) { QList<QByteArray> w = ls[i].trimmed().split(' '); if (w.size() < 6) continue;
            g.insert(w[0].toInt(), QRect(w[1].toInt(), w[2].toInt(), w[3].toInt(), w[4].toInt())); adv.insert(w[0].toInt(), w[5].toInt()); }
        return true;
    }
    int width(const QString &s, int sp = 0) const { int x = 0; foreach (QChar c, s) x += adv.value(c.unicode(), adv.value('?')) + sp; return x; }
    const QImage &col(QRgb c) {
        if (!tint.contains(c)) { QImage t = atlas; QPainter q(&t); q.setCompositionMode(QPainter::CompositionMode_SourceIn); q.fillRect(t.rect(), QColor(c)); q.end(); tint.insert(c, t); }
        return tint[c];
    }
    void draw(QPainter &p, int x, int y, const QString &s, QRgb c, int sp = 0) {   // y = top of the line
        const QImage &a = col(c);
        foreach (QChar ch, s) { int k = ch.unicode(); if (!g.contains(k)) k = '?'; const QRect r = g.value(k); p.drawImage(x, y, a, r.x(), r.y(), r.width(), r.height()); x += adv.value(k) + sp; }
    }
    void shadowed(QPainter &p, int x, int y, const QString &s, QRgb c, QRgb sh, int dy, int sp = 0) { draw(p, x, y + dy, s, sh, sp); draw(p, x, y, s, c, sp); }
};
static PixFont gJ24, gJ20, gS8;
static int gMaxFingers = 0; static qint64 gTouchT = 0, gLatSum = 0, gLatMax = 0; static int gLatN = 0;   // touch -> picture, measured per change
static QImage dimmed(const QImage &src)          // PLAY for games still in the works: saturation .35, brightness .8
{
    QImage o = src.convertToFormat(QImage::Format_ARGB32);
    for (int y = 0; y < o.height(); y++) { QRgb *l = (QRgb *)o.scanLine(y);
        for (int x = 0; x < o.width(); x++) { QRgb v = l[x]; int gr = qGray(v); int r = (int)((gr + (qRed(v) - gr) * 0.35) * 0.8), gg = (int)((gr + (qGreen(v) - gr) * 0.35) * 0.8), b = (int)((gr + (qBlue(v) - gr) * 0.35) * 0.8);
            l[x] = qRgba(qBound(0, r, 255), qBound(0, gg, 255), qBound(0, b, 255), qAlpha(v)); } }
    return o.convertToFormat(QImage::Format_ARGB32_Premultiplied);
}
// Original / Smooth, per game: speed.txt lists the games switched to Smooth (.app name, one per line); everything else is Original
static QByteArray speedKey(const Game &g) { return g.app.section('.', 0, 0).toLatin1(); }
static bool speedHasModes(const Game &g) { return ng_speed_has_modes(speedKey(g).constData()) != 0; }
static QList<QByteArray> speedList() { QFile f(S("/speed.txt")); QList<QByteArray> l; if (f.open(QIODevice::ReadOnly)) foreach (const QByteArray &x, f.readAll().split('\n')) if (!x.trimmed().isEmpty()) l << x.trimmed(); return l; }
static bool speedSmooth(const Game &g) { return speedList().contains(speedKey(g).toLower()); }
static void speedSet(const Game &g, bool smooth)
{
    QList<QByteArray> l = speedList(); l.removeAll(speedKey(g).toLower()); if (smooth) l << speedKey(g).toLower();
    QFile f(S("/speed.txt")); if (f.open(QIODevice::WriteOnly)) foreach (const QByteArray &x, l) f.write(x + '\n');
}
// the two-part switch in the menu, in place of nothing: only for games with both modes
static void drawSpeed(QPainter &p, const QRect &r, bool smooth)
{
    for (int k = 0; k < 2; k++) {
        const QRect h(r.x() + k * r.width() / 2, r.y(), r.width() / 2, r.height()); const bool on = (k == 1) == smooth;
        const char *const t = k ? "SMOOTH" : "ORIGINAL";
        p.fillRect(h, QColor(on ? 0xffc3161c : 0xff2a2e35));
        gS8.draw(p, h.x() + (h.width() - gS8.width(t, 1)) / 2, h.y() + h.height() / 2 - 5, t, on ? 0xffffffff : 0xff8c939e, 1);
    }
}
bool NgView::loadMenu3()
{
    static const char *const names[] = { "bg_texture", "header_touch", "header_keys", "card_frame", "list_panel", "list_divider", "row_selected", "thumb_frame",
        "add_row_icon", "scroll_thumb", "btn_play", "btn_play_pressed", "btn_play_keys", "btn_play_keys_pressed", "btn_keys", "btn_keys_pressed",
        "btn_keys_keys", "btn_keys_keys_pressed", "leds_ok_try_no_sel", 0 };
    const QString d = A("/_skin/ui/");
    for (int i = 0; names[i]; i++) { QImage im(d + names[i] + ".png"); if (im.isNull()) { LOG(QString("ui: menu piece %1 missing - old menu").arg(names[i])); return false; }
        iA.insert(names[i], im.convertToFormat(QImage::Format_ARGB32_Premultiplied)); }
    if (!gJ24.load(d + "jersey_24") || !gJ20.load(d + "jersey_20") || !gS8.load(d + "silk_8")) { LOG("ui: menu fonts missing - old menu"); return false; }
    iA.insert("btn_play_dim", dimmed(iA["btn_play"])); iA.insert("btn_play_keys_dim", dimmed(iA["btn_play_keys"]));
    return true;
}
static QImage fitCover(const Game &g, int w, int h)
{
    QImage o(w, h, QImage::Format_ARGB32_Premultiplied); o.fill(qRgb(8, 9, 12));
    const QImage &cv = g.cover; if (cv.isNull()) return o;
    QPainter q(&o);
    if (g.coverIsShot) { QImage t = cv.scaled(w, h, Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation); q.drawImage(0, 0, t, (t.width() - w) / 2, (t.height() - h) / 3, w, h); }
    else { int k = qMax(1, qMin(w / cv.width(), h / cv.height())); QImage t = cv.scaled(cv.width() * k, cv.height() * k, Qt::KeepAspectRatio, Qt::FastTransformation);
        if (t.width() > w || t.height() > h) t = cv.scaled(w, h, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        q.drawImage((w - t.width()) / 2, (h - t.height()) / 2, t); }
    return o;
}
static const QRgb KStCol[3] = { 0xff8c939e, 0xffffb52e, 0xff46e05a };
static const char *const KStTxt[3] = { "STILL IN THE WORKS", "GIVE IT A TRY", "PLAYS GREAT" };
void NgView::drawLed(QPainter &p, int x, int y, int kind, bool sel)
{
    static const int lx[4] = { 0, 13, 27, 40 }, lw[4] = { 13, 14, 13, 20 };
    int k = sel && kind ? 3 : (kind == 2 ? 0 : (kind == 1 ? 1 : 2));
    p.drawImage(x, y, iA["leds_ok_try_no_sel"], lx[k], 0, lw[k], 14);
}
int NgView::menu3Rows() const { return iGames.count() + 1; }   // the games + "ADD GAME"
// with no games yet the row sits at the foot of the list, under the hint
static int addRowShift(int n, bool portrait) { return n ? 0 : (portrait ? 288 : 240); }   // 12.12: no SCAN row, the folder is checked at every start                   // + "ADD A GAME"
static const int KPLt = 288, KPLh = 336, KPRw = 340;   // 13.12 portrait menu: list top, list height, row width
int NgView::menu3Max() const { int m = menu3Rows() * 48 - (iPortrait ? KPLh : 288); return m > 0 ? m : 0; }
void NgView::paintMenu3(QPainter &p)
{
    if (iPortrait) { paintMenu3P(p); return; }
    const bool keysLook = !iSeenTouch, busy = iImport != 0;
    const int n = iGames.count(), cur = n ? qBound(0, iCur, n - 1) : -1;
    // static plate: background, bar, card, panel (cached)
    QString bsig = QString("%1|%2|%3|%4").arg(keysLook).arg(n).arg(busy).arg(iStatus);
    if (bsig != iMBgSig || iMBg.isNull()) {
        iMBgSig = bsig; iMBg = QImage(640, 360, QImage::Format_RGB16);
        QPainter q(&iMBg);
        q.drawImage(0, 0, iA["bg_texture"]); q.drawImage(0, 0, iA[keysLook ? "header_keys" : "header_touch"]);
        QString cnt = busy ? QString("PREPARING...") : (!iStatus.isEmpty() ? iStatus.toUpper() : QString("%1 GAMES").arg(n));
        if (gJ20.width(cnt) > 230) cnt = QString("%1 GAMES").arg(n);
        gJ20.shadowed(q, 168, 12 - 4, cnt, 0xff3a3f47, 0xffffffff, 1);
        q.drawImage(26, 54, iA["card_frame"]); q.drawImage(240, 52, iA["list_panel"]);
        if (!n && !busy) {          // empty list: say where games go, in plain words
            const int cx = 243 + 182;
            const char *const l1[] = { "No games yet.", "Put your N-Gage games here:", 0 };
            for (int k = 0; l1[k]; k++) gJ20.draw(q, cx - gJ20.width(l1[k]) / 2, 86 + k * 28, l1[k], k ? 0xffdce0e6 : 0xffffffff);
            const QString path = gGamesDirShown(); gJ24.shadowed(q, cx - gJ24.width(path) / 2, 150, path, 0xffffb52e, 0xff000000, 2);
            const char *const *l2 = putHints();
            for (int k = 0; l2[k]; k++) gJ20.draw(q, cx - gJ20.width(l2[k]) / 2, 200 + k * 26, l2[k], 0xffa8aeb8);
        }
        iRowCache.clear(); iMInfoSig = QString();
    }
    p.drawImage(0, 0, iMBg);
    // left: cover, title, status, buttons (cached by game and pressed state)
    QString isig = QString("%1|%2|%3|%4").arg(cur).arg(iPressSlot).arg(keysLook).arg(cur >= 0 ? (int)iGames[cur].coverIsShot + 2 * speedSmooth(iGames[cur]) : -1);
    if (isig != iMInfoSig || iMInfo.isNull()) {
        iMInfoSig = isig; iMInfo = iMBg.copy(0, 54, 236, 306);
        QPainter q(&iMInfo); q.translate(0, -54);
        int kind = 0;
        if (cur >= 0) {
            const Game &g = iGames[cur]; kind = statusKind(g.status);
            q.drawImage(45, 63, fitCover(g, 134, 134));
            // title: up to two lines, centred in 10..214
            QStringList w = g.name.split(' ', QString::SkipEmptyParts), lines; QString l;
            foreach (const QString &x, w) { QString t = l.isEmpty() ? x : l + " " + x; if (gJ24.width(t) > 204 && !l.isEmpty()) { lines << l; l = x; } else l = t; }
            if (!l.isEmpty()) lines << l;
            while (lines.size() > 2) { lines[1] += " " + lines.takeLast(); }
            if (lines.size() == 2) while (gJ24.width(lines[1]) > 204 && lines[1].size() > 2) lines[1] = lines[1].left(lines[1].size() - 2) + QChar(0x2026);
            for (int i = 0; i < lines.size(); i++) gJ24.shadowed(q, 10 + (204 - gJ24.width(lines[i])) / 2, 222 + i * 22 - 4, lines[i], 0xffffffff, 0xff000000, 2);
            const int sy = lines.size() > 1 ? 274 : 252;
            const QString st = KStTxt[kind]; const int tw = gS8.width(st, 1), x0 = 10 + (204 - (14 + 6 + tw)) / 2;
            if (speedHasModes(g)) drawSpeed(q, QRect(22, sy - 8, 180, 22), speedSmooth(g));
            else { drawLed(q, x0, sy - 3, kind, false); gS8.draw(q, x0 + 20, sy - 1, st, KStCol[kind], 1); }
        }
        const QString pl = keysLook ? "btn_play_keys" : "btn_play", ke = keysLook ? "btn_keys_keys" : "btn_keys";
        q.drawImage(12, 292, iA[iPressSlot == 2 ? pl + "_pressed" : ((cur < 0 || kind == 0) ? pl + "_dim" : pl)]);
        q.drawImage(144, 292, iA[iPressSlot == 3 ? ke + "_pressed" : ke]);
    }
    p.drawImage(0, 54, iMInfo);
    // list: rows cached as pictures, moved when scrolling
    p.save(); p.setClipRect(243, 54, 364, 288);
    const int first = qMax(0, (int)iScroll / 48), rows = menu3Rows();
    for (int i = first; i < rows && i < first + 8; i++) {
        const int y = 54 + i * 48 - (int)iScroll, key = i * 2 + (i == cur ? 1 : 0);
        if (!iRowCache.contains(key)) {
            QImage r = iMBg.copy(243, 54, 364, 48); QPainter q(&r); q.translate(-240, 0);
            const bool sel = i == cur;
            if (sel) { q.drawImage(243, 1, iA["row_selected"]); q.setBrush(Qt::white); q.setPen(Qt::NoPen);
                QPolygon tri; tri << QPoint(247, 18) << QPoint(247, 30) << QPoint(253, 24); q.drawPolygon(tri); }
            q.drawImage(258, 4, iA["thumb_frame"]);
            if (i < n) {
                const Game &g = iGames[i]; const int kind = statusKind(g.status);
                q.drawImage(259, 5, fitCover(g, 38, 38));
                QString nm = g.name; while (gJ20.width(nm) > 280 && nm.size() > 2) nm = nm.left(nm.size() - 2) + QChar(0x2026);
                if (sel) gJ20.shadowed(q, 308, 7 - 4, nm, 0xffffffff, 0xff5a0306, 1); else gJ20.draw(q, 308, 7 - 4, nm, 0xffdce0e6);
                drawLed(q, 306, 27, kind, sel); gS8.draw(q, 324, 30, KStTxt[kind], sel ? 0xffffe3df : KStCol[kind], 1);
            } else {
                q.drawImage(258, 4, iA["add_row_icon"]);
                gJ20.draw(q, 308, 7 - 4, "ADD GAME", 0xffc9ced6);
                gS8.draw(q, 308, 30, "ZIP, FOLDER, CARD IMAGE, SIS", 0xff8c939e, 1);
            }
            if (i < rows - 1 && !sel && i + 1 != cur) q.drawImage(248, 47, iA["list_divider"]);
            q.end(); iRowCache.insert(key, r);
        }
        p.drawImage(243, y + addRowShift(n, false), iRowCache[key]);
    }
    p.restore();
    if (rows > 6) {
        const int range = 320 - 76, th = qMax(26, range * 6 / rows), ty = 76 + (int)((range - th) * iScroll / qMax(1, menu3Max()));
        p.drawImage(QRect(612, ty, 12, th), iA["scroll_thumb"]);
    }
}
// 13.12: the same menu stood upright (360x640): bar, cover with title and status, PLAY/KEYS, the list below
void NgView::paintMenu3P(QPainter &p)
{
    const bool keysLook = !iSeenTouch, busy = iImport != 0;
    const int n = iGames.count(), cur = n ? qBound(0, iCur, n - 1) : -1;
    QString bsig = QString("P|%1|%2|%3|%4").arg(keysLook).arg(n).arg(busy).arg(iStatus);
    if (bsig != iMBgSig || iMBg.isNull()) {
        iMBgSig = bsig; iMBg = QImage(360, 640, QImage::Format_RGB16);
        QPainter q(&iMBg);
        q.drawImage(0, 0, iA["bg_texture"], 0, 0, 360, 360); q.drawImage(0, 360, iA["bg_texture"], 0, 0, 360, 280);
        const QImage &hd = iA[keysLook ? "header_keys" : "header_touch"];
        q.drawImage(0, 0, hd, 0, 0, 190, 42); q.drawImage(176, 0, hd, 456, 0, 184, 42);
        q.drawImage(6, 52, iA["card_frame"]);
        q.fillRect(4, KPLt - 4, 352, KPLh + 8, QColor(0xff0b0d10)); q.setPen(QColor(0xff2a2e35)); q.setBrush(Qt::NoBrush); q.drawRect(4, KPLt - 4, 351, KPLh + 7);
        if (!n && !busy) {
            const int cx = 180, y0 = KPLt + 40;
            gJ20.draw(q, cx - gJ20.width("No games yet.") / 2, y0, "No games yet.", 0xffffffff);
            gJ20.draw(q, cx - gJ20.width("Put your N-Gage games here:") / 2, y0 + 30, "Put your N-Gage games here:", 0xffdce0e6);
            const QString path = gGamesDirShown(); gJ24.shadowed(q, cx - gJ24.width(path) / 2, y0 + 72, path, 0xffffb52e, 0xff000000, 2);
            const char *const *l2 = putHints();
            for (int k = 0; l2[k]; k++) gJ20.draw(q, cx - gJ20.width(l2[k]) / 2, y0 + 130 + k * 28, l2[k], 0xffa8aeb8);
        }
        iRowCache.clear(); iMInfoSig = QString();
    }
    p.drawImage(0, 0, iMBg);
    QString isig = QString("P|%1|%2|%3|%4|%5").arg(cur).arg(iPressSlot).arg(keysLook).arg(cur >= 0 ? (int)iGames[cur].coverIsShot + 2 * speedSmooth(iGames[cur]) : -1).arg(busy);
    if (isig != iMInfoSig || iMInfo.isNull()) {
        iMInfoSig = isig; iMInfo = iMBg.copy(0, 44, 360, 236);
        QPainter q(&iMInfo); q.translate(0, -44);
        QString cnt = busy ? QString("PREPARING...") : (!iStatus.isEmpty() ? iStatus.toUpper() : QString("%1 GAMES").arg(n));
        gS8.draw(q, 188, 60, cnt, 0xff8c939e, 1);
        int kind = 0;
        if (cur >= 0) {
            const Game &g = iGames[cur]; kind = statusKind(g.status);
            q.drawImage(25, 61, fitCover(g, 134, 134));
            QStringList w = g.name.split(' ', QString::SkipEmptyParts), lines; QString l;
            foreach (const QString &x, w) { QString t = l.isEmpty() ? x : l + " " + x; if (gJ24.width(t) > 164 && !l.isEmpty()) { lines << l; l = x; } else l = t; }
            if (!l.isEmpty()) lines << l;
            while (lines.size() > 3) { lines[2] += " " + lines.takeLast(); }
            for (int i = 0; i < lines.size(); i++) { while (gJ24.width(lines[i]) > 164 && lines[i].size() > 2) lines[i] = lines[i].left(lines[i].size() - 2) + QChar(0x2026);
                gJ24.shadowed(q, 188, 80 + i * 24 - 4, lines[i], 0xffffffff, 0xff000000, 2); }
            const int sy = 80 + lines.size() * 24 + 10;
            drawLed(q, 188, sy - 3, kind, false); gS8.draw(q, 208, sy - 1, KStTxt[kind], KStCol[kind], 1);
            if (speedHasModes(g)) drawSpeed(q, QRect(188, 182, 160, 24), speedSmooth(g));
        }
        const QString pl = keysLook ? "btn_play_keys" : "btn_play", ke = keysLook ? "btn_keys_keys" : "btn_keys";
        q.drawImage(72, 218, iA[iPressSlot == 2 ? pl + "_pressed" : ((cur < 0 || kind == 0) ? pl + "_dim" : pl)]);
        q.drawImage(204, 218, iA[iPressSlot == 3 ? ke + "_pressed" : ke]);
    }
    p.drawImage(0, 44, iMInfo);
    p.save(); p.setClipRect(4, KPLt, KPRw, KPLh);
    const int first = qMax(0, (int)iScroll / 48), rows = menu3Rows();
    for (int i = first; i < rows && i < first + 9; i++) {
        const int y = KPLt + i * 48 - (int)iScroll, key = i * 2 + (i == cur ? 1 : 0);
        if (!iRowCache.contains(key)) {
            QImage r = iMBg.copy(4, KPLt, KPRw, 48); QPainter q(&r); q.translate(-239, 0);
            const bool sel = i == cur;
            if (sel) { q.drawImage(QRect(243, 1, KPRw, 46), iA["row_selected"]); q.setBrush(Qt::white); q.setPen(Qt::NoPen);
                QPolygon tri; tri << QPoint(247, 18) << QPoint(247, 30) << QPoint(253, 24); q.drawPolygon(tri); }
            q.drawImage(258, 4, iA["thumb_frame"]);
            if (i >= n) { q.drawImage(258, 4, iA["add_row_icon"]); gJ20.draw(q, 308, 7 - 4, "ADD GAME", 0xffc9ced6); gS8.draw(q, 308, 30, "ZIP, FOLDER, IMAGE, SIS", 0xff8c939e, 1); }
            else {
            const Game &g = iGames[i]; const int kind = statusKind(g.status);
            q.drawImage(259, 5, fitCover(g, 38, 38));
            QString nm = g.name; while (gJ20.width(nm) > 262 && nm.size() > 2) nm = nm.left(nm.size() - 2) + QChar(0x2026);
            if (sel) gJ20.shadowed(q, 308, 7 - 4, nm, 0xffffffff, 0xff5a0306, 1); else gJ20.draw(q, 308, 7 - 4, nm, 0xffdce0e6);
            drawLed(q, 306, 27, kind, sel); gS8.draw(q, 324, 30, KStTxt[kind], sel ? 0xffffe3df : KStCol[kind], 1);
            }
            if (i < rows - 1 && !sel && i + 1 != cur) q.drawImage(QRect(248, 47, KPRw - 10, 1), iA["list_divider"]);
            q.end(); iRowCache.insert(key, r);
        }
        p.drawImage(4, y + addRowShift(n, true), iRowCache[key]);
    }
    p.restore();
    if (rows > 7) {
        const int range = KPLh - 8, th = qMax(26, range * 7 / rows), ty = KPLt + 4 + (int)((range - th) * iScroll / qMax(1, menu3Max()));
        p.drawImage(QRect(346, ty, 8, th), iA["scroll_thumb"]);
    }
}
void NgView::menu3Visible()
{
    if (iCur < 0) return;
    const float top = iCur * 48.0f, bot = top + 48.0f;
    const float vh = iPortrait ? KPLh : 288;
    if (top < iScroll) iScroll = top; else if (bot > iScroll + vh) iScroll = bot - vh;
    if (iScroll < 0) iScroll = 0; if (iScroll > menu3Max()) iScroll = (float)menu3Max();
}
// ---------------------------------------------------------------- "ADD GAME": our own file list (the phone's dialog cannot be checked by the autotest and does not pick folders)
static const int KBrRow = 44;
void NgView::openAddGame() { if (iImport) return; iBrPage = 0; iScreen = 5; fx("select", ticks1(1), iClock.elapsed()); iUiDirty = true; }
int NgView::brRows() const { return qMax(1, (uiH() - 48 - 60) / KBrRow); }
QStringList NgView::brItems() const       // "+" = add this folder, "name/" = folder, "name" = file
{
    QStringList o;
    if (iBrDir.isEmpty()) { if (QDir("E:/").exists()) o << "E:/"; if (QDir("F:/").exists()) o << "F:/"; o << "C:/Data/"; return o; }
    const QDir d(iBrDir);
    bool game = false; foreach (const QString &f, d.entryList(QDir::Files)) if (f.endsWith(".app", Qt::CaseInsensitive) && f.compare("gsbapp.app", Qt::CaseInsensitive)) game = true;
    if (game) o << "+";
    foreach (const QFileInfo &f, d.entryInfoList(QDir::Dirs | QDir::Files | QDir::NoDotAndDotDot, QDir::DirsFirst | QDir::Name | QDir::IgnoreCase))
        if (!f.fileName().startsWith('.')) o << (f.isDir() ? f.fileName() + "/" : f.fileName());
    return o;
}
void NgView::paintFiles(QPainter &p)
{
    const int W = uiW(), H = uiH(), per = brRows();
    const QStringList it = brItems(); const int pages = qMax(1, (it.size() + per - 1) / per); iBrPage = qBound(0, iBrPage, pages - 1);
    p.fillRect(0, 0, W, H, QColor(0x0b, 0x0d, 0x10));
    gJ24.shadowed(p, 12, 6, "ADD GAME", 0xffffffff, 0xff000000, 2);
    QString where = iBrDir.isEmpty() ? QString("CHOOSE A DRIVE") : QString(iBrDir).replace('/', '\\');
    while (gS8.width(where, 1) > W - 160 && where.size() > 4) where = QString("..") + where.mid(3);
    gS8.draw(p, 150, 18, where, 0xff8c939e, 1);
    for (int k = 0; k < per && iBrPage * per + k < it.size(); k++) {
        const QString e = it[iBrPage * per + k]; const int y = 48 + k * KBrRow;
        const bool dir = e.endsWith('/'), add = e == "+";
        p.fillRect(8, y + 2, W - 16, KBrRow - 4, QColor(add ? 0x2e : 0x1a, add ? 0x6a : 0x1d, add ? 0x3a : 0x23));
        QString n = add ? QString("ADD THIS GAME FOLDER") : (dir && !iBrDir.isEmpty() ? e.left(e.size() - 1) : e);
        while (gJ20.width(n) > W - 130 && n.size() > 4) n = n.left(n.size() - 2) + QChar(0x2026);
        gJ20.draw(p, 20, y + 8, n, add ? 0xffffffff : (dir ? 0xffffb52e : 0xffdce0e6));
        if (dir) gS8.draw(p, W - 70, y + 18, "FOLDER", 0xff8c939e, 1);
    }
    if (it.isEmpty()) gJ20.draw(p, 20, 70, "This folder is empty.", 0xff8c939e);
    static const char *const b[4] = { "BACK", "UP", "DOWN", "CLOSE" };
    const int bw = W / 4;
    for (int k = 0; k < 4; k++) {
        const bool on = k == 1 ? iBrPage > 0 : (k == 2 ? iBrPage < pages - 1 : true);
        p.fillRect(k * bw + 4, H - 54, bw - 8, 48, QColor(0x2a, 0x2e, 0x35));
        gJ20.draw(p, k * bw + (bw - gJ20.width(b[k])) / 2, H - 44, b[k], on ? 0xffffffff : 0xff5a606a);
    }
}
void NgView::filesTap(float x, float y)
{
    const int W = uiW(), H = uiH(), per = brRows(); const QStringList it = brItems();
    iUiDirty = true;
    if (y >= H - 56) {
        const int k = qBound(0, (int)(x / (W / 4)), 3);
        fx("nav", ticks1(0), iClock.elapsed());
        if (k == 3) iScreen = 0;
        else if (k == 1) iBrPage--;
        else if (k == 2) iBrPage++;
        else if (iBrDir.isEmpty()) iScreen = 0;
        else { QString d = iBrDir; d.chop(1); const int c = d.lastIndexOf('/'); iBrDir = (c < 0 || iBrDir == "C:/Data/") ? QString() : d.left(c + 1); iBrPage = 0; }
        if (iBrPage < 0) iBrPage = 0;
        return;
    }
    if (y < 48) return;
    const int i = iBrPage * per + (int)((y - 48) / KBrRow);
    if ((int)((y - 48) / KBrRow) >= per || i >= it.size()) return;
    const QString e = it[i];
    fx("select", ticks1(1), iClock.elapsed());
    if (e.endsWith('/')) { iBrDir = iBrDir.isEmpty() ? e : iBrDir + e; iBrPage = 0; return; }
    iAddSource = e == "+" ? iBrDir.left(iBrDir.size() - 1) : iBrDir + e;
    LOG(QString("add game: %1").arg(iAddSource));
    iScreen = 0; startImport(iAddSource);
}
// the game is in the library; the original is the user's: it goes only if they say so
void NgView::paintAsk(QPainter &p)
{
    const int W = uiW(), H = uiH();
    p.fillRect(0, 0, W, H, QColor(0x0b, 0x0d, 0x10));
    const QString n = QFileInfo(iAddSource).fileName();
    const char *const l[2] = { "Game added.", "Delete the original file?" };
    for (int k = 0; k < 2; k++) gJ24.shadowed(p, (W - gJ24.width(l[k])) / 2, H / 2 - 110 + k * 34, l[k], 0xffffffff, 0xff000000, 2);
    QString s = n; while (gJ20.width(s) > W - 40 && s.size() > 4) s = s.left(s.size() - 2) + QChar(0x2026);
    gJ20.draw(p, (W - gJ20.width(s)) / 2, H / 2 - 30, s, 0xffffb52e);
    p.fillRect(W / 2 - 170, H / 2 + 30, 160, 60, QColor(0x2e, 0x6a, 0x3a)); p.fillRect(W / 2 + 10, H / 2 + 30, 160, 60, QColor(0x6a, 0x2a, 0x2a));
    gJ20.draw(p, W / 2 - 90 - gJ20.width("KEEP") / 2, H / 2 + 46, "KEEP", 0xffffffff);
    gJ20.draw(p, W / 2 + 90 - gJ20.width("DELETE") / 2, H / 2 + 46, "DELETE", 0xffffffff);
}
void NgView::askTap(float x, float y)
{
    const int W = uiW(), H = uiH();
    if (y < H / 2 + 30 || y >= H / 2 + 90) return;
    if (x >= W / 2 - 170 && x < W / 2 - 10) iStatus = QString("original kept");
    else if (x >= W / 2 + 10 && x < W / 2 + 170) { const bool ok = QFile::remove(iAddSource); LOG(QString("add game: original removed by the user: %1 (%2)").arg(iAddSource).arg(ok)); iStatus = QString(ok ? "original deleted" : "could not delete"); }
    else return;
    fx("select", ticks1(1), iClock.elapsed()); iAddSource = QString(); iScreen = 0; iMBgSig = QString(); iUiDirty = true;
}
// 0.0.12: why a game was not added, in full: the header has room for two or three words only
void NgView::paintProblem(QPainter &p)
{
    const int W = uiW(), H = uiH();
    p.fillRect(0, 0, W, H, QColor(0x0b, 0x0d, 0x10));
    gJ24.shadowed(p, (W - gJ24.width("GAME NOT ADDED")) / 2, 40, "GAME NOT ADDED", 0xffffb52e, 0xff000000, 2);
    QStringList lines; QString cur;
    foreach (QString w, iProblem.split(' ', QString::SkipEmptyParts)) {
        while (gJ20.width(w) > W - 40 && w.size() > 4) w = w.left(w.size() - 2) + QChar(0x2026);      // a very long file name
        if (!cur.isEmpty() && gJ20.width(cur + " " + w) > W - 40) { lines << cur; cur = w; } else cur += (cur.isEmpty() ? "" : " ") + w; }
    lines << cur;
    for (int k = 0; k < lines.size() && 90 + k * 28 < H - 110; k++) gJ20.draw(p, (W - gJ20.width(lines[k])) / 2, 90 + k * 28, lines[k], 0xffffffff);
    p.fillRect(W / 2 - 80, H - 84, 160, 60, QColor(0x2a, 0x30, 0x3a));
    gJ20.draw(p, W / 2 - gJ20.width("OK") / 2, H - 68, "OK", 0xffffffff);
}
void NgView::paintLocked(QPainter &p)
{
    const int W = uiW(), H = uiH();
    p.fillRect(0, 0, W, H, QColor(0x0b, 0x0d, 0x10));
    QString n = (iCur >= 0 && iCur < iGames.count()) ? iGames[iCur].name : QString();
    while (gJ24.width(n) > W - 20 && n.size() > 4) n = n.left(n.size() - 2) + QChar(0x2026);
    p.save(); p.scale(2, 2);        // the verdict has to be readable at a glance, also in portrait
    const char *const big[2] = { "TEMPORARILY", "NOT SUPPORTED" };
    for (int k = 0; k < 2; k++) gJ24.shadowed(p, (W / 2 - gJ24.width(big[k])) / 2, H / 4 - 70 + k * 24, big[k], 0xffffb52e, 0xff000000, 1);
    p.restore();
    gJ24.draw(p, (W - gJ24.width(n)) / 2, H / 2 - 30, n, 0xffffffff);
    const bool locked = iCur >= 0 && iCur < iGames.count() && iGames[iCur].status == "copy protected";
    const char *const why = locked ? "This game is copy protected." : "We are working on it.";
    gJ20.draw(p, (W - gJ20.width(why)) / 2, H / 2 + 6, why, 0xffc9ced6);
    p.fillRect(W / 2 - 80, H / 2 + 40, 160, 60, QColor(0x2a, 0x30, 0x3a));
    gJ20.draw(p, W / 2 - gJ20.width("OK") / 2, H / 2 + 56, "OK", 0xffffffff);
}
void NgView::startImport(const QString &one, bool full)
{
    if (iImport) return;
    iImport = new ImportThread(); iImport->one = one; iImport->full = full; iImport->start(QThread::LowPriority);
    iStatus = QString(); iMBgSig = QString(); iUiDirty = true;
}
void NgView::menu3Key(int sc)
{
    const int n = iGames.count();
    if (sc == 0xa5) { iScreen = 1; fx("select", ticks1(1), iClock.elapsed()); iUiDirty = true; return; }
    if (!n) return;
    const int was = iCur;
    if (sc == ScanUp) iCur = qMax(0, iCur - 1);
    else if (sc == ScanDown) { if (iCur < n - 1) iCur++; }
    else if (sc == ScanOk) { startGame(iCur); return; }
    else if (sc == 0xa4) { iWantMap = true; startGame(iCur); return; }
    if (sc == ScanUp || sc == ScanDown) {
        if (iCur != was) fx("nav", ticks1(0), iClock.elapsed());
        else { QList<FxTick> l; FxTick a = { 0, 0 }, b = { 70, 0 }; l << a << b; fx(0, l, iClock.elapsed()); }   // end of the list: double tick
    }
    menu3Visible(); iUiDirty = true;
}
void NgView::menu3Tap(float x, float y)
{
    const int n = iGames.count();
    if (iPortrait) {
        if (y < 44) { if (x >= 294) { LOG("ui: exit button"); qApp->quit(); } else if (x >= 192) { iScreen = 1; fx("select", ticks1(1), iClock.elapsed()); iUiDirty = true; } return; }
        if (x >= 4 && x < 4 + KPRw && y >= KPLt && y < KPLt + KPLh) {
            const int i = (int)((y - KPLt + iScroll) / 48);
            if (i >= 0 && i < n) { if (i == iCur) startGame(i); else { iCur = i; fx("nav", ticks1(0), iClock.elapsed()); iUiDirty = true; } }
            else if ((n && i == n) || (!n && y >= KPLt + addRowShift(0, true) && y < KPLt + addRowShift(0, true) + 48)) openAddGame();
            return;
        }
        if (n && x >= 188 && x < 348 && y >= 174 && y < 214 && speedHasModes(iGames[iCur])) { speedSet(iGames[iCur], x >= 268); fx("nav", ticks1(0), iClock.elapsed()); iUiDirty = true; return; }
        if (n && y >= 218 && y < 272) { if (x >= 72 && x < 194) startGame(iCur); else if (x >= 204 && x < 286) { iWantMap = true; startGame(iCur); } }
        return;
    }
    if (y < 40) {
        if (x >= 574) { LOG("ui: exit button"); qApp->quit(); }
        else if (x >= 494) { iScreen = 1; fx("select", ticks1(1), iClock.elapsed()); iUiDirty = true; }
        return;
    }
    if (x >= 243 && x < 607 && y >= 54 && y < 342) {
        const int i = (int)((y - 54 + iScroll) / 48);
        if (i >= 0 && i < n) { if (i == iCur) startGame(i); else { iCur = i; fx("nav", ticks1(0), iClock.elapsed()); iUiDirty = true; } }
        else if ((n && i == n) || (!n && y >= 54 + addRowShift(0, false) && y < 54 + addRowShift(0, false) + 48)) openAddGame();
        return;
    }
    if (n && x >= 22 && x < 202 && y >= 240 && y < 290 && speedHasModes(iGames[iCur])) { speedSet(iGames[iCur], x >= 112); fx("nav", ticks1(0), iClock.elapsed()); iUiDirty = true; return; }
    if (n && y >= 292 && y < 346) {
        if (x >= 12 && x < 134) startGame(iCur);
        else if (x >= 144 && x < 226) { iWantMap = true; startGame(iCur); }
    }
}
int NgView::menu3Slot(float x, float y) const
{
    if (iPortrait) { if (y >= 218 && y < 272) { if (x >= 72 && x < 194) return 2; if (x >= 204 && x < 286) return 3; } return 0; }
    if (y >= 292 && y < 346) { if (x >= 12 && x < 134) return 2; if (x >= 144 && x < 226) return 3; }
    return 0;
}

void NgView::paintLauncher(QPainter &p)
{
    const int W = uiW(), H = uiH();
    if (splashOn()) { if (!iSplashImg.isNull()) p.drawImage(QRect(0, 0, uiW(), uiH()), iSplashImg); else p.fillRect(0, 0, uiW(), uiH(), Qt::black); return; }
    if (carousel() && iM3) { paintMenu3(p); return; }
    if (carousel()) {
        // 0.6.2: on the 808 a full QPainter redraw of this screen costs 50-100 ms, so the parts that do not move are cached:
        // background + title bar, the lower half (name, status, buttons), and one picture per cartridge; while the cartridges glide
        // a frame is three image copies.
        const QColor purple(0x5b, 0x3c, 0x9a), ink(0x3a, 0x2a, 0x55), cream(0xef, 0xe5, 0xcf), stripe(0xe6, 0xdb, 0xc2);
        QFont f = p.font(); f.setBold(true); f.setStyleStrategy(QFont::NoAntialias);
        const int n = iGames.count();
        QString bsig = QString("%1|%2|%3").arg(iStatus).arg(n).arg(iPressSlot == 4 ? 4 : (iPressSlot == 5 ? 5 : 0));
        if (bsig != iMBgSig || iMBg.isNull()) {
            iMBgSig = bsig;
            iMBg = QImage(640, 360, QImage::Format_RGB16);
            QPainter q(&iMBg);
            q.fillRect(0, 0, W, H, cream);
            for (int y = 40; y < H; y += 4) q.fillRect(0, y, W, 1, stripe);
            q.fillRect(0, 0, W, 38, purple);                                    // title bar of the "window"
            f.setPixelSize(24); q.setFont(f); q.setPen(QColor(0xf6, 0xf0, 0xe0));
            q.drawText(QRect(12, 2, 140, 34), Qt::AlignVCenter | Qt::AlignLeft, QString::fromUtf8("G\xCE\x94GE"));
            f.setPixelSize(14); q.setFont(f); q.setPen(QColor(0xc9, 0xbb, 0xe8));
            q.drawText(QRect(150, 2, 370, 34), Qt::AlignVCenter | Qt::AlignRight, iStatus.isEmpty() ? QString("%1 games").arg(n) : iStatus);
            QRect set(W - 104, 5, 44, 28), ex(W - 54, 5, 44, 28);
            bevel(q, set, QColor(0xc8, 0xbc, 0xe0), iPressSlot == 4); bevel(q, ex, QColor(0xc8, 0xbc, 0xe0), iPressSlot == 5);
            q.setPen(ink); f.setPixelSize(14); q.setFont(f);
            q.drawText(set, Qt::AlignCenter, "SET"); q.drawText(ex, Qt::AlignCenter, "X");
            if (!n) {
                f.setPixelSize(16); q.setFont(f); q.setPen(ink);
                q.drawText(QRect(24, 110, W - 48, 120), Qt::AlignCenter | Qt::TextWordWrap, QString("No games yet.\nCopy your games into\n%1\\\n(a folder, .zip or .sis per game)").arg(gGamesDirShown()));
            }
        }
        p.drawImage(0, 0, iMBg);
        if (!n) return;
        // cartridges: the centre one big, neighbours smaller; positions follow iCar, which glides towards iCur
        const int base = (int)floor(iCar + 0.5f);
        for (int pass = 0; pass < 2; pass++) for (int k = -3; k <= 3; k++) {
            int i = (base + k) % n; if (i < 0) i += n;
            if (n < 5 && (k < -(n - 1) / 2 || k > n / 2)) continue;              // few games: never show one twice
            float d = (float)(base + k) - iCar, ad = fabs(d);
            if (ad > 2.6f) continue;
            if ((pass == 0) != (ad >= 0.5f)) continue;                          // the centre one last, on top
            float s = ad >= 1.0f ? 0.58f : 1.0f - 0.42f * ad;
            int w = (int)(128 * s), h = (int)(120 * s), cx = 320 + (int)(d * 120), cy = 110;
            QRect r(cx - w / 2, cy - h / 2, w, h);
            for (int z = 0; z < 2; z++) {                                       // two cached sizes per cartridge: small (0.58) and big
                QImage &ci = iCart[i * 2 + z];
                if (!ci.isNull()) continue;
                const float zs = z ? 1.0f : 0.58f; const int cw = (int)(128 * zs), ch = (int)(120 * zs);
                ci = QImage(cw, ch, QImage::Format_RGB16);
                QPainter q(&ci);
                QColor c(KCartCol[i % 8]);
                if (statusKind(iGames[i].status) == 0) c = QColor(0x9a, 0x94, 0x8a);
                bevel(q, QRect(0, 0, cw, ch), c, false);
                const QRect lab = QRect(0, 0, cw, ch).adjusted(cw / 12, ch / 12, -cw / 12, -ch / 12);     // the cartridge's label = the game's picture
                q.fillRect(lab, c.lighter(135));
                const QImage &cv = iGames[i].cover;
                if (!cv.isNull()) {
                    if (iGames[i].coverIsShot) {                                // title screen: fill the label, crop the middle
                        QImage t = cv.scaled(lab.size(), Qt::KeepAspectRatioByExpanding, Qt::SmoothTransformation);
                        q.drawImage(lab.topLeft(), t, QRect((t.width() - lab.width()) / 2, (t.height() - lab.height()) / 3, lab.width(), lab.height()));
                    } else {                                                    // icon: whole, pixel-sharp, as big as fits
                        int k = qMax(1, qMin(lab.width() / cv.width(), lab.height() / cv.height()));
                        QImage t = cv.scaled(cv.width() * k, cv.height() * k, Qt::KeepAspectRatio, Qt::FastTransformation);
                        if (t.width() > lab.width() || t.height() > lab.height()) t = cv.scaled(lab.size(), Qt::KeepAspectRatio, Qt::SmoothTransformation);
                        q.drawImage(lab.x() + (lab.width() - t.width()) / 2, lab.y() + (lab.height() - t.height()) / 2, t);
                    }
                }
            }
            if (ad < 0.5f) { p.fillRect(r.adjusted(-8, -8, 8, 8), purple); p.fillRect(r.adjusted(-5, -5, 5, 5), cream); }
            const QImage &sm = iCart[i * 2], &bg = iCart[i * 2 + 1];
            if (w == sm.width()) p.drawImage(r.topLeft(), sm);
            else if (w == bg.width()) p.drawImage(r.topLeft(), bg);
            else p.drawImage(r, bg);                                              // in between, while gliding
        }
        const int cur = qBound(0, iCur, n - 1);
        QString isig = QString("%1|%2|%3").arg(cur).arg(iPressSlot).arg(iSeenTouch);
        if (isig != iMInfoSig || iMInfo.isNull()) {
            iMInfoSig = isig;
            iMInfo = iMBg.copy(0, 180, 640, 180);
            QPainter q(&iMInfo); q.translate(0, -180);
            const Game &g = iGames[cur];
            QString name = g.name.toUpper();
            f.setPixelSize(26); if (QFontMetrics(f).width(name) > 400) f.setPixelSize(19);
            q.setFont(f); q.setPen(ink);
            q.drawText(QRect(110, 184, 420, 36), Qt::AlignCenter, name);
            f.setPixelSize(26); q.setFont(f); q.setPen(purple);
            q.drawText(QRect(70, 184, 40, 36), Qt::AlignCenter, "<"); q.drawText(QRect(530, 184, 40, 36), Qt::AlignCenter, ">");
            const int kind = statusKind(g.status);
            static const char *const words[3] = { "Not ready yet", "Give it a try", "Plays great!" };
            const QColor col[3] = { QColor(0x8a, 0x84, 0x7a), QColor(0xb0, 0x7a, 0x08), QColor(0x2e, 0x9a, 0x4a) };
            f.setPixelSize(16); q.setFont(f); q.setPen(col[kind]);
            q.drawText(QRect(120, 222, 400, 24), Qt::AlignCenter, QString(kind == 2 ? "* * *   " : (kind == 1 ? "*   " : "")) + words[kind]);
            QRect play(130, 262, 172, 56), keys(338, 262, 172, 56);
            bevel(q, play, kind ? QColor(0x7a, 0xc8, 0x7a) : QColor(0xb8, 0xc4, 0xb8), iPressSlot == 2);
            bevel(q, keys, QColor(0xc8, 0xbc, 0xe0), iPressSlot == 3);
            f.setPixelSize(24); q.setFont(f); q.setPen(ink);
            q.drawText(play, Qt::AlignCenter, "PLAY"); q.drawText(keys, Qt::AlignCenter, "KEYS");
            if (!iSeenTouch) {                                                  // no touch yet: say which phone keys do what
                f.setPixelSize(12); q.setFont(f); q.setPen(QColor(0x7a, 0x6c, 0x98));
                q.drawText(QRect(0, 328, W, 22), Qt::AlignCenter, "< >  choose      OK  play      left soft  keys      right soft  settings");
            }
        }
        p.drawImage(0, 180, iMInfo);
        return;
    }
    const QColor acc(0x8a, 0x5c, 0xff), line(70, 70, 74), dim(150, 150, 155);
    p.fillRect(0, 0, W, H, Qt::black);
    QFont f = p.font();
    if (iScreen == 0) {
        p.save(); p.setClipRect(0, 50, W, H - 50);
        for (int i = 0; i < iGames.count(); i++) {
            int y = 56 + i * 54 - (int)iScroll;
            if (y > H || y + 46 < 50) continue;
            QRect r(24, y, W - 56, 46);
            p.setPen(i == iSel ? acc : line); p.setBrush(Qt::NoBrush);
            p.drawRoundedRect(r, 6, 6);
            f.setPixelSize(iPortrait ? 18 : 20); p.setFont(f); p.setPen(Qt::white);
            p.drawText(r.adjusted(14, iPortrait ? 3 : 0, -10, iPortrait ? -18 : 0), Qt::AlignVCenter | Qt::AlignLeft, iGames[i].name);
            f.setPixelSize(iPortrait ? 12 : 13); p.setFont(f); p.setPen(dim);
            p.drawText(r.adjusted(14, iPortrait ? 26 : 0, -16, iPortrait ? -2 : 0), Qt::AlignVCenter | (iPortrait ? Qt::AlignLeft : Qt::AlignRight), iGames[i].status);
        }
        if (maxScroll() > 0) {
            int track = H - 56 - 8, bar = track * (H - 56) / (iGames.count() * 54); if (bar < 24) bar = 24;
            int by = 56 + (int)((track - bar) * iScroll / maxScroll());
            p.fillRect(W - 24, by, 4, bar, line);
        }
        p.restore();
        if (iGames.isEmpty()) {
            f.setPixelSize(16); p.setFont(f); p.setPen(dim);
            p.drawText(QRect(24, 120, W - 48, 100), Qt::AlignCenter | Qt::TextWordWrap, QString("Copy your games into %1\\").arg(gGamesDirShown()));
        }
    } else if (iM3 && !gOldSet) {
        paintSettings3(p); return;
    } else {
        f.setPixelSize(20); p.setFont(f);
        const char *rot[3] = { "auto", "normal", "flipped" };
        QString rows[9] = { QString("Volume"), QString("Layout"), QString("Screen"), QString("Skin"), QString("Buttons on screen"), QString("Picture without buttons"), QString("Tick on button press"), QString("Vibration in games"), QString("Interface sounds") };
        QString vals[9] = { QString("%1%").arg(iVolume), QString(iPortrait ? "portrait" : "landscape"), QString(iPortrait ? "-" : rot[iRotMode % 3]),
                            QString(KSkinNames[iSkin % 4]), QString(iBareMode == 0 ? "auto" : "always"), QString(iScaleMode == 0 ? "sharp" : (iScaleMode == 1 ? "smooth" : "exact")), QString(!gTickOn ? "off" : gTickStrong ? "strong" : "soft"), QString(gGameVibraOn ? "on" : "off"), QString(gUiSndOn ? "on" : "off") };
        for (int i = 0; i < 9; i++) {
            QRect r(24, 52 + i * 31, W - 48, 29);
            f.setPixelSize(18); p.setFont(f);
            p.setPen(line); p.setBrush(Qt::NoBrush); p.drawRoundedRect(r, 6, 6);
            p.setPen(Qt::white); p.drawText(r.adjusted(16, 0, -16, 0), Qt::AlignVCenter | Qt::AlignLeft, rows[i]);
            if (i == 0) {
                QRect minus(W - 240, r.y() + 2, 50, 25), plus(W - 90, r.y() + 2, 50, 25);
                p.setPen(line); p.drawRoundedRect(minus, 6, 6); p.drawRoundedRect(plus, 6, 6);
                p.setPen(Qt::white); p.drawText(minus, Qt::AlignCenter, "-"); p.drawText(plus, Qt::AlignCenter, "+");
                p.setPen(acc); p.drawText(QRect(W - 190, r.y(), 100, 29), Qt::AlignCenter, vals[i]);
            } else { p.setPen(acc); p.drawText(r.adjusted(16, 0, -16, 0), Qt::AlignVCenter | Qt::AlignRight, vals[i]); }
        }
        f.setPixelSize(13); p.setFont(f); p.setPen(dim);
        f.setPixelSize(11); p.setFont(f);
        p.drawText(QRect(24, iPortrait ? 340 : 334, W - 48, iPortrait ? 90 : 24), Qt::AlignCenter | Qt::TextWordWrap,
                   QString(GAGE_VER ".  To remap buttons: hold a finger on the game picture for one second.   Credits >"));
    }
    // header drawn last, over the list
    p.fillRect(0, 0, W, 50, Qt::black);
    f.setPixelSize(22); p.setFont(f); p.setPen(Qt::white);
    p.drawText(QRect(24, 10, 150, 34), Qt::AlignVCenter | Qt::AlignLeft, iScreen == 0 ? QString::fromUtf8("G\xCE\x94GE") : QString("Settings"));
    f.setPixelSize(13); p.setFont(f); p.setPen(acc);
    if (!iPortrait) p.drawText(QRect(130, 10, 270, 34), Qt::AlignVCenter | Qt::AlignRight, iStatus);
    else if (!iStatus.isEmpty()) p.drawText(QRect(24, H - 24, W - 48, 20), Qt::AlignCenter, iStatus);
    QRect set(W - 224, 12, 110, 28), ex(W - 104, 12, 80, 28);
    p.setPen(line); p.setBrush(Qt::NoBrush);
    if (iScreen == 0) { p.drawRoundedRect(set, 6, 6); p.setPen(Qt::white); p.drawText(set, Qt::AlignCenter, "Settings"); p.setPen(line); }
    p.drawRoundedRect(ex, 6, 6);
    p.setPen(Qt::white);
    p.drawText(ex, Qt::AlignCenter, iScreen == 0 ? QString("Exit") : QString("Back"));
    p.setPen(line); p.drawLine(24, 48, W - 24, 48);
}

static QRect keyRect(const Key &k) { return k.shape ? QRect(k.x - k.w, k.y - k.w, 2 * k.w, 2 * k.w) : QRect(k.x, k.y, k.w, k.h); }

// the pad of the portrait layout is drawn by the program, coloured after the chosen skin
void NgView::paintPortraitPadRaw(QPainter &p)
{
    static const QRgb body[4] = { 0xff9a9ca3, 0xff2b2f38, 0xff17171b, 0xff000000 };
    static const QRgb cap[4] = { 0xff3a3c42, 0xffc75a1e, 0xff2c2c33, 0xff161618 };
    const int skin = iSkin % 4;
    const QColor acc(0x8a, 0x5c, 0xff);
    p.fillRect(0, 0, 360, 640, Qt::black);
    p.fillRect(0, 424, 360, 216, QColor(body[skin]));
    p.setRenderHint(QPainter::Antialiasing, true);
    QFont f = p.font(); f.setBold(true);
    const Key *lists[2] = { iKeys, iOverlay ? iOvKeys : 0 };
    int counts[2] = { iNKeys, iOverlay ? KKeysOverlayCount : 0 };
    for (int l = 0; l < 2; l++) for (int i = 0; i < counts[l]; i++) {
        const Key &k = lists[l][i];
        if (l == 0 && iOverlay && !k.stay) continue;
        QString id(k.id);
        bool lit = l == 1 ? iDown.contains(k.scan) : (k.action == 1 ? iExitHeld : (k.action == 2 ? iToggleHeld || iOverlay : iLit.contains(id)));
        int scan = (l == 0 && !k.action) ? iPad.scan(id, k.scan) : k.scan;
        QString text = k.action == 1 ? QString("EXIT") : (k.action == 2 ? QString("123") : (id == "menu" || id == "edit" || id == "clear" || id == "call") && !iPad.m.contains(id) ? id.toUpper() : padKeyName(scan));
        QRect r = keyRect(k).adjusted(1, 1, -1, -1);
        p.setPen(QPen(iMap && l == 0 && iMapSel == id ? QColor(Qt::yellow) : QColor(90, 90, 100), iMap && iMapSel == id ? 3 : 1));
        p.setBrush(lit ? acc : QColor(k.action == 1 ? qRgb(150, 40, 40) : cap[skin]));
        if (k.shape) p.drawEllipse(r); else p.drawRoundedRect(r, 8, 8);
        f.setPixelSize(k.shape ? (text.size() > 2 ? 16 : 28) : (text.size() > 2 ? 13 : 20)); p.setFont(f);
        p.setPen(Qt::white); p.drawText(r, Qt::AlignCenter, text);
    }
    // floating stick: the ring shows where it rests, the knob follows the directions
    int dx = (iLit.contains("right") ? 1 : 0) - (iLit.contains("left") ? 1 : 0);
    int dy = (iLit.contains("down") ? 1 : 0) - (iLit.contains("up") ? 1 : 0);
    p.setPen(QPen(iMap && !iMapSel.isEmpty() && (iMapSel == "up" || iMapSel == "down" || iMapSel == "left" || iMapSel == "right") ? QColor(Qt::yellow) : QColor(90, 90, 100), 2));
    p.setBrush(QColor(cap[skin])); p.drawEllipse(QPoint(iDx, iDy), iDr, iDr);
    static const int at[4][2] = { { 0, -1 }, { 0, 1 }, { -1, 0 }, { 1, 0 } };
    f.setPixelSize(15); p.setFont(f);
    for (int d = 0; d < 4; d++) {
        QRect r(iDx + at[d][0] * (iDr - 15) - 28, iDy + at[d][1] * (iDr - 13) - 11, 56, 22);
        p.setPen(iLit.contains(KDirIds[d]) ? QColor(Qt::white) : QColor(170, 170, 180));
        if (iPad.m.contains(KDirIds[d])) p.drawText(r, Qt::AlignCenter, padKeyName(iPad.scan(KDirIds[d], 0)));
        else {                                          // the phone's font has no side triangles: draw them
            const QPoint c = r.center(), u(at[d][0] * 7, at[d][1] * 7), v(at[d][1] * 7, at[d][0] * 7);
            const QPoint tri[3] = { c + u, c - u + v, c - u - v };
            const QColor col = p.pen().color();
            p.save(); p.setPen(Qt::NoPen); p.setBrush(col); p.drawPolygon(tri, 3); p.restore();
        }
    }
    p.setPen(QPen(iMap && iMapSel == "ok" ? QColor(Qt::yellow) : QColor(120, 120, 130), 2));
    p.setBrush(iLit.contains("ok") || dx || dy ? acc : QColor(60, 60, 68));
    p.drawEllipse(QPoint(iDx + dx * 24, iDy + dy * 24), iDok + 3, iDok + 3);
    p.setPen(Qt::white); p.drawText(QRect(iDx + dx * 24 - 30, iDy + dy * 24 - 11, 60, 22), Qt::AlignCenter, padKeyName(iPad.scan("ok", 0xa7)));
    p.setRenderHint(QPainter::Antialiasing, false);
}

// the pad is vector-drawn with antialiasing, far too slow to redo on every key press: each look is drawn once and kept
void NgView::paintPortraitPad(QPainter &p)
{
    QStringList lit = iLit.toList(); lit.sort();
    QStringList down; foreach (int sc, iDown) down << QString::number(sc); down.sort();
    QString sig = QString("%1|%2|%3|%4|%5|%6|%7|%8|%9").arg(iSkin).arg((quintptr)iKeys).arg(iOverlay).arg(iMap).arg(iMapSel)
                  .arg(lit.join(",")).arg(down.join(",")).arg(iExitHeld * 2 + iToggleHeld).arg(iPad.m.count());
    QHash<QString, QImage>::const_iterator it = iPadCache.constFind(sig);
    if (it == iPadCache.constEnd()) {
        if (iPadCache.count() > 48) iPadCache.clear();
        QImage img(360, 216, QImage::Format_RGB16);
        QPainter q(&img); q.translate(0, -424); paintPortraitPadRaw(q); q.end();
        it = iPadCache.insert(sig, img);
    }
    p.fillRect(0, 0, 360, 424, Qt::black);
    p.drawImage(0, 424, it.value());
    QFont f = p.font(); f.setBold(true);
    const QColor acc(0x8a, 0x5c, 0xff);
    if (iClock.elapsed() < iVolShowUntil) {
        p.fillRect(110, 392, 140, 20, QColor(0, 0, 0, 200));
        f.setPixelSize(13); p.setFont(f); p.setPen(acc);
        p.drawText(QRect(110, 392, 140, 20), Qt::AlignCenter, gSysVol ? QString("volume %1%").arg(iVolume) : QString("phone is silent"));
    }
}

// landscape skins carry printed labels: mark the buttons the user has changed
void NgView::paintBadges(QPainter &p)
{
    QFont f = p.font(); f.setPixelSize(13); f.setBold(true); p.setFont(f);
    QVector<QPair<QString, QRect> > at;
    for (int i = 0; i < iNKeys; i++) if (!iKeys[i].action && !(iOverlay && !iKeys[i].stay)) at << qMakePair(QString(iKeys[i].id), keyRect(iKeys[i]));
    const int r = iDr - 16;
    const int off[5][2] = { { 0, -r }, { 0, r }, { -r, 0 }, { r, 0 }, { 0, 0 } };
    for (int d = 0; d < 5; d++) at << qMakePair(QString(KDirIds[d]), QRect(iDx + off[d][0] - 22, iDy + off[d][1] - 14, 44, 28));
    for (int i = 0; i < at.size(); i++) {
        const QString &id = at[i].first;
        if (iMap && iMapSel == id) { p.setPen(QPen(Qt::yellow, 3)); p.setBrush(Qt::NoBrush); p.drawRoundedRect(at[i].second, 8, 8); }
        if (!iPad.m.contains(id)) continue;
        QString t = padKeyName(iPad.scan(id, 0));
        int w = qMax(22, p.fontMetrics().width(t) + 8);
        QRect box(at[i].second.center().x() - w / 2, at[i].second.center().y() - 10, w, 20);
        p.fillRect(box, QColor(0x8a, 0x5c, 0xff)); p.setPen(Qt::white); p.drawText(box, Qt::AlignCenter, t);
    }
}

// map mode takes over the game picture (the game is paused behind it)
void NgView::paintMap(QPainter &p)
{
    const QRect r = picture();
    p.fillRect(r, QColor(12, 12, 16));
    QFont f = p.font(); f.setPixelSize(15); f.setBold(true); p.setFont(f);
    p.setPen(Qt::white);
    if (iMapSel.isEmpty()) {
        p.drawText(QRect(r.x(), r.y() + 20, r.width(), 24), Qt::AlignCenter, QString("MAP BUTTONS"));
        f.setBold(false); p.setFont(f);
        p.drawText(QRect(r.x() + 12, r.y() + 56, r.width() - 24, r.height() - 130), Qt::AlignHCenter | Qt::AlignTop | Qt::TextWordWrap,
                   QString("Tap a button on the pad, then choose the N-Gage key it sends (saved for this game).\n\nOr tap a button, then press a phone key: that key works as this button in every game."));
        for (int i = 0; i < 2; i++) {
            QRect b(r.x() + 8 + i * (r.width() / 2 - 4), r.bottom() - 55, r.width() / 2 - 12, 48);
            p.setPen(QColor(0x8a, 0x5c, 0xff)); p.setBrush(Qt::NoBrush); p.drawRect(b);
            p.setPen(Qt::white); p.drawText(b, Qt::AlignCenter, QString(i ? "Reset all" : "Done"));
        }
        return;
    }
    p.drawText(QRect(r.x(), r.y(), r.width(), 32), Qt::AlignCenter, QString("This button sends:"));
    const int cw = r.width() / 4, ch = (r.height() - 32) / 5;
    const int current = iPad.scan(iMapSel, mapDefault(iMapSel));
    for (int i = 0; i < 20; i++) {
        QRect c(r.x() + (i % 4) * cw + 2, r.y() + 32 + (i / 4) * ch + 2, cw - 4, ch - 4);
        p.setPen(QColor(90, 90, 100)); p.setBrush(padScan(KMapIds[i]) && padScan(KMapIds[i]) == current ? QColor(0x8a, 0x5c, 0xff) : QColor(40, 40, 48));
        p.drawRect(c);
        p.setPen(Qt::white); p.drawText(c, Qt::AlignCenter, QString(KMapNames[i]));
    }
}

// 12.12 "Report a bug": big text to photograph - phone model, firmware, GAGE version, last game and its code. Optional log file, nothing is sent.
static QString swInfo(int line)
{
    QFile f("Z:/resource/versions/sw.txt"); if (!f.open(QIODevice::ReadOnly)) return QString("?");
    QByteArray b = f.readAll(); QString t = (b.size() > 1 && (uchar)b[0] == 0xff) ? QString::fromUtf16((const ushort *)(b.constData() + 2), (b.size() - 2) / 2) : QString::fromLatin1(b);
    QStringList l = t.split(QRegExp("[\\r\\n]+|\\\\n"), QString::SkipEmptyParts); return l.value(line, "?").trimmed();
}
static QString gReportSaved;
QImage NgView::reportPic()
{
    static QImage pic; static QString sig; const QString s2 = gLastGame + gLastCode + gReportSaved + QString("|%1|%2|%3|").arg(gSysVol).arg(iVolume).arg(silentProfile()) + nghostAudioStatus();
    if (!pic.isNull() && s2 == sig) return pic;
    sig = s2; pic = QImage(640, 360, QImage::Format_RGB16);
    QPainter q(&pic); q.drawImage(0, 0, iA["bg_texture"]); q.drawImage(0, 0, iA[!iSeenTouch ? "header_keys" : "header_touch"]);
    gJ20.shadowed(q, 168, 12 - 4, "REPORT A BUG", 0xff3a3f47, 0xffffffff, 1);
    const QString rows[7][2] = { { "Phone", swInfo(2) }, { "Firmware", swInfo(0) }, { "GAGE", QString(GAGE_VER) },
        { "Game", gLastGame.isEmpty() ? QString("-") : gLastGame }, { "Code", gLastCode.isEmpty() ? QString("-") : gLastCode },
        { "Volume", QString("ours %1%, phone %2").arg(iVolume).arg(silentProfile() ? QString("SILENT PROFILE") : QString("%1%").arg(gSysVol)) },
        { "Sound", gLastGame.isEmpty() ? QString("play a game first") : QString::fromLatin1(nghostAudioStatus()) } };
    for (int i = 0; i < 7; i++) {
        const int y = 46 + i * 33;
        gJ20.draw(q, 40, y + 8, rows[i][0], 0xff8c939e);
        QString v = rows[i][1]; while (gJ24.width(v) > 420 && v.size() > 2) v = v.left(v.size() - 2) + QChar(0x2026);
        gJ24.shadowed(q, 180, y + 4, v, 0xffffffff, 0xff000000, 2);
    }
    gS8.draw(q, 40, 286, "TAKE A PHOTO OF THIS SCREEN. NOTHING IS SENT FROM THE PHONE.", KStCol[1], 1);
    gJ20.draw(q, 40, 318, gReportSaved.isEmpty() ? QString("Save log to file") : gReportSaved, 0xffdce0e6);
    gJ20.draw(q, 600 - gJ20.width("Credits"), 318, "Credits", 0xffc9ced6);
    q.end(); return pic;
}
void NgView::saveReport()
{
    QFile o(QDir::cleanPath(gGamesDir() + "/../report.txt")); if (!o.open(QIODevice::WriteOnly | QIODevice::Text)) { gReportSaved = "Could not save"; return; }
    QTextStream t(&o);
    t << "GAGE " << GAGE_VER << "\nPhone " << swInfo(2) << "\nFirmware " << swInfo(0) << "\nGame " << gLastGame << "\nCode " << gLastCode << "\nVolume ours " << iVolume << "%, phone " << gSysVol << "%" << (silentProfile() ? ", SILENT PROFILE" : "") << "\nSound " << nghostAudioStatus() << "\n\n";
    QFile l(S("/logs/ngage.log"));
    if (l.open(QIODevice::ReadOnly)) { if (l.size() > 60000) l.seek(l.size() - 60000); t << QString::fromUtf8(l.readAll()); }
    o.close(); gReportSaved = "Saved: " + gGamesDirShown().replace("\\games", "\\report.txt"); LOG("ui: report saved");
}
QImage NgView::creditsPic()
{
    static QImage pic;
    if (!pic.isNull()) return pic;
    pic = QImage(640, 360, QImage::Format_RGB16); pic.fill(0);
    QPainter q(&pic); QFont f = q.font(); f.setBold(true);
    f.setPixelSize(30); q.setFont(f); q.setPen(Qt::white);
    q.drawText(QRect(0, 22, 640, 40), Qt::AlignCenter, QString::fromUtf8("GΔGE"));
    static const char *const lines[][2] = {
        { "made by", "Δ TEAM" }, { "app", "Otto" }, { "BrickAttack", "LΔwrence & JΔVΔ MΔSTER" }, { "skins and menu", "LΔwrence" },
        { "fonts", "Jersey 10, Silkscreen (SIL Open Font License)" }, { "thanks", "the Symbian World community" }, { 0, 0 } };
    int y = 84;
    for (int i = 0; lines[i][0]; i++, y += 36) {
        f.setPixelSize(14); f.setBold(false); q.setFont(f); q.setPen(QColor(150, 150, 160));
        q.drawText(QRect(0, y, 300, 30), Qt::AlignVCenter | Qt::AlignRight, QString::fromUtf8(lines[i][0]));
        f.setPixelSize(19); f.setBold(true); q.setFont(f); q.setPen(Qt::white);
        q.drawText(QRect(320, y, 310, 30), Qt::AlignVCenter | Qt::AlignLeft, QString::fromUtf8(lines[i][1]));
    }
    f.setPixelSize(12); f.setBold(false); q.setFont(f); q.setPen(QColor(110, 110, 120));
    q.drawText(QRect(0, 320, 640, 24), Qt::AlignCenter, "A fan project, not affiliated with Nokia. Tap to go back.");
    q.end(); return pic;
}
// 09.12: settings in the main menu's look - same plate, header, panel, pixel fonts, LEDs; one short word per row.
// Rows: 10 x 29 px from y 54 (the 10th opens the credits); volume "-" at x 400..450, "+" at 550..600 (launcherTap).
void NgView::paintSettings3(QPainter &q)
{
    const int W = uiW(), R0 = W - 40, RH = iPortrait ? 40 : 29;
    const QImage &hd = iA[!iSeenTouch ? "header_keys" : "header_touch"];
    if (iPortrait) { q.drawImage(0, 0, iA["bg_texture"], 0, 0, 360, 360); q.drawImage(0, 360, iA["bg_texture"], 0, 0, 360, 280);
        q.drawImage(0, 0, hd, 0, 0, 190, 42); q.drawImage(176, 0, hd, 456, 0, 184, 42); }
    else { q.drawImage(0, 0, iA["bg_texture"]); q.drawImage(0, 0, hd); gJ20.shadowed(q, 168, 12 - 4, "SETTINGS", 0xff3a3f47, 0xffffffff, 1); }
    const QImage &pn = iA["list_panel"]; const int px0 = 16, pw = W - 32, sl = 30, ph = iPortrait ? 10 * RH + 8 : pn.height();
    q.drawImage(QRect(px0, 52, sl, ph), pn, QRect(0, 0, sl, pn.height()));
    q.drawImage(QRect(px0 + sl, 52, pw - 2 * sl, ph), pn, QRect(sl, 0, 200, pn.height()));
    q.drawImage(QRect(px0 + pw - sl, 52, sl, ph), pn.mirrored(true, false), QRect(pn.width() - sl, 0, sl, pn.height()));
    if (iPortrait) gJ24.shadowed(q, 180 - gJ24.width("SETTINGS") / 2, 52 + ph + 30, "SETTINGS", 0xff8c939e, 0xff000000, 1);
    static const char *const rot[3] = { "AUTO", "NORMAL", "FLIPPED" }, *const scl[3] = { "SHARP", "SMOOTH", "EXACT" }, *const lay[3] = { "AUTO", "PORTRAIT", "LANDSCAPE" };
    const char *names[10] = { "Volume", "Layout", "Screen", "Skin", "Buttons", "Picture", "Tick", "Vibration", "Sounds", "Report a bug" };
    const int tog[10] = { -1, -1, -1, -1, -1, -1, gTickOn, gGameVibraOn, gUiSndOn, -1 };
    QString vals[10] = { QString(), QString(lay[iLayoutMode % 3]), QString(rot[iRotMode % 3]), QString(KSkinNames[iSkin % 4]).toUpper(),
                         QString(iBareMode == 0 ? "AUTO" : "ALWAYS"), QString(scl[iScaleMode % 3]), QString(), QString(), QString(), QString(GAGE_VER) };
    const int ty = iPortrait ? 6 : 0;
    for (int i = 0; i < 10; i++) {
        const int y = 54 + i * RH + ty;
        gJ20.draw(q, 40, y, names[i], i == 9 ? 0xffc9ced6 : 0xffdce0e6);
        if (i == 0) {
            if (!gSysVol) { const char *w = iPortrait ? "SILENT" : "PHONE IS IN SILENT PROFILE"; gS8.draw(q, R0 - 192 - gS8.width(w, 1), y + 8, w, KStCol[1], 1); }
            gJ20.draw(q, R0 - 180, y, "-", 0xffffffff); gJ20.draw(q, R0 - 28, y, "+", 0xffffffff);
            for (int k = 0; k < 10; k++) q.fillRect(R0 - 148 + k * 10, y + 9, 8, 11, QColor(k < iVolume / 10 ? 0xff46e05a : 0xff3a3f47));
        } else if (tog[i] >= 0) {
            const char *const word = !tog[i] ? "OFF" : i != 6 ? "ON" : gTickStrong ? "STRONG" : "SOFT"; const int wx = qMax(70, gJ20.width(word) + 34);
            const bool blocked = ((i == 6 && gTickStrong) || i == 7) && tog[i] && (!phoneVibraOn() || gVibraLocked);
            if (blocked) { const char *w = gVibraLocked ? (iPortrait ? "BLOCKED BY PHONE" : "BLOCKED BY PHONE (CHARGER?)") : (iPortrait ? "OFF IN PROFILE" : "OFF IN PHONE PROFILE"); gS8.draw(q, R0 - wx - gS8.width(w, 1), y + 8, w, KStCol[1], 1); }
            drawLed(q, R0 - wx + 18, y + 8, tog[i] ? 2 : 0, false);
            gJ20.draw(q, R0 - gJ20.width(word), y, word, tog[i] ? KStCol[2] : KStCol[0]);
        } else {
            const QString v = vals[i]; gJ20.draw(q, R0 - gJ20.width(v), y, v, i == 9 ? KStCol[0] : KStCol[1]);
        }
        if (i < 9) q.drawImage(QRect(28, 54 + i * RH + RH - 1, W - 56, 1), iA["list_divider"]);
    }
}
QImage NgView::settingsPic()
{
    static QImage pic; static QString sig;
    const QString s2 = QString(gOldSet ? "o|" : "n|") + QString("%1|%2|%3|%4|%5|%6|%7%8%9|%10").arg(iVolume).arg(iRotMode).arg(iSkin).arg(iBareMode).arg(iScaleMode).arg(iStatus)
        .arg(gTickOn ? (gTickStrong ? 2 : 1) : 0).arg(gGameVibraOn).arg(gUiSndOn + (gSysVol ? 0 : 2)).arg((iVolShowUntil ? 1 : 0) + (gVibraLocked ? 2 : 0)) + QString("|%1|%2").arg(iPortrait).arg(iLayoutMode);
    if (pic.isNull() || s2 != sig) {
        QElapsedTimer t; t.start();
        sig = s2; pic = QImage(uiW(), uiH(), QImage::Format_RGB16);
        QPainter q(&pic); const int was = iScreen; iScreen = 1; paintLauncher(q); iScreen = was; q.end();
        LOG(QString("ui: settings picture drawn in %1 ms").arg(t.elapsed()));
    }
    return pic;
}
void NgView::paintUi()
{
    QPainter p(&iUi);
    if (iPortrait) { p.translate(0, 360); p.rotate(-90); }       // draw upright on a 360x640 canvas
    if (!iInGame && iScreen == 5) paintFiles(p);
    else if (!iInGame && iScreen == 6) paintAsk(p);
    else if (!iInGame && iScreen == 7) paintLocked(p);
    else if (!iInGame && iScreen == 8) paintProblem(p);
    else if (!iInGame && (iScreen == 3 || iScreen == 2) && iPortrait) {
        p.fillRect(0, 0, 360, 640, Qt::black); p.drawImage(QRect(0, 219, 360, 202), iScreen == 3 ? reportPic() : creditsPic());
    } else if (!iInGame && iScreen == 3) {
        p.drawImage(0, 0, reportPic());
    } else if (!iInGame && iScreen == 2) {
        p.drawImage(0, 0, creditsPic());
    } else if (!iInGame && iScreen == 1 && (!iPortrait || (iM3 && !gOldSet))) {
        // settings: drawn once into a picture per state (a fresh draw is ~210 ms of text), shown from the picture after that
        p.drawImage(0, 0, settingsPic());
    } else if (!iInGame) {
        paintLauncher(p);
    } else if (bare()) {
        p.fillRect(0, 0, 640, 360, Qt::black);
        if (iClock.elapsed() < iVolShowUntil) {
            QFont f = p.font(); f.setPixelSize(13); p.setFont(f); p.setPen(QColor(0x8a, 0x5c, 0xff));
            p.drawText(QRect(476, 330, 156, 24), Qt::AlignVCenter | Qt::AlignRight, gSysVol ? QString("volume %1%").arg(iVolume) : QString("phone is silent"));
        }
    } else if (iPortrait) {
        paintPortraitPad(p);
        if (iMap) paintMap(p);
    } else {
        const QImage &base = iOverlay ? iSkinOvl : iSkinIdle;
        const QImage &pressed = iOverlay ? iSkinOvlPressed : iSkinPressed;
        if (base.isNull()) p.fillRect(0, 0, 640, 360, QColor(40, 40, 44)); else p.drawImage(0, 0, base);
        if (!pressed.isNull()) {
            // pressed look: copy the key's rectangle from the "all pressed" picture
            bool up = shown("up"), down = shown("down"), left = shown("left"), right = shown("right"), ok = shown("ok");
            if (up || down || left || right || ok) {
                // the d-pad tilts towards the pressed side (or sinks on OK): one ready picture, drawn in the same frame as the touch
                int dx = (right ? 1 : 0) - (left ? 1 : 0), dy = (up ? 1 : 0) - (down ? 1 : 0), d = 8;
                if (!ok && (dx || dy)) { double deg = atan2((double)dy, (double)dx) * 180.0 / 3.14159265; if (deg < 0) deg += 360.0; d = ((int)((deg + 22.5) / 45.0)) & 7; }
                if (!iDpadImg[d].isNull()) p.drawImage(iDpadPos[d], iDpadImg[d]);
            }
            if (iOverlay) for (int i = 0; i < KKeysOverlayCount; i++) {
                const Key &k = iOvKeys[i];
                if (k.scan && iDown.contains(k.scan)) { QRect r(k.x, k.y, k.w, k.h); p.drawImage(r.topLeft(), pressed, r); }
            }
            for (int i = 0; i < iNKeys; i++) {
                const Key &k = iKeys[i];
                if (iOverlay && !k.stay) continue;
                bool lit = k.action == 1 ? iExitHeld : (k.action == 2 ? iToggleHeld : shown(k.id));
                if (!lit) continue;
                QRect r = keyRect(k);
                p.drawImage(r.topLeft(), pressed, r);
            }
        }
        p.fillRect(188, 24, 264, 312, Qt::black);
        if (!base.isNull()) {
            // the picture carries placeholder labels: replace them with the game's name and the real time
            p.fillRect(186, 338, 268, 19, QColor(base.pixel(262, 346)));
            p.fillRect(604, 3, 34, 16, QColor(base.pixel(560, 10)));
            QFont f = p.font(); f.setPixelSize(11); p.setFont(f);
            p.setPen(QColor(200, 200, 205));
            p.drawText(QRect(190, 338, 260, 19), Qt::AlignCenter, iTitle);
            p.setPen(QColor(base.pixel(560, 10)).lightness() > 128 ? QColor(40, 40, 44) : QColor(200, 200, 205));
            p.drawText(QRect(596, 3, 40, 16), Qt::AlignVCenter | Qt::AlignRight, QTime::currentTime().toString("hh:mm"));
            if (iClock.elapsed() < iVolShowUntil) {
                p.setPen(QColor(0x8a, 0x5c, 0xff));
                p.drawText(QRect(190, 338, 260, 19), Qt::AlignVCenter | Qt::AlignRight, gSysVol ? QString("volume %1%").arg(iVolume) : QString("phone is silent"));
            }
        }
        paintBadges(p);
        for (int i = 0; i < iNKeys; i++) {
            if (iKeys[i].action != 1) continue;
            const QRect r = keyRect(iKeys[i]);
            QRect tag(r.left() + 1, r.center().y() - 13, r.width() - 2, 26);      // no wider than the key: neighbours and the game screen stay clear
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setPen(QPen(Qt::white, 1)); p.setBrush(QColor(iExitHeld ? 0x8a : 0xc4, iExitHeld ? 0x5c : 0x1e, iExitHeld ? 0xff : 0x1e));
            p.drawRoundedRect(tag, 6, 6);
            QFont f = p.font(); f.setPixelSize(13); f.setBold(true); p.setFont(f); p.setPen(Qt::white);
            p.drawText(tag, Qt::AlignCenter, QString::fromUtf8("\xC3\x97 EXIT"));
            p.setRenderHint(QPainter::Antialiasing, false);
        }
        if (iMap) paintMap(p);
    }
    p.end();
}

void NgView::initializeGL()
{
    iProg = 0; iUiTex = 0; iGameTex = 0; iUiTexB = 0; gUiPrev = QImage();
    GLuint vs = glCreateShader(GL_VERTEX_SHADER), fs = glCreateShader(GL_FRAGMENT_SHADER);
    glShaderSource(vs, 1, &KVs, NULL); glCompileShader(vs);
    glShaderSource(fs, 1, &KFs, NULL); glCompileShader(fs);
    iProg = glCreateProgram();
    glAttachShader(iProg, vs); glAttachShader(iProg, fs);
    glBindAttribLocation(iProg, 0, "aPos"); glBindAttribLocation(iProg, 1, "aTex");
    glLinkProgram(iProg);
    GLint ok = 0; glGetProgramiv(iProg, GL_LINK_STATUS, &ok);
    iLocTex = glGetUniformLocation(iProg, "uTex");
    GLuint t[3]; glGenTextures(3, t); iUiTex = t[0]; iGameTex = t[1]; iUiTexB = t[2];
    void *zero = calloc(1024 * 512, 2);
    for (int u = 0; u < 2; u++) {
    glBindTexture(GL_TEXTURE_2D, u ? iUiTexB : iUiTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 1024, 512, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, zero);
    }
    glBindTexture(GL_TEXTURE_2D, iGameTex);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_LINEAR); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_LINEAR);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 256, 256, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, zero);
    free(zero);
    GLenum err = glGetError();
    iGlReady = ok && iUiTex && iGameTex && err == GL_NO_ERROR;
    iUiDirty = true;
    const char *ren = (const char *)glGetString(GL_RENDERER);
    LOG(QString("gl: init %1 (link %2, glGetError 0x%3, renderer '%4', widget %5x%6)").arg(iGlReady ? "OK" : "FAILED").arg(ok).arg((unsigned)err, 0, 16)
        .arg(ren ? ren : "?").arg(width()).arg(height()));
}

void NgView::uploadUi()
{
    QElapsedTimer pt; pt.start();
    paintUi();
    const qint64 pms = pt.elapsed();
    // a fresh texture object for every UI picture: changing a texture the GPU has drawn from stalled 90-120 ms on the 808 (whatever the
    // size of the change), while filling a new one takes ~5-12 ms. The old one is deleted.
    int sent = 40;
    { GLuint t = 0; glGenTextures(1, &t);
      glBindTexture(GL_TEXTURE_2D, t);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
      glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
      glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
      glTexImage2D(GL_TEXTURE_2D, 0, GL_RGB, 640, 360, 0, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, iUi.constBits());
      static int lastScreen = -1; static bool lastInGame = false;
      const bool screenChanged = !iInGame && !lastInGame && lastScreen >= 0 && iScreen != lastScreen;
      lastScreen = iScreen; lastInGame = iInGame;
      if (gOldTex) { GLuint o = gOldTex; glDeleteTextures(1, &o); gOldTex = 0; gTransT0 = 0; }
      if (screenChanged && iUiTex) { gOldTex = iUiTex; gTransT0 = iClock.elapsed(); gTransDir = iScreen > 0 ? 1 : -1; }
      else if (iUiTex) { GLuint o = iUiTex; glDeleteTextures(1, &o); }
      iUiTex = t; }
    glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
    if (pt.elapsed() > (iInGame ? 8 : 30)) LOG(QString("ui: paint %1 ms, upload %2 ms (%3 of 40 tiles)").arg(pms).arg(pt.elapsed() - pms).arg(sent));
    iUiDirty = false;
}

// x,y,w,h in 640x360 UI pixels
void NgView::drawQuad(float x, float y, float w, float h, float u1, float v1, bool turned)
{
    GLfloat x0 = 2.0f * x / 640.0f - 1.0f, x1 = 2.0f * (x + w) / 640.0f - 1.0f;
    GLfloat y0 = 1.0f - 2.0f * y / 360.0f, y1 = 1.0f - 2.0f * (y + h) / 360.0f;
    if (iRot180) { x0 = -x0; x1 = -x1; y0 = -y0; y1 = -y1; }
    GLfloat pos[8] = { x0, y0, x1, y0, x0, y1, x1, y1 };
    GLfloat tex[8] = { 0.0f, 0.0f, u1, 0.0f, 0.0f, v1, u1, v1 };
    GLfloat texT[8] = { u1, 0.0f, u1, v1, 0.0f, 0.0f, 0.0f, v1 };     // picture's top towards the window's left edge
    if (turned) memcpy(tex, texT, sizeof(tex));
    glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 0, pos);
    glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 0, tex);
    glEnableVertexAttribArray(0); glEnableVertexAttribArray(1);
    glDrawArrays(GL_TRIANGLE_STRIP, 0, 4);
}

void NgView::paintEvent(QPaintEvent *)
{
    if (!isValid()) return;
    const qint64 pt0 = iClock.elapsed();
    if (iUiDirty) pfUi++;
    if (!iGlReady) glInit();
    QPainter p(this);
    const qint64 pt1 = iClock.elapsed();
    p.beginNativePainting();
    glViewport(0, 0, width(), height());
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f); glClear(GL_COLOR_BUFFER_BIT);
    { QRect fr = fitRect(); glViewport(fr.x(), height() - fr.y() - fr.height(), fr.width(), fr.height()); }
    glDisable(GL_BLEND); glDisable(GL_SCISSOR_TEST); glDisable(GL_STENCIL_TEST); glDisable(GL_DEPTH_TEST); glDisable(GL_CULL_FACE);
    glBindBuffer(GL_ARRAY_BUFFER, 0);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClear(GL_COLOR_BUFFER_BIT);
    if (iGlReady) {
        if (iUiDirty) { QElapsedTimer ut; ut.start(); uploadUi(); if (ut.elapsed() > 30) LOG(QString("ui: paint+upload took %1 ms").arg(ut.elapsed())); }
        glUseProgram(iProg);
        glActiveTexture(GL_TEXTURE0);
        glUniform1i(iLocTex, 0);
        glBindTexture(GL_TEXTURE_2D, iUiTex);
        if (gOldTex && gTransT0) {
            const qint64 e = iClock.elapsed() - gTransT0;
            if (e >= 180) { GLuint o = gOldTex; glDeleteTextures(1, &o); gOldTex = 0; gTransT0 = 0; drawQuad(0, 0, 640, 360, 1.0f, 1.0f); }
            else {   // ease-out slide, whole pixels
                const float t = e / 180.0f, k = 1.0f - (1.0f - t) * (1.0f - t); const float off = (float)(int)(640.0f * k);
                glBindTexture(GL_TEXTURE_2D, gOldTex); drawQuad(-off * gTransDir, 0, 640, 360, 1.0f, 1.0f);
                glBindTexture(GL_TEXTURE_2D, iUiTex); drawQuad((640.0f - off) * gTransDir, 0, 640, 360, 1.0f, 1.0f);
            }
        } else drawQuad(0, 0, 640, 360, 1.0f, 1.0f);
        if (iInGame && !iMap) {
            glBindTexture(GL_TEXTURE_2D, iGameTex);
            if (iPortrait) drawQuad(KPicP.y(), 360 - KPicP.x() - KPicP.width(), KPicP.height(), KPicP.width(), 176.0f / 256.0f, 208.0f / 256.0f, true);
            else if (bare()) {
                // no skin: the game fills the whole height of the real screen (not of the 16:9 canvas): on E6 640x480 about 405x480.
                // Scale: 0 sharp (nearest, any factor), 1 smooth (bilinear), 2 exact (whole-number factor, smaller but even pixels)
                const int W = width(), H = height();
                glViewport(0, 0, W, H);
                int gh = H; if (iScaleMode == 2 && H >= 208) gh = (H / 208) * 208;
                int gw = gh * 176 / 208; if (gw > W) { gw = W; gh = W * 208 / 176; }
                const GLint flt = iScaleMode == 1 ? GL_LINEAR : GL_NEAREST;
                glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, flt); glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, flt);
                drawQuad((W - gw) / 2 * 640.0f / W, (H - gh) / 2 * 360.0f / H, gw * 640.0f / W, gh * 360.0f / H, 176.0f / 256.0f, 208.0f / 256.0f);
                gameFilter();
            }
            else drawQuad(188, 24, 264, 312, 176.0f / 256.0f, 208.0f / 256.0f);
        }
        glDisableVertexAttribArray(0); glDisableVertexAttribArray(1);
        glUseProgram(0);
        glBindTexture(GL_TEXTURE_2D, 0);
    }
    if (iWantShot) {
        int w = width(), h = height();
        QImage raw(w, h, QImage::Format_ARGB32);
        glPixelStorei(GL_PACK_ALIGNMENT, 4);
        glReadPixels(0, 0, w, h, GL_RGBA, GL_UNSIGNED_BYTE, raw.bits());
        QImage out(w, h, QImage::Format_RGB32);
        for (int y = 0; y < h; y++) {
            const uchar *s = raw.scanLine(h - 1 - y); QRgb *d = (QRgb *)out.scanLine(y);
            for (int x = 0; x < w; x++, s += 4) d[x] = qRgb(s[0], s[1], s[2]);
        }
        bool ok = out.save(iShotPath, "PNG");
        LOG(QString("shot: %1 %2x%3 %4, glGetError 0x%5").arg(iShotPath).arg(w).arg(h).arg(ok ? "saved" : "FAILED").arg((unsigned)glGetError(), 0, 16));
        iWantShot = false;
    }
    const qint64 pt2 = iClock.elapsed();
    p.endNativePainting();
    p.end();
    { static qint64 lastSlow = 0; const qint64 pt3 = iClock.elapsed(); if (pt3 - pt0 > 150 && pt3 - lastSlow > 1000) { lastSlow = pt3; LOG(QString("paint slow: begin %1 ms, gl %2 ms, end/swap %3 ms").arg(pt1 - pt0).arg(pt2 - pt1).arg(pt3 - pt2)); } }
    { qint64 d = iClock.elapsed() - pt0; if (gTouchT) { qint64 l = iClock.elapsed() - gTouchT; gLatSum += l; gLatN++; if (l > gLatMax) gLatMax = l; gTouchT = 0; } pfPaints++; pfPaintSum += d; if (d > pfMaxPaint) pfMaxPaint = d; }
    if (++iPaints <= 2) LOG(QString("gl: paint %1 done, widget %2x%3").arg(iPaints).arg(width()).arg(height()));
}

QPointF NgView::mapPoint(const QPointF &p) const
{
    const QRect fr = fitRect();
    qreal x = (p.x() - fr.x()) * 640.0 / fr.width(), y = (p.y() - fr.y()) * 360.0 / fr.height();
    if (iPortrait) return QPointF(360.0 - y, x);
    if (iRot180) { x = 640.0 - x; y = 360.0 - y; }
    return QPointF(x, y);
}

void NgView::setKeys(const QList<int> &scans)
{
    foreach (int s, iDown) if (!scans.contains(s) && !iHw.contains(s)) nghostPushKey(s, 0);
    foreach (int s, scans) if (!iDown.contains(s) && !iHw.contains(s)) nghostPushKey(s, 1);
    if (iDown != scans) { iDown = scans; iUiDirty = true; }
}

// the cross under the finger (ngstick.h): true while the finger means OK, else iStickSec is the direction
bool NgView::stickTouch(const QPointF &p, double leash, double dead)
{
    NgStick t; t.on = iStick; t.ok = iStickOk; t.arm = iStickArm; t.rest = iStickRest; t.lx = iStickLand.x(); t.ly = iStickLand.y(); t.sec = iStickSec; t.ox = iStickO.x(); t.oy = iStickO.y();
    const bool ok = ngStickTouch(t, p.x(), p.y(), iDx, iDy, iDr, iDok, leash, dead) != 0;
    iStick = t.on; iStickOk = t.ok; iStickArm = t.arm; iStickRest = t.rest; iStickLand = QPointF(t.lx, t.ly); iStickSec = t.sec; iStickO = QPointF(t.ox, t.oy);
    return ok;
}
void NgView::touches(const QList<QPointF> &pts, bool released)
{
    if (pts.count() > gMaxFingers) gMaxFingers = pts.count();
    if (splashOn()) { if (!pts.isEmpty()) { iSplashF = -1; iSplashImg = QImage(); iUiDirty = true; iSwallow = true; } return; }
    if (iSwallow && !iInGame) { if (pts.isEmpty() || released) iSwallow = false; return; }
    if (!iInGame) {
        // launcher: drag scrolls with inertia, a tap (finger barely moved) acts on release
        if (pts.isEmpty()) { iPress = false; return; }
        QPointF p = mapPoint(pts.first());
        if (carousel() && iM3) {                     // menu v3: the list scrolls by dragging, everything else acts on release
            if (!released) {
                if (!iPress) { iPress = true; iDrag = false; iVel = 0; iPressX = (float)p.x(); iPressY = iLastY = (float)p.y(); iPressSlot = menu3Slot(p.x(), p.y()); iUiDirty = true; }
                else {
                    if (!iDrag && fabs(p.y() - iPressY) > 12 && (iPortrait ? iPressY >= KPLt : iPressX >= 240)) { iDrag = true; iPressSlot = 0; }
                    if (iDrag) { float d = iLastY - (float)p.y(); iScroll += d; iVel = d; if (iScroll < 0) { iScroll = 0; iVel = 0; } if (iScroll > menu3Max()) { iScroll = (float)menu3Max(); iVel = 0; } iUiDirty = true; }
                    iLastY = (float)p.y();
                }
            } else {
                if (iPress && !iDrag) menu3Tap(iPressX, iPressY);
                iPress = iDrag = false; iPressSlot = 0; iUiDirty = true;
            }
            return;
        }
        if (carousel()) {
            if (!released) {
                if (!iPress) {
                    iPress = true; iDrag = false; iPressX = iLastY = (float)p.x(); iPressY = (float)p.y();
                    iPressSlot = p.y() < 38 ? (p.x() >= 586 ? 5 : (p.x() >= 536 ? 4 : 0))
                               : (p.y() >= 262 && p.y() < 318 ? (p.x() >= 130 && p.x() < 302 ? 2 : (p.x() >= 338 && p.x() < 510 ? 3 : 0)) : 0);
                    iUiDirty = true;
                } else {
                    if (!iDrag && fabs(p.x() - iPressX) > 12 && iPressY >= 40 && iPressY < 262 && iGames.count() > 1) { iDrag = true; iPressSlot = 0; }
                    if (iDrag) { iCar -= ((float)p.x() - iLastY) / 120.0f; iUiDirty = true; }
                    iLastY = (float)p.x();
                }
            } else {
                const int n = iGames.count();
                if (iPress && iDrag && n) { int c = (int)floor(iCar + 0.5f); iCur = ((c % n) + n) % n; iCar += (float)(iCur - c); }
                else if (iPress) launcherTap(iPressX, iPressY);
                iPress = iDrag = false; iPressSlot = 0; iUiDirty = true;
            }
            return;
        }
        if (!released) {
            if (!iPress) {
                iPress = true; iDrag = false; iVel = 0; iPressX = (float)p.x(); iPressY = iLastY = (float)p.y();
                int row = (iScreen == 0 && p.y() >= 52) ? (int)((p.y() - 56 + iScroll) / 54) : -1;
                if (row >= iGames.count()) row = -1;
                iSel = row; iUiDirty = true;
            } else {
                if (!iDrag && fabs(p.y() - iPressY) > 12 && iScreen == 0) { iDrag = true; iSel = -1; iUiDirty = true; }
                if (iDrag) { float d = iLastY - (float)p.y(); iScroll += d; iVel = d; clampScroll(); iUiDirty = true; }
                iLastY = (float)p.y();
            }
        } else {
            if (iPress && !iDrag) launcherTap(iPressX, iPressY);
            iPress = false; iDrag = false; if (iSel >= 0) { iSel = -1; iUiDirty = true; }
        }
        return;
    }
    if (iSwallow) {                       // after entering or leaving map mode wait for all fingers to lift
        if (pts.isEmpty() || (released && pts.count() <= 1)) iSwallow = false;
        return;
    }
    if (iMap) { mapTouches(pts, released); return; }
    if (bare() && !pts.isEmpty() && !released) {    // a finger on a phone with keys: bring the skin back
        iHwSeen = false; iSwallow = true; iUiDirty = true; LOG("ui: touch - skin shown again"); return;
    }
    if (bare()) return;
    if (iSkin == 0 && !iPortrait && !released && pts.count() == 1 && !iStick) {
        const QPointF m = mapPoint(pts.first());
        if (m.x() < 90 && m.y() < 34) { iSwallow = true; setMap(true); return; }
    }
    QList<int> scans;
    QSet<QString> lit;
    bool onPicture = false;
    static bool lastToggle = false, lastExit = false;
    bool toggle = false, exitKey = false, stickUsed = false;
    // the pictured d-pad (landscape): the finger that steers is followed between events (there are no touch ids here)
    int stickI = -1;
    if (!floating() && iStick) {
        double best = 220.0 * 220.0;
        for (int i = 0; i < pts.count(); i++) { const QPointF d = mapPoint(pts[i]) - iStickLast; const double q = d.x() * d.x() + d.y() * d.y(); if (q < best) { best = q; stickI = i; } }
        if (stickI < 0) { iStick = false; iStickSec = -1; }
    }
    if (!released || pts.count() > 1) {
        for (int n = 0; n < pts.count(); n++) {
            const QPointF p = mapPoint(pts[n]);
            if (!floating()) {
                // floating stick under the drawn cross: a finger anywhere on the left half is the centre, the drag from it is the direction
                bool take = n == stickI;
                if (!take && !iStick) {
                    take = (p.x() - iDx) * (p.x() - iDx) + (p.y() - iDy) * (p.y() - iDy) <= (iDr + 8.0) * (iDr + 8.0);
                    if (!take && p.x() < 320) {                 // buttons of the left half keep priority outside the cross itself
                        take = true;
                        if (iOverlay) for (int i = 0; i < KKeysOverlayCount && take; i++) { const Key &k = iOvKeys[i]; if (QRect(k.x, k.y, k.w, k.h).contains(p.toPoint())) take = false; }
                        for (int i = 0; i < iNKeys && take; i++) {
                            const Key &k = iKeys[i];
                            if (iOverlay && !k.stay) continue;
                            const QRect r = keyRect(k); const int gx = r.width() / 8, gy = r.height() / 8;
                            if (r.adjusted(-gx, -gy, gx, gy).contains(p.toPoint())) take = false;
                        }
                    }
                }
                if (take) {
                    stickUsed = true; iStickLast = p;
                    if (stickTouch(p, 30, 10)) { lit << "ok"; continue; }
                    static const char *const m[8][2] = { { "right", 0 }, { "up", "right" }, { "up", 0 }, { "up", "left" }, { "left", 0 }, { "down", "left" }, { "down", 0 }, { "down", "right" } };
                    if (iStickSec >= 0) for (int k = 0; k < 2; k++) if (m[iStickSec][k]) lit << m[iStickSec][k];
                    continue;
                }
            }
            if (picture().contains(p.toPoint())) { onPicture = true; continue; }
            if (floating()) {
                // gamepad stick: anywhere in the lower left zone; the centre is where the finger first landed
                bool zone = iPortrait ? p.x() < (full() ? 147 : 164) && p.y() >= (full() ? 485 : 466) : p.x() < 186 && p.y() >= 140;
                if (zone) {
                    stickUsed = true;
                    if (stickTouch(p, 34, 14)) { lit << "ok"; continue; }
                    static const char *const m[8][2] = { { "right", 0 }, { "up", "right" }, { "up", 0 }, { "up", "left" }, { "left", 0 }, { "down", "left" }, { "down", 0 }, { "down", "right" } };
                    if (iStickSec >= 0) for (int k = 0; k < 2; k++) if (m[iStickSec][k]) lit << m[iStickSec][k];
                    continue;
                }
            }
            bool hit = false;
            if (iOverlay) for (int i = 0; i < KKeysOverlayCount && !hit; i++) {
                const Key &k = iOvKeys[i];
                if (p.x() >= k.x && p.x() < k.x + k.w && p.y() >= k.y && p.y() < k.y + k.h) { if (!scans.contains(k.scan)) scans << k.scan; hit = true; }
            }
            // keys: the touch zone is 25% bigger than the picture on every side; where zones overlap the nearest centre wins
            int best = -1; double bestD = 1e9;
            for (int i = 0; i < iNKeys && !hit; i++) {
                const Key &k = iKeys[i];
                if (iOverlay && !k.stay) continue;
                double d;
                if (k.shape) d = sqrt((p.x() - k.x) * (p.x() - k.x) + (p.y() - k.y) * (p.y() - k.y)) / (k.w * 1.25);
                else { const double cx = k.x + k.w / 2.0, cy = k.y + k.h / 2.0;
                    d = qMax(fabs(p.x() - cx) / (k.w * 0.75), fabs(p.y() - cy) / (k.h * 0.75)); }   // 0.75 = half size +25%
                if (d <= 1.0 && d < bestD) { bestD = d; best = i; }
            }
            if (best >= 0) { const Key &k = iKeys[best]; hit = true;
                if (k.action == 1) exitKey = true; else if (k.action == 2) toggle = true; else lit << k.id; }
        }
    }
    if (released && pts.count() <= 1) { scans.clear(); lit.clear(); onPicture = false; }
    if (!stickUsed || (released && pts.count() <= 1)) { iStick = false; iStickSec = -1; }
    // controls -> keys, through the user's map
    foreach (const QString &id, lit) { int s = iPad.scan(id, mapDefault(id)); if (s && !scans.contains(s)) scans << s; }
    const bool newPress = gTickOn && !(lit - iLit).isEmpty();
    if (lit != iLit) { const qint64 now = iClock.elapsed(); foreach (const QString &k, iLit - lit) iFade.insert(k, now + 70); foreach (const QString &k, lit) iFade.remove(k); iLit = lit; iUiDirty = true; if (!gTouchT) gTouchT = iClock.elapsed(); }
    // a finger resting on the picture opens the mapper (see timerEvent)
    if (onPicture && lit.isEmpty() && pts.count() == 1) { if (!iHoldSince) iHoldSince = iClock.elapsed(); }
    else iHoldSince = 0;
    setKeys(scans);                      // the game gets the keys first, the tick comes after
    if (newPress || (gTickOn && ((toggle && !lastToggle) || (exitKey && !lastExit)))) tick();
    if (toggle && !lastToggle) { iOverlay = !iOverlay; iUiDirty = true; }
    // the red key acts on release, so that its pressed look is visible and a slip of the finger can be dragged away
    if (!exitKey && lastExit && pts.isEmpty()) { LOG("ui: red key - leaving the game"); nghostRequestQuit(); }
    if (exitKey != iExitHeld || toggle != iToggleHeld) { iExitHeld = exitKey; iToggleHeld = toggle; iUiDirty = true; }
    lastToggle = toggle; lastExit = exitKey;
}

int NgView::mapDefault(const QString &button) const
{
    for (int i = 0; i < iNKeys; i++) if (button == iKeys[i].id) return iKeys[i].scan;
    return padScan(button);
}

void NgView::setMap(bool on)
{
    if (on == iMap) return;
    setKeys(QList<int>());
    iLit.clear(); iFade.clear(); iMap = on; iMapSel = QString(); iMapPress = false; iHoldSince = 0; iStick = false; iStickSec = -1;
    iOverlay = false; iExitHeld = iToggleHeld = false; iSwallow = true;
    nghostSetBackground(on);
    iUiDirty = true;
    LOG(QString("map: mode %1").arg(on ? "on" : "off"));
}

// which stick direction (or its centre) is at p
bool NgView::stickDir(const QPointF &p, QString &id) const
{
    double dx = p.x() - iDx, dy = iDy - p.y(), dist = sqrt(dx * dx + dy * dy);
    if (dist > iDhit) return false;
    if (dist <= iDok + 4) id = "ok";
    else if (fabs(dx) > fabs(dy)) id = dx > 0 ? "right" : "left";
    else id = dy > 0 ? "up" : "down";
    return true;
}

void NgView::mapTouches(const QList<QPointF> &pts, bool released)
{
    if (!pts.isEmpty() && !released) { iMapPoint = mapPoint(pts.first()); iMapPress = true; return; }
    if (iMapPress) { iMapPress = false; mapTap(iMapPoint); }
}

void NgView::mapTap(const QPointF &p)
{
    const QRect r = picture();
    if (r.contains(p.toPoint())) {
        if (iMapSel.isEmpty()) {
            if (p.y() >= r.bottom() - 60) {
                if (p.x() < r.center().x()) { setMap(false); iSwallow = false; }
                else { iPad.m.clear(); LOG(QString("map: reset, saved=%1").arg(iPad.save())); }
            }
        } else {
            int col = ((int)p.x() - r.x()) / (r.width() / 4), row = ((int)p.y() - r.y() - 32) / ((r.height() - 32) / 5);
            if (p.y() >= r.y() + 32 && col >= 0 && col < 4 && row >= 0 && row < 5) {
                const int i = row * 4 + col;
                const int scan = padScan(KMapIds[i]);
                if (scan) {
                    if (scan == mapDefault(iMapSel)) iPad.m.remove(iMapSel); else iPad.m.insert(iMapSel, KMapIds[i]);
                    LOG(QString("map: %1 -> %2, saved=%3").arg(iMapSel).arg(KMapIds[i]).arg(iPad.save()));
                }
                iMapSel = QString();
            }
        }
        iUiDirty = true;
        return;
    }
    for (int i = 0; i < iNKeys; i++) {
        const Key &k = iKeys[i];
        QRect box = k.shape ? QRect(k.x - k.w, k.y - k.w, 2 * k.w, 2 * k.w) : QRect(k.x, k.y, k.w, k.h);
        if (!box.contains(p.toPoint())) continue;
        if (k.action == 1) { setMap(false); iSwallow = false; }           // the red key leaves the mapper
        else if (!k.action) iMapSel = k.id;
        iUiDirty = true;
        return;
    }
    QString id;
    if (stickDir(p, id)) { iMapSel = id; iUiDirty = true; }
}

void NgView::launcherTap(float x, float y)
{
    if (iScreen == 5) { filesTap(x, y); return; }
    if (iScreen == 6) { askTap(x, y); return; }
    if (iScreen == 7 || iScreen == 8) { iScreen = 0; iMBgSig = QString(); iUiDirty = true; return; }
    if (carousel()) {
        const int n = iGames.count();
        if (y < 38) { if (x >= 586) { LOG("ui: exit button"); qApp->quit(); } else if (x >= 536) { iScreen = 1; iUiDirty = true; } return; }
        if (!n) return;
        if (y >= 262 && y < 318) {
            if (x >= 130 && x < 302) startGame(iCur);
            else if (x >= 338 && x < 510) { iWantMap = true; startGame(iCur); }
            return;
        }
        if (y >= 184 && y < 220) { if (x < 130) launcherKey(ScanLeft); else if (x >= 510) launcherKey(ScanRight); return; }
        if (y >= 40 && y < 180) {
            float d = (x - 320.0f) / 120.0f; int k = (int)floor(d + 0.5f);
            if (k == 0) { if (fabs(x - 320.0f) < 72) startGame(iCur); }
            else if (k >= -2 && k <= 2) { const int old = iCur; iCur = ((iCur + k) % n + n) % n; iCar += (float)(iCur - old - k); iUiDirty = true; }
        }
        return;
    }
    if (y < 48) {
        if (x >= uiW() - 110) { if (iScreen) { iScreen = 0; fx("back", ticks1(1), iClock.elapsed()); iUiDirty = true; } else { LOG("ui: exit button"); qApp->quit(); } }
        else if (x >= uiW() - 230 && iScreen == 0) { iScreen = 1; iUiDirty = true; }
        return;
    }
    if (iScreen == 0) {
        int row = (int)((y - 56 + iScroll) / 54);
        if (row >= 0 && row < iGames.count() && (y - 56 + iScroll) - row * 54 < 46) startGame(row);
        return;
    }
    if (iPortrait && (iScreen == 3 || iScreen == 2)) { x = x * 640.0f / 360.0f; y = (y - 219.0f) * 640.0f / 360.0f; }   // upright: the page is shown fitted across
    if (iScreen == 3) {         // report: "SAVE LOG" left, "CREDITS" right, elsewhere back
        if (y >= 312 && x < 320) { saveReport(); fx("select", ticks1(1), iClock.elapsed()); }
        else if (y >= 312) { iScreen = 2; fx("select", ticks1(1), iClock.elapsed()); }
        else { iScreen = 1; fx("back", ticks1(1), iClock.elapsed()); }
        iUiDirty = true; return;
    }
    if (iScreen == 2) { iScreen = 1; fx("back", ticks1(1), iClock.elapsed()); iUiDirty = true; return; }      // credits: any tap goes back
    const bool s3 = iM3 && !gOldSet; const int RH = iPortrait ? 40 : 29;   // menu-style settings: 10 rows from y 54 (29 px, 40 upright), the last one opens the report
    if (s3 ? (y >= 54 + 9 * RH) : (y >= 332)) { if (s3 && y >= 54 + 10 * RH) return; iScreen = s3 ? 3 : 2; fx("select", ticks1(1), iClock.elapsed()); iUiDirty = true; return; }
    int row = s3 ? (int)((y - 54) / RH) : (int)((y - 52) / 31);
    if (s3) { if (y < 54) return; } else if (y < 52 || (y - 52) - row * 31 >= 29) return;
    if (row > 0) fx("select", ticks1(1), iClock.elapsed());
    if (row == 0) { const int W = uiW(); if (x >= W - 240 && x < W - 190) setVolume(iVolume - 10, true); else if (x >= W - 90 && x < W - 40) setVolume(iVolume + 10, true); }
    else if (row == 1) {
        iLayoutMode = (iLayoutMode + 1) % 3;
        if (iLayoutMode == 1 && !iPortrait) setLayout(true); else if (iLayoutMode == 2 && iPortrait) setLayout(false);
        QFile lf(S("/layoutmode.txt")); if (lf.open(QIODevice::WriteOnly)) lf.write(QByteArray::number(iLayoutMode));
    }
    else if (row == 2) {
        iRotMode = (iRotMode + 1) % 3;
        iRotForced = iRotMode != 0; if (iRotForced) iRot180 = iRotMode == 2;
        QFile rf(S("/rotation.txt")); if (rf.open(QIODevice::WriteOnly)) rf.write(QByteArray::number(iRotMode));
    }
    else if (row == 3) {
        do iSkin = (iSkin + 1) % 4; while (iSkin && !QFile::exists(QString(A("/_skin/%1/default_idle.png")).arg(KSkinNames[iSkin])));
        loadSkin(0); loadOverlay();
        QFile sf(S("/skin.txt")); if (sf.open(QIODevice::WriteOnly)) sf.write(QByteArray::number(iSkin));
    }
    else if (row == 4) {          // buttons on screen: auto (hidden once the phone's own keys are used, a tap brings them back) / always
        iBareMode = (iBareMode + 1) % 2;
        QFile bf(S("/bare.txt")); if (bf.open(QIODevice::WriteOnly)) bf.write(QByteArray::number(iBareMode));
    }
    else if (row == 5) {          // how the game is scaled when the buttons are hidden
        iScaleMode = (iScaleMode + 1) % 3;
        QFile zf(S("/scale.txt")); if (zf.open(QIODevice::WriteOnly)) zf.write(QByteArray::number(iScaleMode));
    }
    else if (row == 6 || row == 7 || row == 8) {   // the tick on presses: off, soft, strong; the games' own vibration on/off; all off by default
        if (row == 6) { if (!gTickOn) { gTickOn = true; gTickStrong = false; } else if (!gTickStrong) gTickStrong = true; else { gTickOn = false; gTickStrong = false; } } else if (row == 7) { gGameVibraOn = !gGameVibraOn; if (!gGameVibraOn) gameVibraStop(); } else gUiSndOn = !gUiSndOn;
        if (row == 6 && gTickOn) tick();
        QFile vf(S("/vibra2.txt")); if (vf.open(QIODevice::WriteOnly)) vf.write(QByteArray::number((gTickOn ? 0 : 1) | (gGameVibraOn ? 0 : 2) | (gUiSndOn ? 0 : 4) | (gTickStrong ? 8 : 0)));
    }
    iUiDirty = true;
}

bool NgView::event(QEvent *e)
{
    switch (e->type()) {
    case QEvent::TouchBegin: case QEvent::TouchUpdate: case QEvent::TouchEnd: {
        QTouchEvent *t = static_cast<QTouchEvent *>(e);
        iSeenTouch = true;
        QList<QPointF> pts;
        if (iTouchLog < 80) {
            iTouchLog++;
            QString d;
            foreach (const QTouchEvent::TouchPoint &tp, t->touchPoints()) d += QString(" #%1(%2,%3 st%4)").arg(tp.id()).arg((int)tp.pos().x()).arg((int)tp.pos().y()).arg((int)tp.state());
            LOG(QString("touch: type %1,%2 points:%3").arg((int)e->type()).arg(t->touchPoints().count()).arg(d));
        }
        foreach (const QTouchEvent::TouchPoint &tp, t->touchPoints()) if (tp.state() != Qt::TouchPointReleased) pts << tp.pos();
        if (e->type() == QEvent::TouchEnd && !iInGame) { foreach (const QTouchEvent::TouchPoint &tp, t->touchPoints()) pts << tp.pos(); touches(pts, true); }
        else touches(pts, e->type() == QEvent::TouchEnd);
        e->accept();
        return true; }
    case QEvent::MouseButtonPress: case QEvent::MouseMove: case QEvent::MouseButtonRelease: {
        QMouseEvent *m = static_cast<QMouseEvent *>(e);
        if (iSeenTouch) { e->accept(); return true; }      // the same finger already arrived as a touch event
        if (iTouchLog < 80) { iTouchLog++; LOG(QString("touch: mouse event type %1 at %2,%3").arg((int)e->type()).arg(m->pos().x()).arg(m->pos().y())); }
        QList<QPointF> pts; pts << QPointF(m->pos());
        touches(pts, e->type() == QEvent::MouseButtonRelease);
        e->accept();
        return true; }
    case QEvent::WindowDeactivate: nghostHoldStop(); if (iInGame) { LOG("ui: lost the foreground"); gameVibraStop(); setKeys(QList<int>()); nghostSetBackground(true); } break;
    case QEvent::WindowActivate: nghostHoldStart(); if (iInGame) { LOG("ui: back in the foreground"); nghostSetBackground(false); } break;
    default: break;
    }
    return QGLWidget::event(e);
}

void NgView::startGame(int idx)
{
    if (gStartAt && iClock.elapsed() < gStartAt) return;   // already starting
    if (idx >= 0 && idx < iGames.count() && iGames[idx].status == QLatin1String("copy protected")) {   // say so instead of starting into a crash
        LOG(QString("ui: %1 is copy protected, not started").arg(iGames[idx].name));
        iWantMap = false; iCur = idx; iScreen = 7; iPress = false; iUiDirty = true; return;
    }
    // launch: a speeding-up trill with the play sound first; the game starts 160 ms later, because loading it stalls the timer that plays the trill
    if (gStartAt == 0 && idx >= 0 && idx < iGames.count() && !nghostRunning()) {
        QList<FxTick> l; FxTick a = { 0, 1 }, b = { 60, 1 }, c = { 100, 1 }, d = { 125, 2 }; l << a << b << c << d; fx("play", l, iClock.elapsed());
        gFxOnSound = false;   // the trill runs off the clock: the first sound positions come in late and in jumps
        gStartIdx = idx; gStartAt = iClock.elapsed() + 160; return;
    }
    gStartAt = 0;
    iHw.clear(); loadHwMap();
    if (idx < 0 || idx >= iGames.count() || nghostRunning()) return;
    const Game &g = iGames[idx];
    LOG(QString("ui: starting %1 (%2/%3)").arg(g.name).arg(g.dir).arg(g.app));
    iTitle = g.name;
    ng_speed_original = speedSmooth(g) ? 0 : 1;     // Original unless the user picked Smooth; the core ignores it for other games
    if (speedHasModes(g)) LOG(QString("ui: speed %1").arg(ng_speed_original ? "original" : "smooth"));
    memset(iFrame, 0, sizeof(iFrame));
    iSeq = nghostFrameSeq();
    iDown.clear(); iOverlay = false; iExitHeld = iToggleHeld = false;
    iMap = iSwallow = false; iHoldSince = 0; iLit.clear(); iFade.clear(); iMapSel = QString();
    iPad.load(padFile(g.dir));
    loadSkin(g.preset);
    gameFilter();
    LOG(QString("ui: key preset '%1' (%2 keys)").arg(KPresets[g.preset < KPresetCount ? g.preset : 0].name).arg(iNKeys));
    if (gSnd) gSnd->pause(true);
    gameVibraStop(); nghostAudioNewGame(); nghostSetVolume(qMin(100, iVolume * gSysVol / 50));
    if (!nghostStart(g.dir.toUtf8().constData(), g.app.toUtf8().constData(), A("/names.db").toUtf8().constData())) { iWantMap = false; iStatus = QString("game files missing"); iUiDirty = true; return; }
    iInGame = true; iUiDirty = true;
    iGameIdx = idx; iGameStart = iShotNext = iClock.elapsed(); iShotBest = QImage(); iShotScore = 0;
    if (iWantMap) { iWantMap = false; setMap(true); iSwallow = false; }     // KEYS in the menu: open the button map right away
}
static QString problemKey(QString s) { return s.remove(QRegExp(" \\([0-9][^)]*\\)")); }        // without the megabytes, they change
static QStringList shownProblems() { QFile f(S("/shown.txt")); return f.open(QIODevice::ReadOnly) ? QString::fromUtf8(f.readAll()).split(QChar(10), QString::SkipEmptyParts) : QStringList(); }
void NgView::showProblem()
{
    iProblem = iProblemNext; iProblemNext = QString(); iScreen = 8; iUiDirty = true; LOG("ui: import problem shown: " + iProblem);
    QStringList l = shownProblems(); const QString k = problemKey(iProblem); if (l.contains(k)) return;
    l << k; while (l.size() > 100) l.removeFirst();
    QFile f(S("/shown.txt")); if (f.open(QIODevice::WriteOnly)) f.write((l.join(QString(QChar(10))) + QChar(10)).toUtf8());
}
void NgView::importDone()
{
    ImportThread *t = iImport; iImport = 0;
    QStringList m; { QMutexLocker l(&t->mx); m = t->msgs; }
    const ngi_stats st = t->st; delete t;
    const bool asked = !iAddSource.isEmpty();
    { QFile f(S("/import.txt")); if (f.open(QIODevice::WriteOnly)) f.write((m.join(QString(QChar(10))) + QChar(10)).toUtf8()); }
    LOG(QString("import: added %1, already there %2, damaged %3, not N-Gage games %4, packages kept %5").arg(st.added).arg(st.known).arg(st.broken).arg(st.foreign).arg(st.packages));
    if (st.added) scanGames();
    if (!iAddSource.isEmpty()) {
        const bool offer = st.added && !st.broken && QFileInfo(iAddSource).isFile() && !iAddSource.endsWith(".app", Qt::CaseInsensitive);
        if (offer) iScreen = 6; else iAddSource = QString();
    }
    QString problem; foreach (const QString &s, m) if (!s.startsWith("added ")) { problem = s; break; }
    // 0.0.12: the reason on a screen of its own; at start only once for each file, after ADD GAME always
    const QStringList shown = shownProblems();
    foreach (const QString &s, m) {
        if (s.startsWith("added ") || s.contains("kept in the library") || (!asked && shown.contains(problemKey(s)))) continue;
        iProblemNext = s; break; }          // shown by the timer as soon as the list is on the screen
    bool packed = false; foreach (const QString &s, m) if (s.contains("unpack this archive")) packed = true;
    if (packed) iStatus = QString("unpack rar/7z on a pc");
    else if (st.added) iStatus = QString(st.added == 1 ? "1 new game added" : "%1 new games added").arg(st.added);
    else if (!problem.isEmpty()) iStatus = problem;
    else if (st.known) iStatus = QString("already in your games");
    else iStatus = QString();
    iMBgSig = QString(); iUiDirty = true;
}
void NgView::saveCover()
{
    if (iGameIdx < 0 || iGameIdx >= iGames.count() || iGames[iGameIdx].coverIsShot || iShotBest.isNull() || iShotScore < (iGames[iGameIdx].cover.isNull() ? 4 : 24)) return;   // no icon at all: any frame that is not blank beats nothing
    Game &g = iGames[iGameIdx];
    bool ok = iShotBest.save(g.dir + "/cover.png", "PNG");
    LOG(QString("cover: %1 - frame with %2 colours saved as cover.png (%3)").arg(g.name).arg(iShotScore).arg(ok ? "ok" : "FAILED"));
    if (ok) { g.cover = iShotBest; g.coverIsShot = true; iCart.remove(iGameIdx * 2); iCart.remove(iGameIdx * 2 + 1); }
    iShotBest = QImage();
}
void NgView::startGameDir(const QString &dir)
{
    for (int i = 0; i < iGames.count(); i++) if (iGames[i].dir.compare(dir, Qt::CaseInsensitive) == 0) { startGame(i); return; }
    LOG(QString("auto: no game in %1").arg(dir));
}
void NgView::gameEnded()
{
    LOG(QString("ui: game ended, core state %1, frames %2, unimplemented calls %3").arg((int)ng_state).arg((unsigned)ng_frames).arg(ng_unimpl_hits));
    gameVibraStop();
    LOG(QString("sound: %1; phone volume %2%, ours %3%%4").arg(nghostAudioStatus()).arg(gSysVol).arg(iVolume).arg(silentProfile() ? ", SILENT PROFILE" : ""));
    saveCover();
    if (gSnd) gSnd->pause(false);
    nghostFreeCode();
    iInGame = false; iDown.clear(); iLit.clear(); iFade.clear(); iMap = false; iHoldSince = 0; iWantMap = false;
    iStatus = QString();
    if (ng_state == 4) { iScreen = 7; iCur = qMax(0, iGameIdx); }   // the plain verdict; the code itself is only on "Report a bug"
    gLastGame = (iGameIdx >= 0 && iGameIdx < iGames.count()) ? iGames[iGameIdx].name : QString();
    gLastCode = QString("S%1-U%2").arg((int)ng_state).arg(ng_unimpl_hits);
    iUiDirty = true;
}

void NgView::timerEvent(QTimerEvent *)
{
    char path[400];
    if (nghostDecodePending(path, sizeof(path))) {
        QImage im(QString::fromUtf8(path));
        if (im.isNull()) nghostDecodeDone(-1, 0, 0, 0);
        else {
            im = im.convertToFormat(QImage::Format_ARGB32);
            int w = im.width(), h = im.height();
            unsigned *buf = (unsigned *)nghostAlloc(w * h * 4);
            if (!buf) nghostDecodeDone(-4, 0, 0, 0);
            else {
                for (int y = 0; y < h; y++) {
                    const QRgb *s = (const QRgb *)im.constScanLine(y);
                    for (int x = 0; x < w; x++) buf[y * w + x] = ((unsigned)qAlpha(s[x]) << 24) | ((unsigned)qBlue(s[x]) << 16) | ((unsigned)qGreen(s[x]) << 8) | (unsigned)qRed(s[x]);
                }
                nghostDecodeDone(0, w, h, buf);
            }
        }
    }
    nghostAudioPump();
    if (iImport && iImport->isFinished()) importDone();
    if (splashOn()) {   // splash: frames at fixed times, 2.5 s; a sound cue fits at f5_sharp (1000 ms) when one is added
        static const int t[10] = { 0, 200, 400, 600, 800, 1000, 1300, 1450, 1600, 1800 };
        static const char *const f[10] = { "f0_black", "f1_glow", "f2_mosaic8", "f3_mosaic4", "f4_mosaic2", "f5_sharp", "f6_glint30", "f7_glint55", "f8_glint80", "f9_hold" };
        if (!iSplashT0) {   // lo-fi PS1-style frames (160x90, 32 colours, dithered): all decoded up front, drawn 4x nearest; no file work during the show
            const qint64 l0 = iClock.elapsed(); iSplashLoOk = true; iSplashLast = 0; iSplashLate = 0;
            for (int i = 0; i < 10; i++) { iSplashLo[i].load(QString(A("/_skin/ui/splashlo_%1.png")).arg(f[i])); if (iSplashLo[i].isNull()) iSplashLoOk = false; else iSplashLo[i] = iSplashLo[i].convertToFormat(QImage::Format_RGB16); }
            char b[96]; sprintf(b, "splash: %s, preload %d ms", iSplashLoOk ? "lo-fi" : "full png", (int)(iClock.elapsed() - l0)); host_log(b);
            iSplashT0 = iClock.elapsed() + 1; }
        const qint64 e = iClock.elapsed() - iSplashT0;
        { static bool cried = false; if (!cried && e >= gCryStart) { cried = true; fx("cry", gCryTicks, iClock.elapsed()); } }
        { static bool menuWarm = false;   // the first menu paint builds its caches (~140 ms on the 808): do it during the held last frame, not after
          if (!menuWarm && e >= 1900 && carousel() && iM3) { menuWarm = true; const qint64 w0 = iClock.elapsed(); QImage tmp(uiW(), uiH(), QImage::Format_RGB16); { QPainter wp(&tmp); paintMenu3(wp); }
            char b[64]; sprintf(b, "splash: menu prewarm %d ms", (int)(iClock.elapsed() - w0)); host_log(b); } }
        if (e >= 2500 || iInGame) { iSplashF = -1; iSplashImg = QImage(); iUiDirty = true; }
        else { int k = 0; while (k < 9 && e >= t[k + 1]) k++;
            if (k != iSplashF || iSplashImg.isNull()) { const qint64 c0 = iClock.elapsed(); iSplashF = k;
                if (iSplashLoOk) iSplashImg = iSplashLo[k]; else iSplashImg.load(QString(A("/_skin/ui/splash_%1.png")).arg(f[k]));
                iUiDirty = true; const int late = (int)(e - t[k]); if (late > iSplashLate) iSplashLate = late;
                char b[120]; sprintf(b, "splash: frame %d at %d ms (late %d), load %d ms, gap %d ms", k, (int)e, late, (int)(iClock.elapsed() - c0), (int)(iSplashLast ? c0 - iSplashLast : 0)); host_log(b); iSplashLast = c0; } }
    }
    fxStep(iClock.elapsed()); gameVibraPump(iInGame && isActiveWindow());
    if (!iProblemNext.isEmpty() && !iInGame && iScreen == 0 && !gStartAt && !splashOn()) showProblem();
    { static bool warm = false; if (!warm && !iInGame && !splashOn() && iScreen == 0 && iClock.elapsed() > 4000) { warm = true; settingsPic(); } }
    if (gStartAt && iClock.elapsed() >= gStartAt) startGame(gStartIdx);
    { static qint64 lastSys = -10000; const qint64 nw = iClock.elapsed(); if (nw - lastSys > 2000) { lastSys = nw; const int sv = sysVolume();
        if (sv != gSysVol) { LOG(QString("audio: phone volume %1% (was %2%), ours %3% -> %4%").arg(sv).arg(gSysVol).arg(iVolume).arg(iVolume * sv / 100)); gSysVol = sv; setVolume(iVolume, false); } } }
    { int st = nghostVolumeSteps(); if (st) { setVolume(iVolume + 10 * st, true); iVolShowUntil = iClock.elapsed() + 1500; iUiDirty = true; LOG(QString("keys: volume key, volume now %1% (x phone %2% = %3%)").arg(iVolume).arg(gSysVol).arg(iVolume * gSysVol / 100)); } }
    if (iVolShowUntil && iClock.elapsed() >= iVolShowUntil) { iVolShowUntil = 0; iUiDirty = true; }
    if (iLayoutMode == 0) {   // AUTO: upright = portrait, on its side = landscape; flat or upside down keeps what is shown
        const int raw = nghostHoldRaw(); const int want = raw == 1 ? 1 : ((raw == 3 || raw == 4) ? 0 : -1);
        if (want >= 0 && (want == 1) != iPortrait && !iMap && !iPress) {
            if (!iTurnSince) iTurnSince = iClock.elapsed();
            else if (iClock.elapsed() - iTurnSince > 450) { iTurnSince = 0; LOG(QString("turn: raw %1 -> %2").arg(raw).arg(want ? "portrait" : "landscape")); setLayout(want == 1); }
        } else iTurnSince = 0;
    }
    if (!iRotForced && !iPortrait) { int raw = nghostHoldRaw(); if (raw == 3 || raw == 4) { bool r = (raw == 3); if (r != iRot180) { iRot180 = r; iUiDirty = true; LOG(QString("hold: raw %1 -> picture %2").arg(raw).arg(r ? "rotated 180" : "normal")); } } }
    { int m = QTime::currentTime().minute(); if (m != iMinute) { iMinute = m; iUiDirty = true; } }
    if (!iInGame && !iPress && (iVel > 0.5f || iVel < -0.5f)) { iScroll += iVel; iVel *= 0.93f; clampScroll(); iUiDirty = true; }
    if (iInGame && !iMap && iHoldSince && iClock.elapsed() - iHoldSince >= 900) setMap(true);
    if (!iInGame && carousel() && iM3 && !iPress && (iVel > 0.5f || iVel < -0.5f)) {
        iScroll += iVel; iVel *= 0.92f; if (iScroll < 0) { iScroll = 0; iVel = 0; } if (iScroll > menu3Max()) { iScroll = (float)menu3Max(); iVel = 0; } iUiDirty = true;
    }
    if (!iInGame && carousel() && !iM3 && !iDrag) {                       // cartridges glide to their place
        float d = (float)iCur - iCar;
        if (fabs(d) > 0.004f) { iCar += fabs(d) < 0.02f ? d : d * 0.28f; iUiDirty = true; }
    }
    {   // perf: every 5 s - game frames shown, UI redraws, paints, slowest paint, longest gap between timer ticks
        qint64 now = iClock.elapsed();
        if (pfLast && now - pfLast > pfMaxGap) pfMaxGap = now - pfLast;
        pfLast = now;
        if (!pfT0) pfT0 = now;
        if (now - pfT0 >= 5000) {
            if (pfPaints) LOG(QString("window %1, inactivity %2 s, display %3, backlight %4; ").arg(isActiveWindow() ? "active" : "NOT ACTIVE").arg(User::InactivityTime().Int()).arg(halState(HALData::EDisplayState)).arg(halState(HALData::EBacklightState))
                + QString("perf: %1 %2 game fps, %3 ui redraws/s, %4 paints/s, paint avg %5 ms max %6 ms, tick gap max %7 ms")
                .arg(iInGame ? "game" : "menu").arg(pfFrames * 1000.0 / (now - pfT0), 0, 'f', 1).arg(pfUi * 1000.0 / (now - pfT0), 0, 'f', 1)
                .arg(pfPaints * 1000.0 / (now - pfT0), 0, 'f', 1).arg(pfPaintSum / (double)pfPaints, 0, 'f', 1).arg(pfMaxPaint).arg(pfMaxGap)
                + (gLatN || gMaxFingers ? QString(", touch: fingers max %1, touch->picture avg %2 ms max %3 ms (%4)").arg(gMaxFingers).arg(gLatN ? gLatSum / gLatN : 0).arg(gLatMax).arg(gLatN) : QString()));
            gMaxFingers = 0; gLatSum = gLatMax = 0; gLatN = 0;
            pfT0 = now; pfFrames = pfUi = pfPaints = 0; pfMaxPaint = pfMaxGap = pfPaintSum = 0;
        }
    }
    bool dirty = iUiDirty;
    if (iInGame) {
        unsigned s = nghostFrameSeq();
        if (s != iSeq && iGlReady) {
            iSeq = s; pfFrames++;
            nghostCopyFrame(iFrame);
            {   // first run of a game without a picture: keep its most colourful frame between 4 and 30 s (title, menu) as cover.png
                const qint64 t = iClock.elapsed() - iGameStart;
                if (iGameIdx >= 0 && iGameIdx < iGames.count() && !iGames[iGameIdx].coverIsShot && t >= 4000 && iClock.elapsed() >= iShotNext) {
                    iShotNext = iClock.elapsed() + 700;
                    if (t <= 30000) {
                        QImage fr = QImage((const uchar *)iFrame, 176, 208, 176 * 2, QImage::Format_RGB16);
                        const int sc = colourCount(fr);
                        if (sc > iShotScore) { iShotScore = sc; iShotBest = fr.convertToFormat(QImage::Format_RGB32); }
                    } else saveCover();
                }
            }
            makeCurrent();
            glBindTexture(GL_TEXTURE_2D, iGameTex);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 2);
            glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, 176, 208, GL_RGB, GL_UNSIGNED_SHORT_5_6_5, iFrame);
            glPixelStorei(GL_UNPACK_ALIGNMENT, 4);
            dirty = true;
        }
        if (!iFade.isEmpty()) { const qint64 now = iClock.elapsed(); QMutableHashIterator<QString, qint64> it(iFade); while (it.hasNext()) { it.next(); if (it.value() <= now) { it.remove(); iUiDirty = true; } } }
        if (nghostPoll()) gameEnded(), dirty = true;
    }
    if (iFetching) return;
    // menu: draw every tick even with no change (a frame without upload costs ~1 ms). After an idle gap the 808's graphics stalled the
    // next frame ~90 ms (GPU/compositor waking up); a steady flow keeps it awake, so a key press shows on the next frame.
    if (!iInGame && !gStartAt && isActiveWindow()) dirty = true;
    if ((dirty && !gStartAt) || iWantShot) repaint();   // no menu redraw (100+ ms) while the launch trill plays
}

int main(int argc, char *argv[])
{
    nghostInit();
    nghostLog("==== N-Gage layer start, build " __DATE__ " " __TIME__ " ====");
    QApplication::setGraphicsSystem("openvg");
    QApplication a(argc, argv);
#ifdef Q_OS_SYMBIAN
    CAknAppUi *appUi = dynamic_cast<CAknAppUi *>(CEikonEnv::Static()->AppUi());
    TRAPD(err, if (appUi) appUi->SetOrientationL(CAknAppUi::EAppUiOrientationLandscape));
    LOG(QString("ui: landscape lock result %1, desktop %2x%3").arg(err).arg(QApplication::desktop()->width()).arg(QApplication::desktop()->height()));
#endif
    migrateSettings();
    NgView *v = new NgView();
    { QFile vf(S("/volume.txt")); int vol = 60; if (vf.open(QIODevice::ReadOnly)) { bool ok = false; int x = vf.readAll().trimmed().toInt(&ok); if (ok) vol = x; }
      v->setVolumePublic(vol); LOG(QString("audio: user volume %1%").arg(vol)); }
    v->showFullScreen();
    v->setFocus();
#ifdef Q_OS_SYMBIAN
    CEikonEnv::Static()->RootWin().CaptureKeyUpAndDowns(EStdKeyNo, 0, 0);
    CEikonEnv::Static()->RootWin().CaptureKey(EKeyNo, 0, 0);
#endif
    nghostVolumeKeysStart();
    nghostHoldStart();
    int r = a.exec();
    nghostStop();
    nghostLog("exit: clean");
    delete v;
    return r;
}
