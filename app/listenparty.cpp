// Botched Sync — listen party (see listenparty.h).
// License: GPL-3.0-or-later
#include "listenparty.h"
#include <QJSValue>

#include "friendsync.h"
#include "player.h"

#include <QDateTime>
#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QStandardPaths>
#include <QUrl>

#include <algorithm>
#include <cmath>

namespace {
const int kPartyChunk = 96 * 1024;                     // raw bytes per party-chunk (base64 in JSON)
const qint64 kCacheLimit = 600LL * 1024 * 1024;        // songs fetched for parties, kept up to this much
const qint64 kMaxSong = 300LL * 1024 * 1024;           // nothing bigger is sent
const double kDriftMs = 2000;                          // guests re-sync when further off than this
}

ListenParty::ListenParty(FriendSync *friends, Player *player, QObject *parent)
    : QObject(parent)
    , m_friends(friends)
    , m_player(player)
{
    connect(m_friends, &FriendSync::partyMessage, this, &ListenParty::onMessage);
    connect(m_friends, &FriendSync::peerLeft, this, &ListenParty::onPeerLeft);
    connect(m_friends, &FriendSync::stateChanged, this, [this] {
        if (!m_friends->online() && active()) {
            m_hosting = false;
            m_hostId.clear();
            m_memberNames.clear();
            m_open.clear();
            setStatus(QStringLiteral("the listen party ended: lost the connection to the server"));
        }
    });

    // Host: anything that changes what people hear goes out right away.
    connect(m_player, &Player::playingChanged, this, [this] { if (m_hosting) sendState(); });
    // The song details the UI passes can arrive before the player has switched files (then the
    // file fallback in setNowPlaying finds the song that just ended). When the file really
    // changes and it's a song in the collection that isn't the one we're announcing, announce it.
    connect(m_player, &Player::sourceChanged, this, [this] {
        const QString src = QUrl(m_player->source()).toLocalFile();
        if (src.isEmpty())
            return;
        QString nowPath = m_now.value(QStringLiteral("path")).toString();
        if (nowPath.isEmpty())
            nowPath = QUrl(m_now.value(QStringLiteral("url")).toString()).toLocalFile();
        if (nowPath == src)
            return;
        const QVariantMap song = m_friends->songAt(src);
        if (song.isEmpty())
            return;   // not a song in the collection (a podcast, say): keep what the UI passed
        m_now = song;
        m_nowKey = song.value(QStringLiteral("key")).toString();
        m_filledFor = m_player->source();
        if (m_pathByKey.size() > 40)
            m_pathByKey.clear();
        m_pathByKey.insert(m_nowKey, src);
        if (m_hosting) {
            sendState();
            sendOpen();
        }
    });
    connect(m_player, &Player::positionChanged, this, [this] {
        if (!m_hosting)
            return;
        const double pos = m_player->position();
        const double predicted = m_lastPos + (m_player->playing() && m_lastPosClock.isValid() ? m_lastPosClock.elapsed() : 0);
        m_lastPos = pos;
        m_lastPosClock.restart();
        if (std::abs(pos - predicted) > 2500)   // a jump: the host moved the slider
            sendState();
    });

    m_heartbeat.setInterval(4000);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { if (!m_memberNames.isEmpty()) sendState(); });
    m_openTimer.setInterval(20000);
    connect(&m_openTimer, &QTimer::timeout, this, &ListenParty::sendOpen);
    m_upTimer.setInterval(15);
    connect(&m_upTimer, &QTimer::timeout, this, &ListenParty::pumpUpload);
    m_srcWait.setSingleShot(true);
    m_srcWait.setInterval(15000);
    connect(&m_srcWait, &QTimer::timeout, this, [this] {
        if (!m_wantKey.isEmpty() && !m_wantFrom.isEmpty())
            finishSong(false, QStringLiteral("no answer"));
    });
    m_watch.setSingleShot(true);
    m_watch.setInterval(25000);
    connect(&m_watch, &QTimer::timeout, this, [this] {
        if (m_hostId.isEmpty())
            return;
        m_hostId.clear();
        m_names.clear();
        setStatus(QStringLiteral("lost %1's listen party (nothing heard for a while)").arg(m_hostName));
    });
}

QStringList ListenParty::members() const
{
    if (m_hosting) {
        QStringList out{m_friends->myName()};
        for (const QString &n : m_memberNames)
            out << n;
        return out;
    }
    return m_names;
}

QVariantList ListenParty::parties() const
{
    QVariantList out;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (auto it = m_open.constBegin(); it != m_open.constEnd(); ++it)
        if (now - it->value(QStringLiteral("seen")).toLongLong() < 60)
            out << *it;
    return out;
}

void ListenParty::setStatus(const QString &s)
{
    m_status = s;
    emit changed();
}

// ---------------- hosting ----------------

void ListenParty::start()
{
    if (active() || !m_friends->online())
        return;
    m_hosting = true;
    m_memberNames.clear();
    m_seq = 0;
    sendOpen();
    m_openTimer.start();
    m_heartbeat.start();
    setStatus(QStringLiteral("hosting a listen party. Friends can join from their friends tab."));
}

void ListenParty::setNowPlaying(const QVariant &value)
{
    QVariant v = value;
    if (v.userType() == qMetaTypeId<QJSValue>())
        v = v.value<QJSValue>().toVariant();
    const QVariantMap item = v.toMap();
    m_now = item;
    // Missing details (or nothing passed at all)? Take them from the song file that's playing.
    if (m_now.value(QStringLiteral("title")).toString().isEmpty()) {
        QString path = m_now.value(QStringLiteral("path")).toString();
        if (path.isEmpty())
            path = QUrl(m_now.value(QStringLiteral("url")).toString()).toLocalFile();
        if (path.isEmpty())
            path = QUrl(m_player->source()).toLocalFile();
        const QVariantMap song = m_friends->songAt(path);
        if (!song.isEmpty())
            m_now = song;
    }
    const QVariantMap &item2 = m_now;
    m_nowKey = item2.value(QStringLiteral("title")).toString().isEmpty() ? QString()
        : FriendSync::keyOf(item2.value(QStringLiteral("artist")).toString(), item2.value(QStringLiteral("album")).toString(),
                            item2.value(QStringLiteral("title")).toString());
    QString path = item2.value(QStringLiteral("path")).toString();
    if (path.isEmpty())
        path = QUrl(item2.value(QStringLiteral("url")).toString()).toLocalFile();
    if (!m_nowKey.isEmpty() && !path.isEmpty()) {
        if (m_pathByKey.size() > 40)
            m_pathByKey.clear();
        m_pathByKey.insert(m_nowKey, path);
    }
    if (m_hosting) {
        sendState();
        sendOpen();   // so the "now playing" in other people's list is current
    }
}

void ListenParty::sendState(const QString &to)
{
    if (!m_hosting)
        return;
    if (m_nowKey.isEmpty() && !m_player->source().isEmpty() && m_filledFor != m_player->source()) {
        // nothing was passed in for the song that's playing: work it out from the file (once per file)
        m_filledFor = m_player->source();
        const QVariantMap song = m_friends->songAt(QUrl(m_player->source()).toLocalFile());
        if (!song.isEmpty()) {
            m_now = song;
            m_nowKey = song.value(QStringLiteral("key")).toString();
            m_pathByKey.insert(m_nowKey, song.value(QStringLiteral("path")).toString());
        }
    }
    QJsonObject s;
    s.insert(QStringLiteral("t"), QStringLiteral("party-state"));
    s.insert(QStringLiteral("host"), m_friends->myId());
    s.insert(QStringLiteral("seq"), ++m_seq);
    s.insert(QStringLiteral("key"), m_nowKey);
    s.insert(QStringLiteral("title"), m_now.value(QStringLiteral("title")).toString());
    s.insert(QStringLiteral("artist"), m_now.value(QStringLiteral("artist")).toString());
    s.insert(QStringLiteral("album"), m_now.value(QStringLiteral("album")).toString());
    s.insert(QStringLiteral("durMs"), m_player->duration());
    s.insert(QStringLiteral("posMs"), m_player->position());
    s.insert(QStringLiteral("playing"), m_player->playing());
    m_friends->sendMessage(s, to);
    qInfo("listen party: sent \"%s\" (%s) to %s", qPrintable(m_now.value(QStringLiteral("title")).toString()),
          m_nowKey.isEmpty() ? "nothing playing" : "playing", qPrintable(to));
}

void ListenParty::sendOpen()
{
    if (!m_hosting)
        return;
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("party-open"));
    o.insert(QStringLiteral("name"), m_friends->myName());
    o.insert(QStringLiteral("title"), m_now.value(QStringLiteral("title")).toString());
    o.insert(QStringLiteral("artist"), m_now.value(QStringLiteral("artist")).toString());
    m_friends->sendMessage(o, QStringLiteral("*"));
}

void ListenParty::sendMembers()
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("party-members"));
    o.insert(QStringLiteral("host"), m_friends->myId());
    o.insert(QStringLiteral("names"), QJsonArray::fromStringList(members()));
    m_friends->sendMessage(o, QStringLiteral("*"));
    emit changed();
}

void ListenParty::startUpload(const QString &peer, const QString &key)
{
    for (const Upload &u : std::as_const(m_uploads))
        if (u.peer == peer && u.key == key)
            return;
    QString path = m_pathByKey.value(key);
    if (path.isEmpty())
        path = m_friends->localPath(key);
    if (path.isEmpty() || !QFileInfo::exists(path) || QFileInfo(path).size() > kMaxSong) {
        QJsonObject no;
        no.insert(QStringLiteral("t"), QStringLiteral("party-nope"));
        no.insert(QStringLiteral("k"), key);
        m_friends->sendMessage(no, peer);
        return;
    }
    m_uploads.append({peer, key, path});
    if (!m_upFile.isOpen())
        pumpUpload();
}

void ListenParty::pumpUpload()
{
    if (!m_upFile.isOpen()) {
        while (!m_uploads.isEmpty()) {
            m_up = m_uploads.takeFirst();
            m_upFile.setFileName(m_up.path);
            if (m_upFile.open(QIODevice::ReadOnly))
                break;
        }
        if (!m_upFile.isOpen()) {
            m_upTimer.stop();
            return;
        }
        m_upHash.reset();
        QJsonObject f;
        f.insert(QStringLiteral("t"), QStringLiteral("party-file"));
        f.insert(QStringLiteral("k"), m_up.key);
        f.insert(QStringLiteral("size"), double(m_upFile.size()));
        f.insert(QStringLiteral("ext"), QFileInfo(m_up.path).suffix().toLower());
        QFile art(m_friends->localArt(m_up.key));   // the cover too, if it's small
        if (!art.fileName().isEmpty() && art.size() < 400 * 1024 && art.open(QIODevice::ReadOnly))
            f.insert(QStringLiteral("img"), QString::fromLatin1(art.readAll().toBase64()));
        m_friends->sendMessage(f, m_up.peer);
        m_upTimer.start();
    }
    while (m_friends->canSend() && !m_upFile.atEnd()) {
        const QByteArray chunk = m_upFile.read(kPartyChunk);
        if (chunk.isEmpty())
            break;
        m_upHash.addData(chunk);
        QJsonObject c;
        c.insert(QStringLiteral("t"), QStringLiteral("party-chunk"));
        c.insert(QStringLiteral("k"), m_up.key);
        c.insert(QStringLiteral("d"), QString::fromLatin1(chunk.toBase64()));
        m_friends->sendMessage(c, m_up.peer);
    }
    if (m_upFile.atEnd()) {
        m_upFile.close();
        QJsonObject e;
        e.insert(QStringLiteral("t"), QStringLiteral("party-end"));
        e.insert(QStringLiteral("k"), m_up.key);
        e.insert(QStringLiteral("sha256"), QString::fromLatin1(m_upHash.result().toHex()));
        m_friends->sendMessage(e, m_up.peer);
        if (m_uploads.isEmpty())
            m_upTimer.stop();
    }
}

// ---------------- joining ----------------

void ListenParty::join(const QString &hostId)
{
    if (m_hosting || hostId.isEmpty() || hostId == m_friends->myId())
        return;
    if (!m_hostId.isEmpty())
        leave();
    m_hostId = hostId;
    m_hostName = m_open.value(hostId).value(QStringLiteral("name")).toString();
    if (m_hostName.isEmpty())
        m_hostName = m_friends->nameOf(hostId);
    m_names.clear();
    m_state = QJsonObject();
    m_playingKey.clear();
    m_wantKey.clear();
    QJsonObject j;
    j.insert(QStringLiteral("t"), QStringLiteral("party-join"));
    m_friends->sendMessage(j, hostId);
    m_watch.start();
    setStatus(QStringLiteral("joining %1's listen party…").arg(m_hostName));
}

void ListenParty::leave()
{
    if (m_hosting) {
        QJsonObject c;
        c.insert(QStringLiteral("t"), QStringLiteral("party-close"));
        m_friends->sendMessage(c, QStringLiteral("*"));
        m_hosting = false;
        m_memberNames.clear();
        m_uploads.clear();
        if (m_upFile.isOpen())
            m_upFile.close();
        m_upTimer.stop();
        m_heartbeat.stop();
        m_openTimer.stop();
        setStatus(QStringLiteral("you ended the listen party"));
        return;
    }
    if (m_hostId.isEmpty())
        return;
    QJsonObject l;
    l.insert(QStringLiteral("t"), QStringLiteral("party-leave"));
    m_friends->sendMessage(l, m_hostId);
    if (m_dlFile.isOpen()) {
        m_dlFile.close();
        m_dlFile.remove();
    }
    m_watch.stop();
    const QString name = m_hostName;
    m_hostId.clear();
    m_names.clear();
    m_wantKey.clear();
    setStatus(QStringLiteral("you left %1's listen party").arg(name));
}

double ListenParty::expectedPosition() const
{
    double pos = m_state.value(QStringLiteral("posMs")).toDouble();
    if (m_state.value(QStringLiteral("playing")).toBool() && m_stateClock.isValid())
        pos += m_stateClock.elapsed() + 100;   // + a little for the trip through the relay
    return pos;
}

QString ListenParty::cachePath(const QString &key, const QString &ext) const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/party/") + key
           + QLatin1Char('.') + (ext.isEmpty() ? QStringLiteral("mp3") : ext);
}

QString ListenParty::cachedSong(const QString &key) const
{
    const QDir dir(QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/party"));
    for (const QFileInfo &fi : dir.entryInfoList({key + QStringLiteral(".*")}, QDir::Files))
        if (fi.suffix() != QLatin1String("jpg") && fi.suffix() != QLatin1String("part"))
            return fi.absoluteFilePath();
    return QString();
}

void ListenParty::applyState()
{
    const QString key = m_state.value(QStringLiteral("key")).toString();
    const bool playing = m_state.value(QStringLiteral("playing")).toBool();
    const QString title = m_state.value(QStringLiteral("title")).toString();
    if (key.isEmpty()) {
        if (m_player->playing())
            m_player->pause();
        setStatus(QStringLiteral("in %1's listen party: nothing playing yet").arg(m_hostName));
        return;
    }
    QString path = m_friends->localPath(key);
    if (path.isEmpty())
        path = cachedSong(key);
    const bool ours = !m_playingKey.isEmpty() && m_playingKey == key
                      && QUrl(m_player->source()).toLocalFile() == path;
    if (!ours) {
        if (path.isEmpty()) {
            if (m_wantKey != key)
                askForSong();
            return;
        }
        QVariantMap item;
        item.insert(QStringLiteral("url"), QUrl::fromLocalFile(path).toString());
        item.insert(QStringLiteral("path"), path);
        item.insert(QStringLiteral("title"), title);
        item.insert(QStringLiteral("artist"), m_state.value(QStringLiteral("artist")).toString());
        item.insert(QStringLiteral("album"), m_state.value(QStringLiteral("album")).toString());
        item.insert(QStringLiteral("durationMs"), m_state.value(QStringLiteral("durMs")).toDouble());
        QString art = m_friends->localArt(key);
        if (art.isEmpty() && QFileInfo::exists(cachePath(key, QStringLiteral("jpg"))))
            art = cachePath(key, QStringLiteral("jpg"));
        item.insert(QStringLiteral("art"), art.isEmpty() ? QString() : QUrl::fromLocalFile(art).toString());
        item.insert(QStringLiteral("party"), true);
        m_playingKey = key;
        emit startTrack(item, expectedPosition(), playing);
        setStatus(QStringLiteral("listening with %1").arg(m_names.isEmpty() ? m_hostName : m_names.join(QStringLiteral(", "))));
        return;
    }
    if (playing && !m_player->playing())
        m_player->play();
    else if (!playing && m_player->playing())
        m_player->pause();
    const double want = expectedPosition();
    if (std::abs(m_player->position() - want) > kDriftMs)
        m_player->setPosition(want);
}

void ListenParty::askForSong()
{
    m_wantKey = m_state.value(QStringLiteral("key")).toString();
    m_tried.clear();
    if (m_player->playing())
        m_player->pause();   // don't keep playing the last song over the new one
    // The host first; if they can't send it (a phone that only streams it, say),
    // a friend whose library has it.
    m_wantFrom = m_hostId;
    QJsonObject w;
    w.insert(QStringLiteral("t"), QStringLiteral("party-want"));
    w.insert(QStringLiteral("k"), m_wantKey);
    m_friends->sendMessage(w, m_wantFrom);
    m_srcWait.start();
    setStatus(QStringLiteral("getting \"%1\" from %2…").arg(m_state.value(QStringLiteral("title")).toString(), m_hostName));
}

bool ListenParty::askNextSource()
{
    m_tried.insert(m_wantFrom);
    for (const QString &id : m_friends->peersWithSong(m_wantKey)) {
        if (m_tried.contains(id))
            continue;
        m_wantFrom = id;
        QJsonObject w;
        w.insert(QStringLiteral("t"), QStringLiteral("party-want"));
        w.insert(QStringLiteral("k"), m_wantKey);
        m_friends->sendMessage(w, id);
        m_srcWait.start();
        setStatus(QStringLiteral("getting \"%1\" from %2…")
                      .arg(m_state.value(QStringLiteral("title")).toString(), m_friends->nameOf(id)));
        return true;
    }
    return false;
}

void ListenParty::finishSong(bool ok, const QString &why)
{
    m_srcWait.stop();
    if (m_dlFile.isOpen())
        m_dlFile.close();
    if (ok && QFile::exists(m_dlFinal))
        QFile::remove(m_dlFinal);   // an older copy from before: replace it
    if (ok && QFile::rename(m_dlFile.fileName(), m_dlFinal)) {
        if (!m_dlImg.isEmpty()) {
            QFile img(cachePath(m_wantKey, QStringLiteral("jpg")));
            if (img.open(QIODevice::WriteOnly))
                img.write(QByteArray::fromBase64(m_dlImg.toLatin1()));
        }
        // Keep the party cache from growing for ever: oldest out first.
        QDir dir(QFileInfo(m_dlFinal).absolutePath());
        QFileInfoList files = dir.entryInfoList(QDir::Files, QDir::Time | QDir::Reversed);
        qint64 total = 0;
        for (const QFileInfo &fi : files)
            total += fi.size();
        for (const QFileInfo &fi : files) {
            if (total <= kCacheLimit)
                break;
            if (fi.absoluteFilePath() == m_dlFinal)
                continue;
            total -= fi.size();
            QFile::remove(fi.absoluteFilePath());
        }
        m_wantKey.clear();
        m_dlImg.clear();
        applyState();   // play it, at where the host is now
    } else {
        m_dlFile.remove();
        const QString who = m_wantFrom == m_hostId ? m_hostName : m_friends->nameOf(m_wantFrom);
        qInfo("listen party: couldn't get %s from %s: %s", qPrintable(m_wantKey), qPrintable(who), qPrintable(why));
        if (askNextSource())
            return;
        QString title = m_state.value(QStringLiteral("title")).toString();
        if (title.isEmpty()) title = QStringLiteral("this song");
        setStatus(QStringLiteral("couldn't get \"%1\" (%2), and nobody else online has it; waiting for the next song")
                      .arg(title, why.isEmpty() ? QStringLiteral("something went wrong") : why));
        // m_wantKey stays, so this song isn't asked for again in a loop
    }
}

// ---------------- messages ----------------

void ListenParty::onMessage(const QJsonObject &m)
{
    const QString t = m.value(QStringLiteral("t")).toString();
    const QString from = m.value(QStringLiteral("from")).toString();
    if (from.isEmpty() || from == m_friends->myId())
        return;

    if (t == QLatin1String("party-open")) {
        QVariantMap p;
        p.insert(QStringLiteral("id"), from);
        p.insert(QStringLiteral("name"), m.value(QStringLiteral("name")).toString());
        p.insert(QStringLiteral("title"), m.value(QStringLiteral("title")).toString());
        p.insert(QStringLiteral("artist"), m.value(QStringLiteral("artist")).toString());
        p.insert(QStringLiteral("seen"), QDateTime::currentSecsSinceEpoch());
        m_open.insert(from, p);
        emit changed();
    } else if (t == QLatin1String("party-close")) {
        m_open.remove(from);
        if (from == m_hostId) {
            m_hostId.clear();
            m_names.clear();
            m_watch.stop();
            setStatus(QStringLiteral("%1 ended the listen party").arg(m_hostName));
        }
        emit changed();
    } else if (t == QLatin1String("party-join") && m_hosting) {
        QString name = m_friends->nameOf(from);
        m_memberNames.insert(from, name.isEmpty() ? QStringLiteral("a friend") : name);
        sendMembers();
        sendState(from);
        setStatus(QStringLiteral("hosting a listen party with %1").arg(QStringList(m_memberNames.values()).join(QStringLiteral(", "))));
    } else if (t == QLatin1String("party-leave") && m_hosting) {
        onPeerLeft(from);
    } else if (t == QLatin1String("party-members") && from == m_hostId) {
        m_names.clear();
        for (const QJsonValue &v : m.value(QStringLiteral("names")).toArray())
            m_names << v.toString();
        emit changed();
    } else if (t == QLatin1String("party-state") && from == m_hostId) {
        if (m.value(QStringLiteral("seq")).toInt() < m_state.value(QStringLiteral("seq")).toInt()
            && m_state.value(QStringLiteral("key")).toString() == m.value(QStringLiteral("key")).toString())
            return;   // an older one that arrived late
        m_state = m;
        m_stateClock.restart();
        qInfo("listen party: host is on \"%s\" by %s", qPrintable(m.value(QStringLiteral("title")).toString()),
              qPrintable(m.value(QStringLiteral("artist")).toString()));
        m_watch.start();
        applyState();
    } else if (t == QLatin1String("party-want")) {
        // The host sends to its guests; anyone else helps out with songs in their own library.
        const QString key = m.value(QStringLiteral("k")).toString();
        if ((m_hosting && m_memberNames.contains(from)) || !m_friends->localPath(key).isEmpty())
            startUpload(from, key);
    } else if (from == m_wantFrom && m.value(QStringLiteral("k")).toString() == m_wantKey && !m_wantKey.isEmpty()) {
        if (t == QLatin1String("party-file")) {
            m_dlSize = qint64(m.value(QStringLiteral("size")).toDouble());
            m_dlFinal = cachePath(m_wantKey, m.value(QStringLiteral("ext")).toString());
            m_dlImg = m.value(QStringLiteral("img")).toString();
            QDir().mkpath(QFileInfo(m_dlFinal).absolutePath());
            m_dlFile.setFileName(m_dlFinal + QStringLiteral(".part"));
            if (!m_dlFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
                finishSong(false, QStringLiteral("couldn't save it in ") + QFileInfo(m_dlFinal).absolutePath());
                return;
            }
            m_dlHash.reset();
            m_dlGot = 0;
            m_srcWait.start();
        } else if (t == QLatin1String("party-chunk") && m_dlFile.isOpen()) {
            const QByteArray data = QByteArray::fromBase64(m.value(QStringLiteral("d")).toString().toLatin1());
            m_dlFile.write(data);
            m_dlHash.addData(data);
            m_dlGot += data.size();
            m_srcWait.start();
            if (m_dlGot > m_dlSize)
                finishSong(false, QStringLiteral("more arrived than was sent"));
        } else if (t == QLatin1String("party-end") && m_dlFile.isOpen()) {
            const bool sizeOk = m_dlGot == m_dlSize;
            const bool hashOk = QString::fromLatin1(m_dlHash.result().toHex()) == m.value(QStringLiteral("sha256")).toString();
            finishSong(sizeOk && hashOk, !sizeOk ? QStringLiteral("only part of it arrived")
                                                 : QStringLiteral("it arrived damaged"));
        } else if (t == QLatin1String("party-nope")) {
            finishSong(false, QStringLiteral("they don't have the file on that device"));
        }
    }
}

void ListenParty::onPeerLeft(const QString &id)
{
    m_open.remove(id);
    if (m_hosting && m_memberNames.remove(id)) {
        m_uploads.erase(std::remove_if(m_uploads.begin(), m_uploads.end(),
                                       [&id](const Upload &u) { return u.peer == id; }), m_uploads.end());
        if (m_upFile.isOpen() && m_up.peer == id)
            m_upFile.close();
        sendMembers();
        setStatus(m_memberNames.isEmpty() ? QStringLiteral("hosting a listen party. Friends can join from their friends tab.")
                                          : QStringLiteral("hosting a listen party with %1")
                                                .arg(QStringList(m_memberNames.values()).join(QStringLiteral(", "))));
    }
    if (id == m_hostId) {
        m_hostId.clear();
        m_names.clear();
        m_watch.stop();
        setStatus(QStringLiteral("%1 went offline, so the listen party ended").arg(m_hostName));
    }
    emit changed();
}
