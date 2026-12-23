// Portrait layout (360x640 canvas, the window stays landscape) and the user's button map.
#ifndef NGPAD_H
#define NGPAD_H
#include <QVector>
#include <QHash>
#include <QRect>
#include <QString>
#include <QFile>
#include <string.h>

static const QRect KPicL(188, 24, 264, 312);        // game picture, landscape (x1.5)
static const QRect KPicP(4, 6, 352, 416);           // game picture, portrait (x2, sharp)

static const char *const KDirIds[5] = { "up", "down", "left", "right", "ok" };

// keys offered by the mapper, 4 columns x 5 rows
static const char *const KMapIds[20] = { "1", "2", "3", "up", "4", "5", "6", "down", "7", "8", "9", "left", "*", "0", "#", "right", "softleft", "ok", "softright", "cancel" };
static const char *const KMapNames[20] = { "1", "2", "3", "UP", "4", "5", "6", "DOWN", "7", "8", "9", "LEFT", "*", "0", "#", "RIGHT", "SOFT L", "OK", "SOFT R", "Cancel" };

static int padScan(const QString &id)
{
    if (id == "up") return 0x10;
    if (id == "down") return 0x11;
    if (id == "left") return 0x0e;
    if (id == "right") return 0x0f;
    if (id == "ok") return 0xa7;
    if (id == "softleft") return 0xa4;
    if (id == "softright") return 0xa5;
    if (id == "*") return 0x85;
    if (id == "#") return 0x7f;
    if (id.size() == 1 && id[0].isDigit()) return id[0].unicode();
    return 0;
}

static QString padKeyName(int scan)
{
    for (int i = 0; i < 19; i++) if (padScan(KMapIds[i]) == scan) return QString(KMapNames[i]);
    return QString("?");
}

// button map of one game: lines "<button> <key>"; buttons that are not listed keep their preset key
struct PadMap {
    QString path;
    QHash<QString, QString> m;
    void load(const QString &file)
    {
        path = file; m.clear();
        QFile f(file);
        if (!f.open(QIODevice::ReadOnly)) return;
        foreach (const QByteArray &line, f.readAll().split('\n')) {
            QList<QByteArray> w = line.simplified().split(' ');
            if (w.size() == 2 && padScan(QString::fromLatin1(w[1]))) m.insert(QString::fromLatin1(w[0]), QString::fromLatin1(w[1]));
        }
    }
    bool save() const
    {
        QFile f(path);
        if (!f.open(QIODevice::WriteOnly)) return false;
        for (QHash<QString, QString>::const_iterator i = m.begin(); i != m.end(); ++i)
            f.write(i.key().toLatin1() + ' ' + i.value().toLatin1() + '\n');
        return true;
    }
    int scan(const QString &button, int def) const { return m.contains(button) ? padScan(m.value(button)) : def; }
};

static Key padKey(const Key &src, int shape, int x, int y, int w, int h)
{
    Key k = src;
    k.shape = shape; k.x = x; k.y = y; k.w = w; k.h = h;
    return k;
}

// place the keys of a landscape preset on the portrait pad
static QVector<Key> portraitKeys(const Key *keys, int n, bool full)
{
    QVector<Key> out;
    int extras = 0, extra = 0;
    for (int i = 0; i < n; i++) {
        const char *id = keys[i].id;
        if (!full && keys[i].shape && strcmp(id, "5") && strcmp(id, "7")) extras++;
    }
    for (int i = 0; i < n; i++) {
        const Key &k = keys[i];
        QString id(k.id);
        if (id == "softleft") out << padKey(k, 0, 6, 428, 92, 30);
        else if (id == "end") out << padKey(k, 0, 104, 428, 70, 30);
        else if (id == "123" || id == "call") out << padKey(k, 0, 186, 428, 70, 30);
        else if (id == "softright") out << padKey(k, 0, 262, 428, 92, 30);
        else if (id == "menu") out << padKey(k, 0, 4, 463, 44, 21);
        else if (id == "edit") out << padKey(k, 0, 51, 463, 44, 21);
        else if (id == "clear") out << padKey(k, 0, 98, 463, 44, 21);
        else if (full) {
            int at = id == "*" ? 9 : (id == "0" ? 10 : (id == "#" ? 11 : id.toInt() - 1));
            out << padKey(k, 0, 150 + (at % 3) * 68, 466 + (at / 3) * 43, 62, 38);
        }
        else if (id == "5") out << padKey(k, 1, 290, 520, 40, 0);
        else if (id == "7") out << padKey(k, 1, 206, 584, 36, 0);
        else {
            bool slotA = extras > 1 && extra == 0;
            extra++;
            out << (slotA ? padKey(k, 1, 206, 500, 30, 0) : padKey(k, 1, 298, 600, 34, 0));
        }
    }
    return out;
}

static QVector<Key> portraitOverlay(const Key *keys, int n)
{
    QVector<Key> out;
    for (int i = 0; i < n; i++) out << padKey(keys[i], 0, 150 + (i % 3) * 68, 466 + (i / 3) * 43, 62, 38);
    return out;
}
#endif
