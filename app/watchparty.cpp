// Botched Sync — watch party (see watchparty.h).
// License: GPL-3.0-or-later
#include "watchparty.h"

#include "friendsync.h"
#include "jellyfin.h"
#include "mpvvideo.h"

#include <QDateTime>
#include <QJSValue>
#include <QJsonArray>
#include <QRegularExpression>

#include <algorithm>
#include <cmath>

namespace {
const double kSeekMs = 2500;      // further off than this: skip to the spot
const double kNudgeMs = 300;      // further off than this: play a little faster or slower
const double kNudge = 0.04;       // by this much (4%: you don't hear it)
const int kOwnActionMs = 2500;    // after your own button, let the host's answer arrive first
const int kSettleMs = 4000;       // after skipping, let the video load before checking again

QString plain(const QString &s)
{
    return s.toLower().replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" ")).simplified();
}
}

WatchParty::WatchParty(FriendSync *friends, Jellyfin *jellyfin, QObject *parent)
    : QObject(parent)
    , m_friends(friends)
    , m_jellyfin(jellyfin)
{
    connect(m_friends, &FriendSync::watchMessage, this, &WatchParty::onMessage);
    connect(m_friends, &FriendSync::peerLeft, this, &WatchParty::onPeerLeft);
    connect(m_friends, &FriendSync::stateChanged, this, [this] {
        if (!m_friends->online() && active()) {
            const bool guest = !m_hosting;
            m_hosting = false;
            m_hostId.clear();
            m_memberNames.clear();
            m_open.clear();
            m_heartbeat.stop();
            m_openTimer.stop();
            m_sync.stop();
            if (guest && m_video)
                m_video->setSpeed(1.0);
            setStatus(QStringLiteral("the watch party ended: lost the connection to the server"));
        }
    });

    m_heartbeat.setInterval(3000);
    connect(&m_heartbeat, &QTimer::timeout, this, [this] { if (!m_memberNames.isEmpty()) sendState(); });
    m_openTimer.setInterval(20000);
    connect(&m_openTimer, &QTimer::timeout, this, &WatchParty::sendOpen);
    m_sync.setInterval(1000);
    connect(&m_sync, &QTimer::timeout, this, &WatchParty::applyState);
    m_watch.setSingleShot(true);
    m_watch.setInterval(20000);
    connect(&m_watch, &QTimer::timeout, this, [this] {
        if (!m_hostId.isEmpty())
            endAsGuest(QStringLiteral("lost %1's watch party (nothing heard for a while)").arg(m_hostName));
    });
}

// ---------------- what's on ----------------

QJsonObject WatchParty::refOf(const QVariantMap &item)
{
    // Only what's needed to find it: never the stream link (it carries the sign-in).
    QJsonObject r;
    if (item.value(QStringLiteral("jellyfin")).toBool()) {
        r.insert(QStringLiteral("id"), item.value(QStringLiteral("id")).toString());
        r.insert(QStringLiteral("server"), item.value(QStringLiteral("server")).toString());
    }
    const QString kind = item.value(QStringLiteral("kind")).toString();
    r.insert(QStringLiteral("kind"), kind.isEmpty() ? QStringLiteral("other") : kind);
    r.insert(QStringLiteral("title"), item.value(QStringLiteral("title")).toString());
    r.insert(QStringLiteral("year"), item.value(QStringLiteral("year")).toInt());
    r.insert(QStringLiteral("show"), item.value(QStringLiteral("show")).toString());
    r.insert(QStringLiteral("season"), item.value(QStringLiteral("season")).toInt());
    r.insert(QStringLiteral("episode"), item.value(QStringLiteral("episode")).toInt());
    return r;
}

QString WatchParty::keyOf(const QJsonObject &ref)
{
    if (ref.value(QStringLiteral("kind")).toString() == QLatin1String("tv")
        && ref.value(QStringLiteral("episode")).toInt() > 0)
        return QStringLiteral("tv|%1|%2|%3").arg(plain(ref.value(QStringLiteral("show")).toString()))
            .arg(ref.value(QStringLiteral("season")).toInt()).arg(ref.value(QStringLiteral("episode")).toInt());
    const QString t = plain(ref.value(QStringLiteral("title")).toString());
    return t.isEmpty() ? QString() : QStringLiteral("m|%1|%2").arg(t).arg(ref.value(QStringLiteral("year")).toInt());
}

QString WatchParty::title() const
{
    const QJsonObject r = m_hosting ? m_ref : m_state.value(QStringLiteral("ref")).toObject();
    if (r.isEmpty())
        return QString();
    if (r.value(QStringLiteral("kind")).toString() == QLatin1String("tv") && r.value(QStringLiteral("episode")).toInt() > 0)
        return QStringLiteral("%1 s%2 · e%3 %4").arg(r.value(QStringLiteral("show")).toString())
            .arg(r.value(QStringLiteral("season")).toInt()).arg(r.value(QStringLiteral("episode")).toInt())
            .arg(r.value(QStringLiteral("title")).toString());
    return r.value(QStringLiteral("title")).toString();
}

QStringList WatchParty::members() const
{
    if (m_hosting) {
        QStringList out{m_friends->myName()};
        for (const QString &n : m_memberNames)
            out << n;
        return out;
    }
    return m_names;
}

QVariantList WatchParty::parties() const
{
    QVariantList out;
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    for (auto it = m_open.constBegin(); it != m_open.constEnd(); ++it)
        if (now - it->value(QStringLiteral("seen")).toLongLong() < 60 && it.key() != m_hostId)
            out << *it;
    return out;
}

void WatchParty::setStatus(const QString &s)
{
    m_status = s;
    emit changed();
}

void WatchParty::setVideo(QObject *video)
{
    if (m_video)
        disconnect(m_video, nullptr, this, nullptr);
    m_video = qobject_cast<MpvVideo *>(video);
    if (!m_video)
        return;
    // Host: anything that changes what people see goes out right away.
    connect(m_video, &MpvVideo::playingChanged, this, [this] { if (m_hosting) sendState(); });
    connect(m_video, &MpvVideo::positionChanged, this, [this] {
        if (!m_hosting)
            return;
        const double pos = m_video->position();
        const double predicted = m_lastPos + (m_video->playing() && m_lastPosClock.isValid() ? m_lastPosClock.elapsed() : 0);
        m_lastPos = pos;
        m_lastPosClock.restart();
        if (std::abs(pos - predicted) > 2500)   // a jump: someone skipped
            sendState();
    });
    // Guests: when the video has loaded, get in step straight away.
    connect(m_video, &MpvVideo::durationChanged, this, [this] { if (!m_hostId.isEmpty()) applyState(); });
}

// ---------------- hosting ----------------

void WatchParty::host()
{
    if (active() || !m_friends->online()) {
        if (!m_friends->online())
            setStatus(QStringLiteral("turn on friend sync (settings > friends) to host a watch party"));
        return;
    }
    m_hosting = true;
    m_memberNames.clear();
    m_seq = 0;
    m_by.clear();
    sendOpen();
    m_openTimer.start();
    m_heartbeat.start();
    setStatus(QStringLiteral("hosting a watch party. Friends can join from their jellyfin tab."));
}

void WatchParty::setItem(const QVariant &value)
{
    QVariant v = value;
    if (v.userType() == qMetaTypeId<QJSValue>())
        v = v.value<QJSValue>().toVariant();
    QVariantMap item = v.toMap();
    if (item.value(QStringLiteral("jellyfin")).toBool())
        item.insert(QStringLiteral("server"), m_jellyfin->server());
    if (!m_hosting) {
        // a guest opened it (from the party, or something else by hand: then that's our own business)
        return;
    }
    m_ref = refOf(item);
    m_key = keyOf(m_ref);
    m_lastPos = 0;
    m_lastPosClock.restart();
    qInfo("watch party: now showing \"%s\"", qPrintable(title()));
    sendState();
    sendOpen();
    emit changed();
}

void WatchParty::sendOpen()
{
    if (!m_hosting)
        return;
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("watch-open"));
    o.insert(QStringLiteral("name"), m_friends->myName());
    o.insert(QStringLiteral("title"), title());
    m_friends->sendMessage(o, QStringLiteral("*"));
}

void WatchParty::sendMembers()
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("watch-members"));
    o.insert(QStringLiteral("names"), QJsonArray::fromStringList(members()));
    m_friends->sendMessage(o, QStringLiteral("*"));
    emit changed();
}

void WatchParty::sendState(const QString &to)
{
    if (!m_hosting)
        return;
    QJsonObject s;
    s.insert(QStringLiteral("t"), QStringLiteral("watch-state"));
    s.insert(QStringLiteral("seq"), ++m_seq);
    s.insert(QStringLiteral("ref"), m_ref);
    s.insert(QStringLiteral("key"), m_key);
    const bool loaded = m_video && m_video->duration() > 0;
    s.insert(QStringLiteral("posMs"), loaded ? m_video->position() : 0.0);
    s.insert(QStringLiteral("playing"), loaded && m_video->playing());
    s.insert(QStringLiteral("by"), m_by);
    m_friends->sendMessage(s, to);
}

// ---------------- joining ----------------

void WatchParty::join(const QString &hostId)
{
    if (active() || hostId.isEmpty() || !m_friends->online())
        return;
    m_hostId = hostId;
    m_hostName = m_open.value(hostId).value(QStringLiteral("name")).toString();
    if (m_hostName.isEmpty())
        m_hostName = m_friends->nameOf(hostId);
    m_names.clear();
    m_state = QJsonObject();
    m_openedKey.clear();
    m_findingKey.clear();
    m_missingKey.clear();
    m_speed = 1.0;
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("watch-join"));
    m_friends->sendMessage(o, hostId);
    m_watch.start();
    m_sync.start();
    setStatus(QStringLiteral("joining %1's watch party...").arg(m_hostName));
}

void WatchParty::leave()
{
    if (m_hosting) {
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("watch-close"));
        m_friends->sendMessage(o, QStringLiteral("*"));
        m_hosting = false;
        m_memberNames.clear();
        m_heartbeat.stop();
        m_openTimer.stop();
        m_ref = QJsonObject();
        m_key.clear();
        setStatus(QStringLiteral("you ended the watch party"));
        return;
    }
    if (m_hostId.isEmpty())
        return;
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("watch-leave"));
    m_friends->sendMessage(o, m_hostId);
    endAsGuest(QStringLiteral("you left the watch party"));
}

void WatchParty::endAsGuest(const QString &why)
{
    m_hostId.clear();
    m_names.clear();
    m_state = QJsonObject();
    m_openedKey.clear();
    m_findingKey.clear();
    m_sync.stop();
    m_watch.stop();
    if (m_video && m_speed != 1.0)
        m_video->setSpeed(1.0);
    m_speed = 1.0;
    setStatus(why);
}

void WatchParty::videoClosed()
{
    if (active())
        leave();
}

void WatchParty::control(const QString &action, double posMs)
{
    if (!m_video)
        return;
    if (m_hosting)
        m_by = m_friends->myName();
    // on our own screen right away
    if (action == QLatin1String("play"))
        m_video->play();
    else if (action == QLatin1String("pause"))
        m_video->pause();
    else if (action == QLatin1String("seek"))
        m_video->setPosition(posMs);
    if (m_hosting)
        return;   // playingChanged / the jump sends it
    if (m_hostId.isEmpty())
        return;
    m_ownAction.restart();
    QJsonObject o;
    o.insert(QStringLiteral("t"), QStringLiteral("watch-ctl"));
    o.insert(QStringLiteral("action"), action);
    o.insert(QStringLiteral("posMs"), posMs);
    m_friends->sendMessage(o, m_hostId);
}

double WatchParty::expectedPosition() const
{
    const double pos = m_state.value(QStringLiteral("posMs")).toDouble();
    if (!m_state.value(QStringLiteral("playing")).toBool() || !m_stateClock.isValid())
        return pos;
    return pos + double(m_stateClock.elapsed());
}

void WatchParty::applyState()
{
    if (m_hostId.isEmpty() || m_state.isEmpty())
        return;
    const QString key = m_state.value(QStringLiteral("key")).toString();
    const bool playing = m_state.value(QStringLiteral("playing")).toBool();
    if (key.isEmpty()) {
        setStatus(QStringLiteral("in %1's watch party: waiting for them to pick something").arg(m_hostName));
        return;
    }

    // Something new: find it on our own Jellyfin.
    if (key != m_openedKey) {
        if (key == m_findingKey || key == m_missingKey)
            return;
        m_findingKey = key;
        const QJsonObject ref = m_state.value(QStringLiteral("ref")).toObject();
        setStatus(QStringLiteral("finding %1 on your jellyfin...").arg(title()));
        QPointer<WatchParty> self(this);
        m_jellyfin->findForParty(ref, [self, key](const QVariantMap &item) {
            if (!self || self->m_findingKey != key)
                return;   // left, or the host moved on meanwhile
            self->m_findingKey.clear();
            if (item.isEmpty()) {
                self->m_missingKey = key;
                self->setStatus(QStringLiteral("%1 isn't on your jellyfin. You'll join in when %2 puts on something you have.")
                                    .arg(self->title(), self->m_hostName));
                return;
            }
            self->m_openedKey = key;
            self->m_lastSeek.restart();
            self->setStatus(QStringLiteral("watching with %1").arg(self->m_names.isEmpty() ? self->m_hostName
                                                                   : self->m_names.join(QStringLiteral(", "))));
            emit self->openItem(item, self->expectedPosition(), self->m_state.value(QStringLiteral("playing")).toBool());
        });
        return;
    }

    if (!m_video || m_video->duration() <= 0)
        return;   // still loading: we catch up when it starts
    if (m_ownAction.isValid() && m_ownAction.elapsed() < kOwnActionMs)
        return;   // our own button: wait for the host to pass it on

    if (playing && !m_video->playing())
        m_video->play();
    else if (!playing && m_video->playing())
        m_video->pause();

    const double expected = std::min(expectedPosition(), m_video->duration());
    const double off = m_video->position() - expected;   // > 0: we're ahead
    double speed = 1.0;
    if (std::abs(off) > (playing ? kSeekMs : 1000.0)) {
        if (!m_lastSeek.isValid() || m_lastSeek.elapsed() > kSettleMs) {
            m_video->setPosition(expected + (playing ? 250 : 0));   // a little ahead: it takes a moment to start
            m_lastSeek.restart();
        }
    } else if (playing && std::abs(off) > kNudgeMs) {
        speed = off > 0 ? 1.0 - kNudge : 1.0 + kNudge;
    } else if (playing && m_speed != 1.0 && std::abs(off) > 80) {
        speed = m_speed;   // keep going until we're right on it
    }
    if (speed != m_speed) {
        m_speed = speed;
        m_video->setSpeed(speed);
    }
}

// ---------------- messages ----------------

void WatchParty::onMessage(const QJsonObject &m)
{
    const QString t = m.value(QStringLiteral("t")).toString();
    const QString from = m.value(QStringLiteral("from")).toString();
    if (from.isEmpty() || from == m_friends->myId())
        return;

    if (t == QLatin1String("watch-open")) {
        QVariantMap p;
        p.insert(QStringLiteral("id"), from);
        p.insert(QStringLiteral("name"), m.value(QStringLiteral("name")).toString());
        p.insert(QStringLiteral("title"), m.value(QStringLiteral("title")).toString());
        p.insert(QStringLiteral("seen"), QDateTime::currentSecsSinceEpoch());
        m_open.insert(from, p);
        emit changed();
    } else if (t == QLatin1String("watch-close")) {
        m_open.remove(from);
        if (from == m_hostId) {
            endAsGuest(QStringLiteral("%1 ended the watch party").arg(m_hostName));
            emit closeVideo();
        }
        emit changed();
    } else if (t == QLatin1String("watch-join") && m_hosting) {
        const QString name = m_friends->nameOf(from);
        m_memberNames.insert(from, name.isEmpty() ? QStringLiteral("a friend") : name);
        sendMembers();
        sendState(from);
        setStatus(QStringLiteral("watching with %1").arg(QStringList(m_memberNames.values()).join(QStringLiteral(", "))));
    } else if (t == QLatin1String("watch-leave") && m_hosting) {
        onPeerLeft(from);
    } else if (t == QLatin1String("watch-ctl") && m_hosting && m_memberNames.contains(from) && m_video) {
        // anyone in the party can pause, play or skip
        const QString action = m.value(QStringLiteral("action")).toString();
        m_by = m_memberNames.value(from);
        if (action == QLatin1String("play"))
            m_video->play();
        else if (action == QLatin1String("pause"))
            m_video->pause();
        else if (action == QLatin1String("seek"))
            m_video->setPosition(m.value(QStringLiteral("posMs")).toDouble());
        setStatus(QStringLiteral("%1 %2").arg(m_by, action == QLatin1String("pause") ? QStringLiteral("paused")
                                                   : action == QLatin1String("play") ? QStringLiteral("pressed play")
                                                                                     : QStringLiteral("skipped")));
        // after the player has done it, so everyone gets the new spot
        QTimer::singleShot(500, this, [this] { sendState(); });
    } else if (t == QLatin1String("watch-members") && from == m_hostId) {
        m_names.clear();
        for (const QJsonValue &v : m.value(QStringLiteral("names")).toArray())
            m_names << v.toString();
        emit changed();
    } else if (t == QLatin1String("watch-state") && from == m_hostId) {
        if (m.value(QStringLiteral("seq")).toInt() < m_state.value(QStringLiteral("seq")).toInt())
            return;   // an older one that arrived late
        const bool had = !m_state.isEmpty();
        const bool wasPlaying = m_state.value(QStringLiteral("playing")).toBool();
        const QString by = m.value(QStringLiteral("by")).toString();
        m_state = m;
        m_stateClock.restart();
        m_watch.start();
        if (had && wasPlaying != m.value(QStringLiteral("playing")).toBool() && !by.isEmpty()
            && by != m_friends->myName() && m_openedKey == m.value(QStringLiteral("key")).toString())
            setStatus(QStringLiteral("%1 %2").arg(by, m.value(QStringLiteral("playing")).toBool()
                                                      ? QStringLiteral("pressed play") : QStringLiteral("paused")));
        applyState();
        emit changed();
    }
}

void WatchParty::onPeerLeft(const QString &id)
{
    if (m_hosting && m_memberNames.remove(id)) {
        sendMembers();
        setStatus(m_memberNames.isEmpty() ? QStringLiteral("hosting a watch party. Nobody's watching yet.")
                                          : QStringLiteral("watching with %1").arg(QStringList(m_memberNames.values()).join(QStringLiteral(", "))));
    }
    if (m_open.remove(id))
        emit changed();
    if (id == m_hostId) {
        endAsGuest(QStringLiteral("%1 left, so the watch party ended").arg(m_hostName));
        emit closeVideo();
    }
}
