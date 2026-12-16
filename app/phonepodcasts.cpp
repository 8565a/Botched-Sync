// zunesync — your phone's podcasts, kept in step with this computer. See phonepodcasts.h.
// License: GPL-3.0-or-later
#include "phonepodcasts.h"

#include "friendsync.h"
#include "podcasts.h"
#include "wallet.h"

#include <QCryptographicHash>
#include <QJsonArray>
#include <QJsonDocument>

namespace {
constexpr int kPlayedPerShow = 1000;    // played episodes sent per show (newest first)

QJsonObject message(const char *t)
{
    QJsonObject o;
    o.insert(QStringLiteral("t"), QLatin1String(t));
    return o;
}
}

PhonePodcasts::PhonePodcasts(FriendSync *friends, Podcasts *podcasts, Wallet *wallet, QObject *parent)
    : QObject(parent), m_friends(friends), m_podcasts(podcasts), m_wallet(wallet)
{
    connect(m_friends, &FriendSync::podMessage, this, &PhonePodcasts::onMessage);
    connect(m_friends, &FriendSync::peerLeft, this, [this](const QString &id) { m_phones.remove(id); });
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(4000);
    connect(&m_debounce, &QTimer::timeout, this, &PhonePodcasts::pushChanges);
    connect(m_podcasts, &Podcasts::changed, this, [this] {
        if (!m_phones.isEmpty())
            m_debounce.start();
    });
    connect(m_podcasts, &Podcasts::positionSaved, this, [this](const QString &, const QString &guid, double ms, qint64 at) {
        QJsonObject o = message("pod-pos");
        o.insert(QStringLiteral("guid"), guid);
        o.insert(QStringLiteral("ms"), ms);
        o.insert(QStringLiteral("at"), double(at));
        for (const QString &p : std::as_const(m_phones))
            if (m_friends->isOnline(p))
                m_friends->sendMessage(o, p);
    });
    connect(m_wallet, &Wallet::boostFinished, this, [this](bool ok, const QString &message) {
        if (m_boostFor.isEmpty())
            return;   // a boost from this computer
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("pod-boosted"));
        o.insert(QStringLiteral("ok"), ok);
        o.insert(QStringLiteral("message"), message);
        m_friends->sendMessage(o, m_boostFor);
        m_boostFor.clear();
    });
}

void PhonePodcasts::onMessage(const QJsonObject &m)
{
    const QString from = m.value(QStringLiteral("from")).toString();
    // Only your own phone: a phone in the group, paired with this computer.
    if (from.isEmpty() || !m_friends->isPhone(from)
        || m.value(QStringLiteral("owner")).toString() != m_friends->myId())
        return;
    const QString t = m.value(QStringLiteral("t")).toString();
    const QString feed = m.value(QStringLiteral("feed")).toString();

    if (t == QLatin1String("pod-get")) {
        m_phones.insert(from);
        const QJsonObject subs = subsMessage();
        m_sent = QCryptographicHash::hash(QJsonDocument(subs).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1);
        m_friends->sendMessage(subs, from);
    } else if (t == QLatin1String("pod-position")) {
        m_podcasts->setPositionFrom(m.value(QStringLiteral("guid")).toString(), m.value(QStringLiteral("ms")).toDouble(),
                                    qint64(m.value(QStringLiteral("at")).toDouble()));
    } else if (t == QLatin1String("pod-played")) {
        QStringList guids;
        for (const QJsonValue &v : m.value(QStringLiteral("guids")).toArray())
            guids << v.toString();
        const bool played = m.value(QStringLiteral("played")).toBool(true);
        m_podcasts->setPlayed(feed, guids, played);
        if (played)
            m_podcasts->deleteDownloads(feed, guids);   // listened to on the phone: no need to keep it here
    } else if (t == QLatin1String("pod-subscribe")) {
        if (feed.startsWith(QLatin1String("http")))
            m_podcasts->subscribe(feed);
    } else if (t == QLatin1String("pod-unsubscribe")) {
        m_podcasts->unsubscribe(feed);
    } else if (t == QLatin1String("pod-boost")) {
        const QVariantMap ep = episode(feed, m.value(QStringLiteral("guid")).toString());
        const int sats = m.value(QStringLiteral("sats")).toInt();
        QString problem;
        if (ep.isEmpty())
            problem = QStringLiteral("that episode isn't in this computer's list any more");
        else if (!m_wallet->connected())
            problem = QStringLiteral("no wallet is connected in Botched Sync on the computer (settings > podcasts)");
        else if (sats <= 0)
            problem = QStringLiteral("no amount");
        if (!problem.isEmpty()) {
            QJsonObject o;
            o.insert(QStringLiteral("t"), QStringLiteral("pod-boosted"));
            o.insert(QStringLiteral("ok"), false);
            o.insert(QStringLiteral("message"), problem);
            m_friends->sendMessage(o, from);
            return;
        }
        m_boostFor = from;
        m_wallet->boost(ep, sats, m.value(QStringLiteral("message")).toString(),
                        m.value(QStringLiteral("posSec")).toDouble(-1));
    } else if (t == QLatin1String("pod-stream")) {
        const int minutes = qBound(0, m.value(QStringLiteral("minutes")).toInt(), 30);
        const QVariantMap ep = episode(feed, m.value(QStringLiteral("guid")).toString());
        if (minutes > 0 && !ep.isEmpty() && m_wallet->connected() && m_wallet->streamRate() > 0)
            m_wallet->stream(ep, minutes * m_wallet->streamRate());
    }
}

QVariantMap PhonePodcasts::episode(const QString &feed, const QString &guid) const
{
    for (const QVariant &v : m_podcasts->episodes(feed)) {
        const QVariantMap e = v.toMap();
        if (e.value(QStringLiteral("guid")).toString() == guid)
            return e;
    }
    return {};
}

QJsonObject PhonePodcasts::subsMessage() const
{
    QJsonArray shows;
    for (const QVariant &v : m_podcasts->shows()) {
        const QVariantMap sh = v.toMap();
        QJsonObject o;
        o.insert(QStringLiteral("feed"), sh.value(QStringLiteral("feedUrl")).toString());
        o.insert(QStringLiteral("title"), sh.value(QStringLiteral("title")).toString());
        o.insert(QStringLiteral("image"), sh.value(QStringLiteral("image")).toString());
        shows.append(o);
    }
    QJsonObject played;
    const auto pg = m_podcasts->playedGuids(kPlayedPerShow);
    for (auto it = pg.cbegin(); it != pg.cend(); ++it)
        played.insert(it.key(), QJsonArray::fromStringList(it.value()));
    QJsonObject positions;
    const auto pos = m_podcasts->positions();
    for (auto it = pos.cbegin(); it != pos.cend(); ++it)
        positions.insert(it.key(), QJsonArray{it->first, double(it->second)});
    QJsonObject m = message("pod-subs");
    m.insert(QStringLiteral("shows"), shows);
    m.insert(QStringLiteral("played"), played);
    m.insert(QStringLiteral("positions"), positions);
    return m;
}

void PhonePodcasts::pushChanges()
{
    QStringList phones;
    for (const QString &id : std::as_const(m_phones))
        if (m_friends->isOnline(id))
            phones << id;
    if (phones.isEmpty())
        return;
    const QJsonObject subs = subsMessage();
    const QByteArray h = QCryptographicHash::hash(QJsonDocument(subs).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1);
    if (h == m_sent)
        return;
    m_sent = h;
    for (const QString &p : phones)
        m_friends->sendMessage(subs, p);
}
