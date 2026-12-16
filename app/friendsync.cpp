// zunesync — friend music sync (see friendsync.h and server/botched_relay.py).
// License: GPL-3.0-or-later
#include "friendsync.h"

#include "library.h"
#include "qrcode.h"

#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QImage>
#include <QJsonDocument>
#include <QJsonObject>
#include <QProcess>
#include <QLocale>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSettings>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

#include <algorithm>

namespace {

const int kChunk = 256 * 1024;               // relay allows 4 MB per message
const qint64 kMaxOutstanding = 2 * 1024 * 1024;
const int kSongsPerIndexMessage = 12000;     // keeps each message well under the relay's limit
const qint64 kMaxSong = 400LL * 1024 * 1024; // skip anything bigger (not really a song)

QString norm(const QString &s)
{
    static const QRegularExpression junk(QStringLiteral("[^\\p{L}\\p{N}]+"));
    return s.toLower().replace(junk, QStringLiteral(" ")).simplified();
}

// Same audiobook part = same author, book and part number.
QString bookPartKey(const QString &author, const QString &book, int part)
{
    return QStringLiteral("b:") + norm(author) + QChar(0x1F) + norm(book) + QChar(0x1F) + QString::number(part);
}

// Same song = same artist, album and title, whoever has it.
QString songKey(const QString &artist, const QString &album, const QString &title)
{
    const QByteArray id = (norm(artist) + QChar(0x1F) + norm(album) + QChar(0x1F) + norm(title)).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1).toHex().left(20));
}

QString cleanName(QString s)
{
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : s)
        if (bad.contains(c) || c.unicode() < 32)
            c = QLatin1Char('_');
    s = s.trimmed();
    while (s.endsWith(QLatin1Char('.')))
        s.chop(1);
    return s.isEmpty() ? QStringLiteral("Unknown") : s.left(120);
}

QString stateDir()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/friends");
    QDir().mkpath(dir);
    return dir;
}

QString sizeText(qint64 b)
{
    return QLocale().formattedDataSize(b, 1, QLocale::DataSizeTraditionalFormat);
}

} // namespace

FriendSync::FriendSync(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    QSettings s;
    m_enabled = s.value(QStringLiteral("friends/enabled"), false).toBool();
    m_server = s.value(QStringLiteral("friends/server")).toString();
    m_password = s.value(QStringLiteral("friends/password")).toString();
    m_group = s.value(QStringLiteral("friends/group")).toString();
    m_name = s.value(QStringLiteral("friends/name"), qEnvironmentVariable("USER")).toString();
    m_myId = s.value(QStringLiteral("friends/id")).toString();
    m_matrix = s.value(QStringLiteral("friends/matrix")).toString();
    if (m_myId.size() != 36) {
        m_myId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.setValue(QStringLiteral("friends/id"), m_myId);
    }
    loadState();

    m_reconnect.setSingleShot(true);
    connect(&m_reconnect, &QTimer::timeout, this, &FriendSync::connectNow);
    m_indexTimer.setSingleShot(true);
    m_indexTimer.setInterval(20000);          // library changes settle, then friends hear about them
    connect(&m_indexTimer, &QTimer::timeout, this, [this] {
        rebuildLocal();
        if (m_online) {
            sendIndex(QStringLiteral("*"));
            sendCatalog();
        }
        scheduleNext();
    });
    m_rescanTimer.setSingleShot(true);
    m_rescanTimer.setInterval(30000);         // new songs show up in the collection in batches
    connect(&m_rescanTimer, &QTimer::timeout, m_library, &Library::rescan);
    m_watchdog.setSingleShot(true);
    m_watchdog.setInterval(120000);           // a song that stops arriving
    connect(&m_watchdog, &QTimer::timeout, this, [this] { finishDownload(false, QStringLiteral("stopped arriving")); });
    m_pump.setInterval(50);
    connect(&m_pump, &QTimer::timeout, this, &FriendSync::pumpUpload);

    connect(m_library, &Library::scanningChanged, this, [this] {
        if (!m_library->scanning())
            m_indexTimer.start();
    });
    rebuildLocal();
    if (m_enabled)
        QTimer::singleShot(3000, this, &FriendSync::connectNow);
}

// ---- settings ----

void FriendSync::configure(bool enabled, const QString &server, const QString &password,
                           const QString &group, const QString &name, const QString &matrixId)
{
    QString mx = matrixId.trimmed();
    if (!mx.isEmpty() && !mx.startsWith(QLatin1Char('@')))
        mx.prepend(QLatin1Char('@'));
    m_matrix = mx;
    QSettings().setValue(QStringLiteral("friends/matrix"), m_matrix);
    m_enabled = enabled;
    m_server = server.trimmed();
    m_password = password;
    m_group = group.trimmed();
    m_name = name.trimmed().isEmpty() ? qEnvironmentVariable("USER") : name.trimmed();
    QSettings s;
    s.setValue(QStringLiteral("friends/enabled"), m_enabled);
    s.setValue(QStringLiteral("friends/server"), m_server);
    s.setValue(QStringLiteral("friends/password"), m_password);
    s.setValue(QStringLiteral("friends/group"), m_group);
    s.setValue(QStringLiteral("friends/name"), m_name);
    emit settingsChanged();
    dropConnection(QString());
    m_backoff = 5;
    if (m_enabled)
        connectNow();
    else
        setStatus(QStringLiteral("friend sync is off"));
}

QString FriendSync::newGroupCode() const
{
    static const char *letters = "abcdefghjkmnpqrstuvwxyz23456789";   // nothing that looks alike
    QString code = QStringLiteral("botched");
    for (int i = 0; i < 16; ++i) {
        if (i % 4 == 0)
            code += QLatin1Char('-');
        code += QLatin1Char(letters[QRandomGenerator::system()->bounded(31)]);
    }
    return code;
}

QStringList FriendSync::onlinePhones() const
{
    QStringList out;
    for (auto it = m_friends.cbegin(); it != m_friends.cend(); ++it)
        if (it->phone && it->online)
            out << it.key();
    return out;
}

QString FriendSync::pairingCode() const
{
    if (m_server.isEmpty() || m_group.size() < 8)
        return QString();
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("s"), m_server);
    q.addQueryItem(QStringLiteral("g"), m_group);
    if (!m_password.isEmpty())
        q.addQueryItem(QStringLiteral("p"), m_password);
    if (!m_name.isEmpty())
        q.addQueryItem(QStringLiteral("n"), m_name);
    q.addQueryItem(QStringLiteral("i"), m_myId);   // this computer: the phone syncs its podcasts with it
    const QString text = QStringLiteral("botched://pair?") + q.toString(QUrl::FullyEncoded);
    const auto modules = qr::encode(text.toStdString());
    if (modules.empty())
        return QString();
    const int n = int(modules.size()), quiet = 4, scale = 8, side = (n + quiet * 2) * scale;
    QImage img(side, side, QImage::Format_Grayscale8);
    img.fill(255);
    for (int y = 0; y < n; ++y)
        for (int x = 0; x < n; ++x)
            if (modules[y][x])
                for (int dy = 0; dy < scale; ++dy)
                    std::fill_n(img.scanLine((y + quiet) * scale + dy) + (x + quiet) * scale, scale, uchar(0));
    QByteArray png;
    QBuffer buf(&png);
    buf.open(QIODevice::WriteOnly);
    img.save(&buf, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(png.toBase64());
}

QString FriendSync::myPicture() const
{
    const QString p = stateDir() + QStringLiteral("/me.jpg");
    return QFileInfo::exists(p) ? QUrl::fromLocalFile(p).toString() : QString();
}

bool FriendSync::setMyPicture(const QUrl &file)
{
    QImage img(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (img.isNull())
        return false;
    const int side = qMin(img.width(), img.height());   // centre square
    img = img.copy((img.width() - side) / 2, (img.height() - side) / 2, side, side)
              .scaled(160, 160, Qt::IgnoreAspectRatio, Qt::SmoothTransformation)
              .convertToFormat(QImage::Format_RGB32);
    if (!img.save(stateDir() + QStringLiteral("/me.jpg"), "JPG", 85))
        return false;
    emit settingsChanged();
    if (m_online)
        sendProfile(QStringLiteral("*"));
    return true;
}

void FriendSync::clearMyPicture()
{
    QFile::remove(stateDir() + QStringLiteral("/me.jpg"));
    emit settingsChanged();
    if (m_online)
        sendProfile(QStringLiteral("*"));
}

void FriendSync::sendProfile(const QString &to)
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("profile"));
    o.insert(QStringLiteral("name"), m_name);
    o.insert(QStringLiteral("matrix"), m_matrix);
    QFile f(stateDir() + QStringLiteral("/me.jpg"));
    o.insert(QStringLiteral("pic"), f.open(QIODevice::ReadOnly) && f.size() < 200 * 1024
                                        ? QString::fromLatin1(f.readAll().toBase64()) : QString());
    sendJson(o, to);
}

void FriendSync::sendCatalog()
{
    // Album names only (no music), for "does anyone have this?" while people are offline.
    QHash<QString, QJsonArray> albums;
    QHash<QString, int> counts;
    for (const Track &t : m_library->tracks()) {
        const QString artist = t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
        if (t.album.isEmpty() || t.album.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) == 0)
            continue;
        const QString k = artist.toLower() + QChar(0x1F) + t.album.toLower();
        if (!albums.contains(k))
            albums.insert(k, QJsonArray{artist, t.album});
        ++counts[k];
    }
    QJsonArray list;
    for (auto it = albums.constBegin(); it != albums.constEnd(); ++it) {
        QJsonArray a = it.value();
        a.append(counts.value(it.key()));
        list.append(a);
    }
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("catalog"));
    o.insert(QStringLiteral("matrix"), m_matrix);
    o.insert(QStringLiteral("albums"), list);
    sendJson(o, QStringLiteral("relay"));
}

void FriendSync::addRequest(const QString &text)
{
    if (!m_online) {
        emit requestResult(QStringLiteral("Friend sync isn't connected, so requests can't reach the server."), false);
        return;
    }
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("add-request"));
    o.insert(QStringLiteral("text"), text.trimmed());
    sendJson(o, QStringLiteral("relay"));
}

void FriendSync::plusOne(int id, bool on)
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("plus-one"));
    o.insert(QStringLiteral("id"), id);
    o.insert(QStringLiteral("remove"), !on);
    sendJson(o, QStringLiteral("relay"));
}

void FriendSync::closeRequest(int id)
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("close-request"));
    o.insert(QStringLiteral("id"), id);
    sendJson(o, QStringLiteral("relay"));
}

void FriendSync::setStatus(const QString &s)
{
    if (s == m_status)
        return;
    m_status = s;
    emit stateChanged();
}

void FriendSync::bump()
{
    ++m_revision;
    emit friendsChanged();
}

// ---- connection ----

void FriendSync::connectNow()
{
    if (!m_enabled)
        return;
    if (m_server.isEmpty() || m_group.size() < 8) {
        setStatus(QStringLiteral("add the server address and a group code"));
        return;
    }
    dropConnection(QString());
    QString url = m_server;
    if (!url.contains(QStringLiteral("://")))
        url.prepend(QStringLiteral("wss://"));
    m_ws = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    QWebSocket *ws = m_ws;
    setStatus(QStringLiteral("connecting..."));
    connect(ws, &QWebSocket::connected, this, [this, ws] {
        if (ws != m_ws) return;
        QJsonObject hello;
        hello.insert(QStringLiteral("t"), QStringLiteral("hello"));
        hello.insert(QStringLiteral("group"), m_group);
        hello.insert(QStringLiteral("id"), m_myId);
        hello.insert(QStringLiteral("name"), m_name);
        hello.insert(QStringLiteral("password"), m_password);
        hello.insert(QStringLiteral("v"), 1);
        ws->sendTextMessage(QString::fromUtf8(QJsonDocument(hello).toJson(QJsonDocument::Compact)));
    });
    connect(ws, &QWebSocket::textMessageReceived, this, &FriendSync::onText);
    connect(ws, &QWebSocket::binaryMessageReceived, this, &FriendSync::onBinary);
    connect(ws, &QWebSocket::bytesWritten, this, [this](qint64 n) {
        m_outstanding = qMax<qint64>(0, m_outstanding - n);
    });
    connect(ws, &QWebSocket::disconnected, this, [this, ws] {
        if (ws != m_ws) return;
        dropConnection(QStringLiteral("lost the connection to the server"));
        if (m_enabled) {
            m_reconnect.start(m_backoff * 1000);
            m_backoff = qMin(m_backoff * 2, 300);
        }
    });
    ws->open(QUrl(url));
}

void FriendSync::dropConnection(const QString &why)
{
    if (m_dlFile.isOpen())
        finishDownload(false, QStringLiteral("connection closed"));
    if (m_upFile.isOpen())
        m_upFile.close();
    m_uploads.clear();
    m_pump.stop();
    m_outstanding = 0;
    if (m_ws) {
        QWebSocket *ws = m_ws;
        m_ws = nullptr;
        ws->disconnect(this);
        ws->abort();
        ws->deleteLater();
    }
    const bool was = m_online;
    m_online = false;
    for (Remote &r : m_friends)
        r.online = false;
    if (!why.isEmpty())
        setStatus(why);
    if (was)
        emit stateChanged();
    bump();
}

void FriendSync::sendJson(const QJsonObject &o, const QString &to)
{
    if (!m_ws)
        return;
    QJsonObject msg = o;
    msg.insert(QStringLiteral("to"), to);
    const QByteArray data = QJsonDocument(msg).toJson(QJsonDocument::Compact);
    m_outstanding += data.size();
    m_ws->sendTextMessage(QString::fromUtf8(data));
}

// ---- what we have ----

void FriendSync::rebuildLocal()
{
    m_localByKey.clear();
    m_localArt.clear();
    for (const Track &t : m_library->tracks())
        if (t.size > 0 && t.size < kMaxSong) {
            const QString k = songKey(t.artist, t.album, t.title);
            m_localByKey.insert(k, t.path);
            if (!t.art.isEmpty())
                m_localArt.insert(k, QUrl(t.art).toLocalFile());
        }
    // audiobook parts, so friends can ask for them
    for (const QVariant &bv : m_library->audiobooks()) {
        const QVariantMap b = bv.toMap();
        const QString art = b.value(QStringLiteral("art")).toString();
        const QString artFile = art.startsWith(QLatin1String("file:")) ? QUrl(art).toLocalFile() : QString();
        for (const QVariant &pv : m_library->bookParts(b.value(QStringLiteral("key")).toString())) {
            const QVariantMap p = pv.toMap();
            const QString k = bookPartKey(b.value(QStringLiteral("author")).toString(), b.value(QStringLiteral("title")).toString(),
                                          p.value(QStringLiteral("partNo")).toInt());
            m_localByKey.insert(k, p.value(QStringLiteral("path")).toString());
            if (!artFile.isEmpty())
                m_localArt.insert(k, artFile);
        }
    }
}

void FriendSync::sendBooks(const QString &to)
{
    QJsonArray all;
    for (const QVariant &bv : m_library->audiobooks()) {
        const QVariantMap b = bv.toMap();
        const QString author = b.value(QStringLiteral("author")).toString();
        const QString book = b.value(QStringLiteral("title")).toString();
        for (const QVariant &pv : m_library->bookParts(b.value(QStringLiteral("key")).toString())) {
            const QVariantMap p = pv.toMap();
            const QString path = p.value(QStringLiteral("path")).toString();
            const int part = p.value(QStringLiteral("partNo")).toInt();
            all.append(QJsonArray{bookPartKey(author, book, part), author, book, p.value(QStringLiteral("title")).toString(),
                                  part, p.value(QStringLiteral("ms")).toDouble(), double(QFileInfo(path).size()),
                                  QFileInfo(path).suffix().toLower()});
        }
    }
    const int parts = qMax(1, int((all.size() + kSongsPerIndexMessage - 1) / kSongsPerIndexMessage));
    for (int p = 0; p < parts; ++p) {
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("books"));
        o.insert(QStringLiteral("part"), p);
        o.insert(QStringLiteral("parts"), parts);
        QJsonArray chunk;
        for (int i = p * kSongsPerIndexMessage; i < qMin(int(all.size()), (p + 1) * kSongsPerIndexMessage); ++i)
            chunk.append(all.at(i));
        o.insert(QStringLiteral("books"), chunk);
        sendJson(o, to);
    }
}

void FriendSync::sendIndex(const QString &to)
{
    QJsonArray all;
    for (const Track &t : m_library->tracks()) {
        if (t.size <= 0 || t.size >= kMaxSong)
            continue;
        all.append(QJsonArray{songKey(t.artist, t.album, t.title), t.artist, t.albumArtist, t.album, t.title,
                              t.trackNo, t.year, t.genre, qint64(t.durationMs), t.size,
                              QFileInfo(t.path).suffix().toLower()});
    }
    const int parts = qMax(1, int((all.size() + kSongsPerIndexMessage - 1) / kSongsPerIndexMessage));
    for (int p = 0; p < parts; ++p) {
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("index"));
        o.insert(QStringLiteral("name"), m_name);
        o.insert(QStringLiteral("part"), p);
        o.insert(QStringLiteral("parts"), parts);
        QJsonArray chunk;
        for (int i = p * kSongsPerIndexMessage; i < qMin(int(all.size()), (p + 1) * kSongsPerIndexMessage); ++i)
            chunk.append(all.at(i));
        o.insert(QStringLiteral("songs"), chunk);
        sendJson(o, to);
    }
    sendBooks(to);
}

// ---- messages ----

QVariantMap FriendSync::songAt(const QString &path) const
{
    QVariantMap m;
    if (path.isEmpty())
        return m;
    for (const Track &t : m_library->tracks()) {
        if (t.path != path)
            continue;
        m.insert(QStringLiteral("key"), songKey(t.artist, t.album, t.title));
        m.insert(QStringLiteral("title"), t.title);
        m.insert(QStringLiteral("artist"), t.artist);
        m.insert(QStringLiteral("album"), t.album);
        m.insert(QStringLiteral("path"), t.path);
        break;
    }
    return m;
}

QStringList FriendSync::peersWithSong(const QString &key) const
{
    QStringList out;
    for (const Remote &r : m_friends)
        if (r.online && !r.phone && r.byKey.contains(key))
            out << r.id;
    return out;
}

bool FriendSync::canSend() const
{
    return m_ws && m_online && m_outstanding < kMaxOutstanding;
}

QString FriendSync::keyOf(const QString &artist, const QString &album, const QString &title)
{
    return songKey(artist, album, title);
}

void FriendSync::onText(const QString &text)
{
    const QJsonObject m = QJsonDocument::fromJson(text.toUtf8()).object();
    const QString t = m.value(QStringLiteral("t")).toString();
    const QString from = m.value(QStringLiteral("from")).toString();

    if (t.startsWith(QLatin1String("party-"))) {   // listen party: handled in listenparty.cpp
        emit partyMessage(m);
        return;
    }
    if (t.startsWith(QLatin1String("pod-"))) {     // your phone's podcasts: handled in phonepodcasts.cpp
        emit podMessage(m);
        return;
    }
    if (t.startsWith(QLatin1String("book-"))) {    // your phone's audiobooks: handled in phonebooks.cpp
        emit bookMessage(m);
        return;
    }
    if (t.startsWith(QLatin1String("watch-"))) {   // watch party: handled in watchparty.cpp
        emit watchMessage(m);
        return;
    }

    if (t == QLatin1String("error")) {
        setStatus(QStringLiteral("the server said: %1").arg(m.value(QStringLiteral("message")).toString()));
        if (m_enabled)
            m_reconnect.start(300000);
        return;
    }
    if (t == QLatin1String("check")) {
        // "Does anyone have this album?" Search the library as it is right now.
        auto compactText = [](const QString &x) {
            QString out;
            for (const QChar c : x.toLower())
                if (c.isLetterOrNumber()) out += c;
            return out;
        };
        auto close = [](const QString &a, const QString &b, int minLen) {
            return a == b || (b.size() >= minLen && (a.contains(b) || b.contains(a)));
        };
        const QString qArtist = compactText(m.value(QStringLiteral("artist")).toString());
        const QString qAlbum = compactText(m.value(QStringLiteral("album")).toString());
        const bool either = m.value(QStringLiteral("either")).toBool();
        // An artist request: anything by them counts ("The Beatles" = "Beatles").
        const bool byArtist = m.value(QStringLiteral("kind")).toString() == QLatin1String("artist");
        auto artistKey = [](QString c) { return c.startsWith(QLatin1String("the")) && c.size() > 5 ? c.mid(3) : c; };
        QHash<QString, QJsonArray> hits;
        QHash<QString, int> counts;
        for (const Track &tr : m_library->tracks()) {
            const QString artist = tr.albumArtist.isEmpty() ? tr.artist : tr.albumArtist;
            const QString a = compactText(artist), al = compactText(tr.album);
            if (al.isEmpty())
                continue;
            bool ok = byArtist ? (!qArtist.isEmpty() && artistKey(a) == artistKey(qArtist))
                               : close(al, qAlbum, 4) && (qArtist.isEmpty() || close(a, qArtist, 3));
            if (!ok && either && !byArtist)   // "X - Y" might be album - artist
                ok = close(al, qArtist, 4) && (qAlbum.isEmpty() || close(a, qAlbum, 3));
            if (!ok)
                continue;
            const QString k = artist.toLower() + QChar(0x1F) + tr.album.toLower();
            if (!hits.contains(k))
                hits.insert(k, QJsonArray{artist, tr.album});
            ++counts[k];
        }
        QJsonArray albums;
        for (auto it = hits.constBegin(); it != hits.constEnd() && albums.size() < 50; ++it) {
            QJsonArray e = it.value();
            e.append(counts.value(it.key()));
            albums.append(e);
        }
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("check-result"));
        o.insert(QStringLiteral("id"), m.value(QStringLiteral("id")));
        o.insert(QStringLiteral("albums"), albums);
        sendJson(o, QStringLiteral("relay"));
        if (!albums.isEmpty())
            sendCatalog();   // the server's copy of our album list was behind: refresh it
        return;
    }
    if (t == QLatin1String("requests")) {
        m_requests = m.value(QStringLiteral("items")).toArray().toVariantList();
        emit requestsChanged();
        return;
    }
    if (t == QLatin1String("request-result")) {
        const QString res = m.value(QStringLiteral("result")).toString();
        if (res == QLatin1String("collected") && m.value(QStringLiteral("kind")).toString() == QLatin1String("artist")) {
            QStringList lines;
            QString who;
            for (const QJsonValue &v : m.value(QStringLiteral("matches")).toArray()) {
                const QJsonObject x = v.toObject();
                if (who.isEmpty()) who = x.value(QStringLiteral("artist")).toString();
                QStringList owners;
                for (const QJsonValue &o : x.value(QStringLiteral("owners")).toArray()) owners << o.toString();
                lines << QStringLiteral("%1 (%2)").arg(x.value(QStringLiteral("album")).toString(),
                                                       owners.join(QStringLiteral(" and ")));
            }
            emit requestResult(QStringLiteral("Collected, by %1: ").arg(who) + lines.join(QStringLiteral("; ")), true);
        } else if (res == QLatin1String("collected")) {
            QStringList lines;
            for (const QJsonValue &v : m.value(QStringLiteral("matches")).toArray()) {
                const QJsonObject x = v.toObject();
                QStringList owners;
                for (const QJsonValue &o : x.value(QStringLiteral("owners")).toArray()) owners << o.toString();
                lines << QStringLiteral("%1 by %2, in %3's library").arg(x.value(QStringLiteral("album")).toString(),
                                                                         x.value(QStringLiteral("artist")).toString(),
                                                                         owners.join(QStringLiteral(" and ")));
            }
            emit requestResult(QStringLiteral("Collected: ") + lines.join(QStringLiteral("; ")), true);
        } else if (res == QLatin1String("already")) {
            const QJsonObject r = m.value(QStringLiteral("request")).toObject();
            emit requestResult(QStringLiteral("Already on the list as #%1 (asked by %2).%3")
                                   .arg(r.value(QStringLiteral("id")).toInt()).arg(r.value(QStringLiteral("by")).toString(),
                                        m.value(QStringLiteral("plussed")).toBool()
                                            ? QStringLiteral(" Added your +1.") : QString()), false);
        } else if (res == QLatin1String("requested")) {
            const QJsonObject r = m.value(QStringLiteral("request")).toObject();
            emit requestResult(QStringLiteral("Nobody has it yet. Added to the list as #%1.")
                                   .arg(r.value(QStringLiteral("id")).toInt()), false);
        } else {
            emit requestResult(QStringLiteral("Type the album, like: Back in Black by AC/DC"), false);
        }
        return;
    }
    if (t == QLatin1String("welcome")) {
        rebuildLocal();   // the library has loaded by now: know what we have before asking for anything
        m_online = true;
        m_backoff = 5;
        for (const QJsonValue &v : m.value(QStringLiteral("peers")).toArray()) {
            const QJsonObject p = v.toObject();
            Remote &r = m_friends[p.value(QStringLiteral("id")).toString()];
            r.id = p.value(QStringLiteral("id")).toString();
            r.name = p.value(QStringLiteral("name")).toString();
            r.online = true;
        }
        setStatus(QStringLiteral("connected"));
        emit stateChanged();
        saveState();
        bump();
        sendProfile(QStringLiteral("*"));
        sendIndex(QStringLiteral("*"));
        sendCatalog();
        return;
    }
    if (t == QLatin1String("join")) {
        Remote &r = m_friends[m.value(QStringLiteral("id")).toString()];
        r.id = m.value(QStringLiteral("id")).toString();
        r.name = m.value(QStringLiteral("name")).toString();
        r.online = true;
        saveState();
        bump();
        sendProfile(r.id);
        sendIndex(r.id);   // they get our list; theirs comes to us the same way
        return;
    }
    if (t == QLatin1String("leave")) {
        const QString id = m.value(QStringLiteral("id")).toString();
        emit peerLeft(id);
        if (m_friends.contains(id))
            m_friends[id].online = false;
        if (m_dlPeer == id)
            finishDownload(false, QStringLiteral("they went offline"));
        QQueue<Upload> keep;
        for (const Upload &u : std::as_const(m_uploads))
            if (u.peer != id) keep.enqueue(u);
        m_uploads = keep;
        if (m_up.peer == id && m_upFile.isOpen()) {
            m_upFile.close();
            startNextUpload();
        }
        bump();
        scheduleNext();
        return;
    }
    if (from.isEmpty() || !m_friends.contains(from))
        return;
    Remote &r = m_friends[from];

    if (t == QLatin1String("profile")) {
        if (!m.value(QStringLiteral("name")).toString().isEmpty())
            r.name = m.value(QStringLiteral("name")).toString().left(60);
        r.matrix = m.value(QStringLiteral("matrix")).toString().left(120);
        r.phone = m.value(QStringLiteral("device")).toString() == QLatin1String("phone");
        const QString picPath = stateDir() + QLatin1Char('/') + from + QStringLiteral("-pic.jpg");
        const QByteArray pic = QByteArray::fromBase64(m.value(QStringLiteral("pic")).toString().toLatin1());
        QImage img;
        if (!pic.isEmpty() && pic.size() < 200 * 1024 && img.loadFromData(pic))   // only real pictures are kept
            img.scaled(160, 160, Qt::KeepAspectRatio, Qt::SmoothTransformation).save(picPath, "JPG", 85);
        else
            QFile::remove(picPath);
        saveState();
        bump();
        return;
    }
    if (t == QLatin1String("index")) {
        if (m.value(QStringLiteral("part")).toInt() == 0) {
            r.songs.clear();
            r.byKey.clear();
        }
        if (!m.value(QStringLiteral("name")).toString().isEmpty())
            r.name = m.value(QStringLiteral("name")).toString();
        for (const QJsonValue &v : m.value(QStringLiteral("songs")).toArray()) {
            const QJsonArray a = v.toArray();
            Entry e;
            e.key = a.at(0).toString();
            e.artist = a.at(1).toString();
            e.albumArtist = a.at(2).toString();
            e.album = a.at(3).toString();
            e.title = a.at(4).toString();
            e.track = a.at(5).toInt();
            e.year = a.at(6).toInt();
            e.genre = a.at(7).toString();
            e.ms = qint64(a.at(8).toDouble());
            e.size = qint64(a.at(9).toDouble());
            e.ext = a.at(10).toString();
            if (e.key.isEmpty() || r.byKey.contains(e.key))
                continue;
            r.byKey.insert(e.key, int(r.songs.size()));
            r.songs.push_back(e);
        }
        if (m.value(QStringLiteral("part")).toInt() + 1 >= m.value(QStringLiteral("parts")).toInt(1)) {
            saveIndex(r);
            saveState();
            bump();
            scheduleNext();
        }
        return;
    }
    if (t == QLatin1String("books")) {
        if (m.value(QStringLiteral("part")).toInt() == 0)
            r.books.clear();
        for (const QJsonValue &v : m.value(QStringLiteral("books")).toArray()) {
            const QJsonArray a = v.toArray();
            Entry e;
            e.book = true;
            e.key = a.at(0).toString();
            e.artist = a.at(1).toString();
            e.album = a.at(2).toString();
            e.title = a.at(3).toString();
            e.track = a.at(4).toInt();
            e.ms = qint64(a.at(5).toDouble());
            e.size = qint64(a.at(6).toDouble());
            e.ext = a.at(7).toString();
            if (!e.key.isEmpty())
                r.books.push_back(e);
        }
        if (m.value(QStringLiteral("part")).toInt() + 1 >= m.value(QStringLiteral("parts")).toInt(1)) {
            saveIndex(r);
            bump();
            scheduleNext();
        }
        return;
    }
    if (t == QLatin1String("getcover")) {
        // The album's cover (folder image, or the one taken out of the song),
        // so it ends up next to the song on their side too.
        const QString key = m.value(QStringLiteral("k")).toString();
        QFile img(m_localArt.value(key));
        if (!img.fileName().isEmpty() && img.size() < 1500 * 1024 && img.open(QIODevice::ReadOnly)) {
            QByteArray bytes = img.readAll();
            if (m.value(QStringLiteral("small")).toBool()) {   // for their squirt tab: a small one
                QImage pic;
                if (pic.loadFromData(bytes)) {
                    QByteArray out;
                    QBuffer buf(&out);
                    buf.open(QIODevice::WriteOnly);
                    pic.scaled(300, 300, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                        .convertToFormat(QImage::Format_RGB32).save(&buf, "JPG", 85);
                    bytes = out;
                }
            }
            QJsonObject o;
            o.insert(QStringLiteral("t"), QStringLiteral("cover"));
            o.insert(QStringLiteral("k"), key);
            o.insert(QStringLiteral("img"), QString::fromLatin1(bytes.toBase64()));
            sendJson(o, from);
        }
        return;
    }
    if (t == QLatin1String("cover")) {
        const QString thumbFor = m_thumbPending.take(m.value(QStringLiteral("k")).toString());
        if (!thumbFor.isEmpty()) {   // a cover for the squirt tab
            QImage pic;
            if (pic.loadFromData(QByteArray::fromBase64(m.value(QStringLiteral("img")).toString().toLatin1()))) {
                const QString path = thumbPath(thumbFor);
                QDir().mkpath(QFileInfo(path).absolutePath());
                pic.scaled(300, 300, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                    .convertToFormat(QImage::Format_RGB32).save(path, "JPG", 88);
                ++m_coverRev;
                emit coversChanged();
            }
            pumpThumbs();
        }
        const QString folder = m_coverWanted.take(m.value(QStringLiteral("k")).toString());
        QImage img;
        if (!folder.isEmpty() && !QFileInfo::exists(folder + QStringLiteral("/cover.jpg"))
            && img.loadFromData(QByteArray::fromBase64(m.value(QStringLiteral("img")).toString().toLatin1()))) {
            img.convertToFormat(QImage::Format_RGB32).save(folder + QStringLiteral("/cover.jpg"), "JPG", 92);
            m_rescanTimer.start();
        }
        return;
    }
    if (t == QLatin1String("want")) {
        const QString key = m.value(QStringLiteral("k")).toString();
        QString path = m_localByKey.value(key);
        if (path.isEmpty() && m_extraFiles)
            path = m_extraFiles(from, key);
        if (path.isEmpty() || !QFileInfo::exists(path)) {
            QJsonObject no;
            no.insert(QStringLiteral("t"), QStringLiteral("nope"));
            no.insert(QStringLiteral("k"), key);
            sendJson(no, from);
            return;
        }
        if (r.phone) {
            sendToPhone(from, key, path);
            return;
        }
        m_uploads.enqueue({from, key, path});
        if (!m_upFile.isOpen())
            startNextUpload();
        return;
    }
    if (t == QLatin1String("cancel")) {
        // The phone app skipped a song it was streaming: stop sending it.
        const QString key = m.value(QStringLiteral("k")).toString();
        QQueue<Upload> keep;
        for (const Upload &u : std::as_const(m_uploads))
            if (u.peer != from || u.key != key) keep.enqueue(u);
        m_uploads = keep;
        if (m_upFile.isOpen() && m_up.peer == from && m_up.key == key) {
            m_upFile.close();
            startNextUpload();
        }
        return;
    }
    if (from != m_dlPeer)
        return;
    if (t == QLatin1String("file") && m.value(QStringLiteral("k")).toString() == m_dlKey) {
        m_dlSize = qint64(m.value(QStringLiteral("size")).toDouble());
        if (m_library->freeSpace(QFileInfo(m_dlFinal).absolutePath()) < m_dlSize + 1024LL * 1024 * 1024) {
            finishDownload(false, QStringLiteral("not enough disk space"));
            m_enabled = false;   // stop until the user turns it back on
            setStatus(m_dlEntry.book ? QStringLiteral("paused: less than 1 GB free in your audiobook folder")
                                     : QStringLiteral("paused: less than 1 GB free in your music folder"));
            return;
        }
        QDir().mkpath(QFileInfo(m_dlFinal).absolutePath());
        m_dlFile.setFileName(m_dlFinal + QStringLiteral(".part"));
        if (!m_dlFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            finishDownload(false, QStringLiteral("can't write to the music folder"));
            return;
        }
        m_dlHash.reset();
        m_dlGot = 0;
        m_watchdog.start();
    } else if (t == QLatin1String("end") && m.value(QStringLiteral("k")).toString() == m_dlKey) {
        const bool sizeOk = m_dlGot == m_dlSize;
        const bool hashOk = QString::fromLatin1(m_dlHash.result().toHex()) == m.value(QStringLiteral("sha256")).toString();
        finishDownload(sizeOk && hashOk, sizeOk ? QStringLiteral("didn't arrive intact") : QStringLiteral("arrived incomplete"));
    } else if (t == QLatin1String("nope") && m.value(QStringLiteral("k")).toString() == m_dlKey) {
        finishDownload(false, QStringLiteral("they don't have it any more"));
    }
}

void FriendSync::onBinary(const QByteArray &data)
{
    // relay prefixes the sender's id (36 characters)
    if (data.size() < 36 || !m_dlFile.isOpen())
        return;
    if (QString::fromLatin1(data.left(36)) != m_dlPeer)
        return;
    const QByteArray chunk = data.mid(36);
    m_dlFile.write(chunk);
    m_dlHash.addData(chunk);
    m_dlGot += chunk.size();
    m_watchdog.start();
    if (m_dlGot > m_dlSize + kChunk)
        finishDownload(false, QStringLiteral("too much data"));
}

// ---- getting songs ----

QString FriendSync::bookKey(const Entry &e)
{
    return QStringLiteral("b:") + norm(e.artist) + QChar(0x1F) + norm(e.album);
}

// ---- album covers for the squirt tab ----

QString FriendSync::thumbPath(const QString &albumKey) const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/friend-covers/")
        + QString::fromLatin1(QCryptographicHash::hash(albumKey.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg");
}

QString FriendSync::albumCover(const QString &friendId, const QString &key)
{
    const QString cached = thumbPath(key);
    if (QFileInfo::exists(cached))
        return QUrl::fromLocalFile(cached).toString();
    const auto it = m_friends.constFind(friendId);
    if (it == m_friends.constEnd())
        return QString();
    QString first;
    for (const Entry &e : it->songs) {
        if (e.book || albumKey(e) != key)
            continue;
        // you have this album (or a song of it): your own cover
        const QString mine = m_localArt.value(e.key);
        if (!mine.isEmpty() && QFileInfo::exists(mine))
            return QUrl::fromLocalFile(mine).toString();
        if (first.isEmpty())
            first = e.key;
    }
    if (!first.isEmpty() && it->online && !it->phone && !m_thumbAsked.contains(key)) {
        m_thumbAsked.insert(key);
        m_thumbQueue.append({friendId, key, first});
        pumpThumbs();
    }
    return QString();
}

void FriendSync::pumpThumbs()
{
    // a few at a time, so a big library doesn't flood the server
    while (m_thumbPending.size() < 3 && !m_thumbQueue.isEmpty()) {
        const ThumbAsk a = m_thumbQueue.takeFirst();
        m_thumbPending.insert(a.songKey, a.albumKey);
        QJsonObject g;
        g.insert(QStringLiteral("t"), QStringLiteral("getcover"));
        g.insert(QStringLiteral("k"), a.songKey);
        g.insert(QStringLiteral("small"), true);
        sendJson(g, a.peer);
        const QString songKey = a.songKey;
        QTimer::singleShot(20000, this, [this, songKey] {   // no answer (no cover there): next
            if (m_thumbPending.remove(songKey))
                pumpThumbs();
        });
    }
}

QString FriendSync::albumKey(const Entry &e)
{
    return norm(e.albumArtist.isEmpty() ? e.artist : e.albumArtist) + QChar(0x1F) + norm(e.album);
}

bool FriendSync::deletedHere(const Entry &e) const
{
    return !e.book && (m_library->wasDeleted(e.title, e.artist)
                       || (!e.albumArtist.isEmpty() && m_library->wasDeleted(e.title, e.albumArtist)));
}

bool FriendSync::haveSong(const Entry &e) const
{
    return m_localByKey.contains(e.key) || m_received.contains(e.key)
           || (!e.book && m_library->hasSong(e.title, e.artist));
}

bool FriendSync::wanted(const Remote &r, const Entry &e) const
{
    if (r.mode == QLatin1String("off"))
        return false;
    if (deletedHere(e) && !r.picks.contains(e.key))
        return false;   // you deleted it: not again, unless you squirt that song yourself
    if (m_failed.contains(e.key))
        return false;
    // already here, on this album or another one: no second copy, so duplicates you
    // cleared out stay cleared
    if (haveSong(e))
        return false;
    if (r.skipSongs.contains(e.key))
        return false;
    if (r.mode == QLatin1String("picked"))
        return r.picks.contains(e.key) || r.albums.contains(albumKey(e));
    // everything, except albums you said no to (unless you picked a song from one)
    return !r.skipAlbums.contains(albumKey(e)) || r.picks.contains(e.key);
}

QString FriendSync::destinationFor(const Remote &r, const Entry &e) const
{
    if (e.book) {   // <audiobooks>/From Friends/<name>/<Author>/<Book>/<NN - part>.ext
        const QString file = QStringLiteral("%1 - ").arg(qMax(1, e.track), 2, 10, QLatin1Char('0'))
                             + cleanName(e.title.isEmpty() ? QStringLiteral("Part %1").arg(e.track) : e.title)
                             + QLatin1Char('.') + (e.ext.isEmpty() ? QStringLiteral("mp3") : cleanName(e.ext));
        QString path = QStringLiteral("%1/From Friends/%2/%3/%4/%5")
                           .arg(m_library->audiobookFolder(), cleanName(r.name), cleanName(e.artist), cleanName(e.album), file);
        for (int n = 2; QFileInfo::exists(path); ++n)
            path = QFileInfo(path).absolutePath() + QLatin1Char('/') + QFileInfo(file).completeBaseName()
                   + QStringLiteral(" (%1).").arg(n) + QFileInfo(file).suffix();
        return path;
    }
    const QString artist = cleanName(e.albumArtist.isEmpty() ? e.artist : e.albumArtist);
    const QString file = (e.track > 0 ? QStringLiteral("%1 - ").arg(e.track, 2, 10, QLatin1Char('0')) : QString())
                         + cleanName(e.title) + QLatin1Char('.') + (e.ext.isEmpty() ? QStringLiteral("mp3") : cleanName(e.ext));
    QString path = QStringLiteral("%1/From Friends/%2/%3/%4/%5")
                       .arg(m_library->musicFolder(), cleanName(r.name), artist, cleanName(e.album), file);
    for (int n = 2; QFileInfo::exists(path); ++n)   // never overwrite anything
        path = QFileInfo(path).absolutePath() + QLatin1Char('/') + QFileInfo(file).completeBaseName()
               + QStringLiteral(" (%1).").arg(n) + QFileInfo(file).suffix();
    return path;
}

void FriendSync::scheduleNext()
{
    if (!m_online || !m_enabled || !m_dlPeer.isEmpty())
        return;
    int remaining = 0;
    for (const Remote &r : std::as_const(m_friends)) {
        if (!r.online)
            continue;
        for (const Entry &e : r.songs) {
            if (!wanted(r, e))
                continue;
            if (m_dlPeer.isEmpty()) {
                m_dlPeer = r.id;
                m_dlKey = e.key;
                m_dlEntry = e;
                m_dlFinal = destinationFor(r, e);
            }
            ++remaining;
        }
        // audiobooks you asked for, part by part
        if (!r.wantBooks.isEmpty() && !r.phone)
            for (const Entry &e : r.books) {
                if (!r.wantBooks.contains(bookKey(e)) || m_localByKey.contains(e.key) || m_received.contains(e.key)
                    || m_failed.contains(e.key))
                    continue;
                if (m_dlPeer.isEmpty()) {
                    m_dlPeer = r.id;
                    m_dlKey = e.key;
                    m_dlEntry = e;
                    m_dlFinal = destinationFor(r, e);
                }
                ++remaining;
            }
    }
    if (m_dlPeer.isEmpty()) {
        setStatus(m_dlDone > 0 ? QStringLiteral("up to date (got %1 songs)").arg(m_dlDone) : QStringLiteral("connected, up to date"));
        return;
    }
    setStatus(QStringLiteral("getting \"%1\" from %2  (%3 to go)")
                  .arg(m_dlEntry.book ? m_dlEntry.album + QStringLiteral(", part ") + QString::number(m_dlEntry.track) : m_dlEntry.title,
                       m_friends.value(m_dlPeer).name).arg(remaining));
    QJsonObject w;
    w.insert(QStringLiteral("t"), QStringLiteral("want"));
    w.insert(QStringLiteral("k"), m_dlKey);
    sendJson(w, m_dlPeer);
    m_watchdog.start();
}

void FriendSync::finishDownload(bool ok, const QString &why)
{
    m_watchdog.stop();
    if (m_dlFile.isOpen())
        m_dlFile.close();
    if (ok && QFile::rename(m_dlFile.fileName(), m_dlFinal)) {
        m_received.insert(m_dlKey);
        ++m_dlDone;
        m_rescanTimer.start();
        // Covers that live in the friend's album folder (not inside the song) come along too.
        const QString folder = QFileInfo(m_dlFinal).absolutePath();
        const QStringList images = QDir(folder).entryList({QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.png")}, QDir::Files);
        bool asked = false;
        for (const QString &f : m_coverWanted)
            if (f == folder) asked = true;
        if (images.isEmpty() && !asked) {
            m_coverWanted.insert(m_dlKey, folder);
            QJsonObject g;
            g.insert(QStringLiteral("t"), QStringLiteral("getcover"));
            g.insert(QStringLiteral("k"), m_dlKey);
            sendJson(g, m_dlPeer);
        }
    } else {
        if (!m_dlFile.fileName().isEmpty())
            m_dlFile.remove();
        if (!m_dlKey.isEmpty()) {
            m_failed.insert(m_dlKey);   // try again next time the app starts
            qInfo("friend sync: \"%s\" %s", qPrintable(m_dlEntry.title), qPrintable(why));
        }
    }
    m_dlFile.setFileName(QString());
    m_dlPeer.clear();
    m_dlKey.clear();
    bump();
    QTimer::singleShot(0, this, &FriendSync::scheduleNext);
}

// ---- sending songs ----

// Formats Android's player reads as they are. Anything else (WMA from the Zune days, AIFF,
// APE, WavPack...) is converted once to AAC in an .m4a and kept in the cache for next time.
void FriendSync::sendToPhone(const QString &peer, const QString &key, const QString &path)
{
    static const QStringList playable = {
        QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("mp4"), QStringLiteral("aac"),
        QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("oga"), QStringLiteral("opus"),
        QStringLiteral("wav"), QStringLiteral("m4b")};
    auto queueUpload = [this](const QString &p, const QString &k, const QString &file) {
        m_uploads.enqueue({p, k, file});
        if (!m_upFile.isOpen())
            startNextUpload();
    };
    if (playable.contains(QFileInfo(path).suffix().toLower())) {
        queueUpload(peer, key, path);
        return;
    }
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/for-phones");
    const QString out = dir + QLatin1Char('/') + key + QStringLiteral(".m4a");
    const QFileInfo done(out);
    if (done.exists() && done.size() > 0 && done.lastModified() >= QFileInfo(path).lastModified()) {
        queueUpload(peer, key, out);
        return;
    }
    if (m_converting.contains(key)) {
        if (!m_converting[key].contains(peer))
            m_converting[key].append(peer);
        return;
    }
    m_converting.insert(key, {peer});
    QDir().mkpath(dir);
    QString ffmpeg = qEnvironmentVariable("ZUNE_FFMPEG");
    if (ffmpeg.isEmpty())
        ffmpeg = QStringLiteral("ffmpeg");
    const QString tmp = out + QStringLiteral(".tmp.m4a");
    auto *proc = new QProcess(this);
    connect(proc, &QProcess::finished, this, [this, proc, key, out, tmp, queueUpload](int code, QProcess::ExitStatus st) {
        proc->deleteLater();
        const QStringList waiting = m_converting.take(key);
        const bool ok = st == QProcess::NormalExit && code == 0 && QFileInfo(tmp).size() > 0
                        && (QFile::remove(out), QFile::rename(tmp, out));
        if (!ok) {
            QFile::remove(tmp);
            qWarning("friend sync: couldn't convert a song for a phone: %s", proc->readAllStandardError().left(300).constData());
        }
        for (const QString &peer : waiting) {
            if (!m_friends.contains(peer) || !m_friends[peer].online)
                continue;
            if (ok) {
                queueUpload(peer, key, out);
            } else {
                QJsonObject no;
                no.insert(QStringLiteral("t"), QStringLiteral("nope"));
                no.insert(QStringLiteral("k"), key);
                sendJson(no, peer);
            }
        }
    });
    // AAC at 256 kbps, the header at the front so the phone can start playing while it arrives.
    proc->start(ffmpeg, {QStringLiteral("-nostdin"), QStringLiteral("-y"), QStringLiteral("-v"), QStringLiteral("error"),
                         QStringLiteral("-i"), path, QStringLiteral("-map"), QStringLiteral("0:a:0"),
                         QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-b:a"), QStringLiteral("256k"),
                         QStringLiteral("-movflags"), QStringLiteral("+faststart"), tmp});
    if (!proc->waitForStarted(5000)) {
        // no FFmpeg: tell the phones, so they don't wait
        qWarning("friend sync: FFmpeg isn't available to convert a song for a phone");
        const QStringList waiting = m_converting.take(key);
        proc->disconnect(this);
        proc->deleteLater();
        for (const QString &p : waiting) {
            QJsonObject no;
            no.insert(QStringLiteral("t"), QStringLiteral("nope"));
            no.insert(QStringLiteral("k"), key);
            sendJson(no, p);
        }
    }
}

void FriendSync::startNextUpload()
{
    while (!m_uploads.isEmpty()) {
        m_up = m_uploads.dequeue();
        m_upFile.setFileName(m_up.path);
        if (!m_upFile.open(QIODevice::ReadOnly))
            continue;
        m_upHash.reset();
        QJsonObject f;
        f.insert(QStringLiteral("t"), QStringLiteral("file"));
        f.insert(QStringLiteral("k"), m_up.key);
        f.insert(QStringLiteral("size"), m_upFile.size());
        sendJson(f, m_up.peer);
        m_pump.start();
        return;
    }
    m_pump.stop();
}

void FriendSync::pumpUpload()
{
    if (!m_ws || !m_upFile.isOpen()) {
        m_pump.stop();
        return;
    }
    const QByteArray to = m_up.peer.toLatin1();
    while (m_outstanding < kMaxOutstanding && !m_upFile.atEnd()) {
        const QByteArray chunk = m_upFile.read(kChunk);
        if (chunk.isEmpty())
            break;
        m_upHash.addData(chunk);
        const QByteArray frame = to + chunk;
        m_outstanding += frame.size();
        m_ws->sendBinaryMessage(frame);
    }
    if (m_upFile.atEnd()) {
        m_upFile.close();
        QJsonObject e;
        e.insert(QStringLiteral("t"), QStringLiteral("end"));
        e.insert(QStringLiteral("k"), m_up.key);
        e.insert(QStringLiteral("sha256"), QString::fromLatin1(m_upHash.result().toHex()));
        sendJson(e, m_up.peer);
        startNextUpload();
    }
}

// ---- friends, albums, picks (for the UI) ----

QVariantList FriendSync::friends() const
{
    QVariantList out;
    for (const Remote &r : m_friends) {
        if (r.phone)
            continue;   // phones only listen; they're not friends to sync with
        int missing = 0, want = 0;
        for (const Entry &e : r.songs) {
            if (haveSong(e) || deletedHere(e))
                continue;
            ++missing;
            if (wanted(r, e))
                ++want;
        }
        QVariantMap m;
        m.insert(QStringLiteral("id"), r.id);
        m.insert(QStringLiteral("name"), r.name);
        const QString pic = stateDir() + QLatin1Char('/') + r.id + QStringLiteral("-pic.jpg");
        m.insert(QStringLiteral("picture"), QFileInfo::exists(pic) ? QUrl::fromLocalFile(pic).toString() : QString());
        m.insert(QStringLiteral("online"), r.online);
        m.insert(QStringLiteral("matrix"), r.matrix);
        m.insert(QStringLiteral("mode"), r.mode);
        m.insert(QStringLiteral("songs"), int(r.songs.size()));
        m.insert(QStringLiteral("missing"), missing);
        m.insert(QStringLiteral("wanted"), want);
        m.insert(QStringLiteral("getting"), m_dlPeer == r.id);
        out.append(m);
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("name")).toString().toLower()
               < b.toMap().value(QStringLiteral("name")).toString().toLower();
    });
    return out;
}

void FriendSync::setMode(const QString &id, const QString &mode)
{
    if (!m_friends.contains(id))
        return;
    m_friends[id].mode = mode;
    if (mode == QLatin1String("off") && m_dlPeer == id)
        finishDownload(false, QStringLiteral("turned off"));
    // Turning someone back on retries songs that failed from them.
    for (const Entry &e : std::as_const(m_friends[id].songs))
        m_failed.remove(e.key);
    saveState();
    bump();
    scheduleNext();
}

void FriendSync::forgetFriend(const QString &id)
{
    if (m_dlPeer == id)
        finishDownload(false, QStringLiteral("forgotten"));
    m_friends.remove(id);
    QFile::remove(stateDir() + QLatin1Char('/') + id + QStringLiteral(".json"));
    QFile::remove(stateDir() + QLatin1Char('/') + id + QStringLiteral("-pic.jpg"));
    saveState();
    bump();
}

QVariantList FriendSync::friendAlbums(const QString &id) const
{
    QVariantList out;
    const auto it = m_friends.constFind(id);
    if (it == m_friends.constEnd())
        return out;
    QHash<QString, QVariantMap> albums;
    QStringList order;
    for (const Entry &e : it->songs) {
        const QString k = albumKey(e);
        QVariantMap &a = albums[k];
        if (a.isEmpty()) {
            order << k;
            a.insert(QStringLiteral("key"), k);
            a.insert(QStringLiteral("artist"), e.albumArtist.isEmpty() ? e.artist : e.albumArtist);
            a.insert(QStringLiteral("album"), e.album);
            // ticked = this album comes to you
            a.insert(QStringLiteral("picked"), it->mode == QLatin1String("picked") ? it->albums.contains(k)
                                                                                 : !it->skipAlbums.contains(k));
            a.insert(QStringLiteral("songs"), 0);
            a.insert(QStringLiteral("have"), 0);
        }
        a.insert(QStringLiteral("songs"), a.value(QStringLiteral("songs")).toInt() + 1);
        if (haveSong(e))
            a.insert(QStringLiteral("have"), a.value(QStringLiteral("have")).toInt() + 1);
    }
    for (const QString &k : std::as_const(order))
        out.append(albums.value(k));
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        const QString xa = x.value(QStringLiteral("artist")).toString().toLower();
        const QString ya = y.value(QStringLiteral("artist")).toString().toLower();
        if (xa != ya) return xa < ya;
        return x.value(QStringLiteral("album")).toString().toLower() < y.value(QStringLiteral("album")).toString().toLower();
    });
    return out;
}

QVariantList FriendSync::friendSongs(const QString &id, const QString &album) const
{
    QVariantList out;
    const auto it = m_friends.constFind(id);
    if (it == m_friends.constEnd())
        return out;
    // album "missing" = only the songs you don't have; "" = all of them, the ones you don't have first.
    const bool missingOnly = album == QLatin1String("missing");
    auto haveIt = [this](const Entry &e) { return haveSong(e); };
    QVector<const Entry *> rows;
    for (const Entry &e : it->songs)
        if (missingOnly ? (!haveIt(e) && !deletedHere(e)) : (album.isEmpty() || albumKey(e) == album))
            rows.push_back(&e);
    const bool many = album.isEmpty() || missingOnly;
    std::sort(rows.begin(), rows.end(), [&](const Entry *a, const Entry *b) {
        if (many) {
            const bool ha = haveIt(*a) || deletedHere(*a), hb = haveIt(*b) || deletedHere(*b);
            if (ha != hb) return !ha;                      // songs you don't have on top (deleted ones go with the rest)
            const QString xa = (a->albumArtist.isEmpty() ? a->artist : a->albumArtist).toLower();
            const QString xb = (b->albumArtist.isEmpty() ? b->artist : b->albumArtist).toLower();
            if (xa != xb) return xa < xb;
        }
        if (a->album.toLower() != b->album.toLower()) return a->album.toLower() < b->album.toLower();
        return a->track < b->track;
    });
    for (const Entry *e : rows) {
        const bool have = haveSong(*e);
        QString status;
        const bool deleted = !have && deletedHere(*e) && !it->picks.contains(e->key);
        if (have) status = QStringLiteral("you have it");
        else if (deleted) status = QStringLiteral("you deleted it");
        else if (m_dlKey == e->key) status = QStringLiteral("getting it now");
        else if (wanted(*it, *e)) status = QStringLiteral("coming");
        else if (m_failed.contains(e->key)) status = QStringLiteral("didn't come through");
        else if (it->mode == QLatin1String("off")) status = QStringLiteral("off");
        else if (it->mode == QLatin1String("all")) status = QStringLiteral("skipped");
        else status = QStringLiteral("not picked");
        QVariantMap m;
        m.insert(QStringLiteral("key"), e->key);
        m.insert(QStringLiteral("title"), e->title);
        m.insert(QStringLiteral("artist"), e->artist);
        m.insert(QStringLiteral("album"), status);   // shown in the third column
        m.insert(QStringLiteral("realAlbum"), e->album);
        m.insert(QStringLiteral("length"), QStringLiteral("%1:%2").arg(e->ms / 60000).arg((e->ms / 1000) % 60, 2, 10, QLatin1Char('0')));
        m.insert(QStringLiteral("size"), sizeText(e->size));
        m.insert(QStringLiteral("have"), have);
        m.insert(QStringLiteral("deleted"), deleted);   // shown greyed out
        m.insert(QStringLiteral("picked"), it->picks.contains(e->key) || it->albums.contains(albumKey(*e)));
        out.append(m);
    }
    return out;
}

void FriendSync::pickAlbums(const QString &id, const QStringList &keys, bool on)
{
    if (!m_friends.contains(id))
        return;
    Remote &r = m_friends[id];
    for (const QString &k : keys) {
        if (on) {
            r.albums.insert(k);
            r.skipAlbums.remove(k);
        } else {
            r.albums.remove(k);
            r.skipAlbums.insert(k);
        }
        // the album choice overrides earlier choices for its songs
        for (const Entry &e : std::as_const(r.songs))
            if (albumKey(e) == k) {
                r.picks.remove(e.key);
                r.skipSongs.remove(e.key);
            }
    }
    if (on && r.mode == QLatin1String("off"))
        r.mode = QStringLiteral("picked");
    saveState();
    bump();
    scheduleNext();
}

void FriendSync::pickSongs(const QString &id, const QStringList &keys, bool on)
{
    if (!m_friends.contains(id))
        return;
    Remote &r = m_friends[id];
    for (const QString &k : keys) {
        if (on) {
            r.picks.insert(k);
            r.skipSongs.remove(k);
        } else {
            r.picks.remove(k);
            r.skipSongs.insert(k);
        }
    }
    if (on && r.mode == QLatin1String("off"))
        r.mode = QStringLiteral("picked");
    saveState();
    bump();
    scheduleNext();
}

// ---- saved state: friends, their choices, and their last song lists ----

QVariantList FriendSync::friendBooks(const QString &id) const
{
    QVariantList out;
    const auto it = m_friends.constFind(id);
    if (it == m_friends.constEnd())
        return out;
    struct Book { QString key, author, book; int parts = 0, have = 0; qint64 size = 0, ms = 0; bool current = false; };
    QHash<QString, Book> books;
    QStringList order;
    for (const Entry &e : it->books) {
        const QString k = bookKey(e);
        if (!books.contains(k)) {
            books.insert(k, Book{k, e.artist, e.album});
            order << k;
        }
        Book &b = books[k];
        ++b.parts;
        b.size += e.size;
        b.ms += e.ms;
        if (m_localByKey.contains(e.key) || m_received.contains(e.key))
            ++b.have;
        if (m_dlKey == e.key)
            b.current = true;
    }
    std::sort(order.begin(), order.end(), [&](const QString &a, const QString &b) {
        const Book &x = books[a], &y = books[b];
        const int c = QString::localeAwareCompare(x.author, y.author);
        return c != 0 ? c < 0 : QString::localeAwareCompare(x.book, y.book) < 0;
    });
    for (const QString &k : std::as_const(order)) {
        const Book &b = books[k];
        const bool wanted = it->wantBooks.contains(k);
        QVariantMap m;
        m.insert(QStringLiteral("key"), k);
        m.insert(QStringLiteral("author"), b.author);
        m.insert(QStringLiteral("book"), b.book);
        m.insert(QStringLiteral("parts"), b.parts);
        m.insert(QStringLiteral("have"), b.have);
        m.insert(QStringLiteral("wanted"), wanted);
        m.insert(QStringLiteral("size"), double(b.size));
        m.insert(QStringLiteral("ms"), double(b.ms));
        m.insert(QStringLiteral("status"), b.have >= b.parts ? QStringLiteral("have")
                                           : b.current ? QStringLiteral("getting")
                                           : wanted ? (it->online ? QStringLiteral("getting") : QStringLiteral("waiting"))
                                           : QString());
        out.append(m);
    }
    return out;
}

void FriendSync::getBooks(const QString &id, const QStringList &bookKeys, bool on)
{
    auto it = m_friends.find(id);
    if (it == m_friends.end())
        return;
    for (const QString &k : bookKeys) {
        if (on) {
            it->wantBooks.insert(k);
            for (const Entry &e : std::as_const(it->books))   // try the parts again even if they failed before
                if (bookKey(e) == k)
                    m_failed.remove(e.key);
        } else {
            it->wantBooks.remove(k);
        }
    }
    saveState();
    bump();
    scheduleNext();
}

void FriendSync::loadState()
{
    QFile f(stateDir() + QStringLiteral("/friends.json"));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = root.constBegin(); it != root.constEnd(); ++it) {
        const QJsonObject o = it.value().toObject();
        Remote r;
        r.id = it.key();
        r.name = o.value(QStringLiteral("name")).toString();
        r.mode = o.value(QStringLiteral("mode")).toString(QStringLiteral("all"));
        r.matrix = o.value(QStringLiteral("matrix")).toString();
        r.phone = o.value(QStringLiteral("phone")).toBool();
        for (const QJsonValue &v : o.value(QStringLiteral("albums")).toArray()) r.albums.insert(v.toString());
        for (const QJsonValue &v : o.value(QStringLiteral("picks")).toArray()) r.picks.insert(v.toString());
        for (const QJsonValue &v : o.value(QStringLiteral("skipAlbums")).toArray()) r.skipAlbums.insert(v.toString());
        for (const QJsonValue &v : o.value(QStringLiteral("skipSongs")).toArray()) r.skipSongs.insert(v.toString());
        for (const QJsonValue &v : o.value(QStringLiteral("wantBooks")).toArray()) r.wantBooks.insert(v.toString());
        // their song list from last time, so you can pick while they're offline
        QFile idx(stateDir() + QLatin1Char('/') + r.id + QStringLiteral(".json"));
        if (idx.open(QIODevice::ReadOnly)) {
            for (const QJsonValue &v : QJsonDocument::fromJson(idx.readAll()).array()) {
                const QJsonArray a = v.toArray();
                Entry e;
                e.key = a.at(0).toString(); e.artist = a.at(1).toString(); e.albumArtist = a.at(2).toString();
                e.album = a.at(3).toString(); e.title = a.at(4).toString(); e.track = a.at(5).toInt();
                e.year = a.at(6).toInt(); e.genre = a.at(7).toString(); e.ms = qint64(a.at(8).toDouble());
                e.size = qint64(a.at(9).toDouble()); e.ext = a.at(10).toString();
                if (a.size() > 11 && a.at(11).toBool()) {   // an audiobook part
                    e.book = true;
                    r.books.push_back(e);
                    continue;
                }
                r.byKey.insert(e.key, int(r.songs.size()));
                r.songs.push_back(e);
            }
        }
        m_friends.insert(r.id, r);
    }
}

void FriendSync::saveState() const
{
    QJsonObject root;
    for (const Remote &r : m_friends) {
        QJsonObject o;
        o.insert(QStringLiteral("name"), r.name);
        o.insert(QStringLiteral("mode"), r.mode);
        o.insert(QStringLiteral("matrix"), r.matrix);
        if (r.phone)
            o.insert(QStringLiteral("phone"), true);
        QJsonArray albums, picks;
        for (const QString &k : r.albums) albums.append(k);
        for (const QString &k : r.picks) picks.append(k);
        o.insert(QStringLiteral("albums"), albums);
        o.insert(QStringLiteral("picks"), picks);
        QJsonArray skipA, skipS;
        for (const QString &k : r.skipAlbums) skipA.append(k);
        for (const QString &k : r.skipSongs) skipS.append(k);
        o.insert(QStringLiteral("skipAlbums"), skipA);
        o.insert(QStringLiteral("skipSongs"), skipS);
        QJsonArray books;
        for (const QString &k : r.wantBooks) books.append(k);
        o.insert(QStringLiteral("wantBooks"), books);
        root.insert(r.id, o);
    }
    QSaveFile f(stateDir() + QStringLiteral("/friends.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

void FriendSync::saveIndex(const Remote &r) const
{
    QJsonArray all;
    for (const Entry &e : r.songs)
        all.append(QJsonArray{e.key, e.artist, e.albumArtist, e.album, e.title, e.track, e.year, e.genre, e.ms, e.size, e.ext});
    for (const Entry &e : r.books)
        all.append(QJsonArray{e.key, e.artist, e.albumArtist, e.album, e.title, e.track, e.year, e.genre, e.ms, e.size, e.ext, true});
    QSaveFile f(stateDir() + QLatin1Char('/') + r.id + QStringLiteral(".json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(all).toJson(QJsonDocument::Compact));
        f.commit();
    }
}
