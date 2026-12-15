// zunesync — your phone's podcasts, kept in step with this computer. See phonepodcasts.h.
// License: GPL-3.0-or-later
#include "phonepodcasts.h"

#include "friendsync.h"
#include "podcasts.h"
#include "wallet.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QRegularExpression>

namespace {
constexpr int kEpisodesPerShow = 40;     // newest; older ones stay on the computer
constexpr int kNotesChars = 4000;        // show notes are cut here (the phone shows them as text)

QString notes(const QString &html)
{
    return html.left(kNotesChars * 2);   // the phone strips the tags; much of the length is markup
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
        sendAll(from);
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

QJsonObject PhonePodcasts::showMessage(const QVariantMap &show) const
{
    const QString feed = show.value(QStringLiteral("feedUrl")).toString();
    const QVariantList eps = m_podcasts->episodes(feed);
    QJsonArray episodes;
    QJsonArray funding, persons, value;
    QString podcastGuid;
    for (int i = 0; i < eps.size() && i < kEpisodesPerShow; ++i) {
        const QVariantMap e = eps.at(i).toMap();
        if (i == 0) {
            funding = QJsonArray::fromVariantList(e.value(QStringLiteral("funding")).toList());
            podcastGuid = e.value(QStringLiteral("podcastGuid")).toString();
        }
        const QDateTime date = QDateTime::fromString(e.value(QStringLiteral("dateStamp")).toString(),
                                                     QStringLiteral("yyyyMMdd'T'HHmmss'Z'"));
        QJsonObject o;
        o.insert(QStringLiteral("guid"), e.value(QStringLiteral("guid")).toString());
        o.insert(QStringLiteral("title"), e.value(QStringLiteral("title")).toString());
        o.insert(QStringLiteral("url"), e.value(QStringLiteral("sourceUrl")).toString());   // the feed's address, never a local file
        o.insert(QStringLiteral("date"), date.isValid() ? double(QDateTime(date.date(), date.time(), Qt::UTC).toMSecsSinceEpoch()) : 0.0);
        o.insert(QStringLiteral("ms"), e.value(QStringLiteral("ms")).toDouble());
        o.insert(QStringLiteral("played"), e.value(QStringLiteral("played")).toBool());
        o.insert(QStringLiteral("image"), e.value(QStringLiteral("art")).toString());
        o.insert(QStringLiteral("notes"), notes(e.value(QStringLiteral("description")).toString()));
        o.insert(QStringLiteral("chaptersUrl"), e.value(QStringLiteral("chaptersUrl")).toString());
        o.insert(QStringLiteral("transcriptUrl"), e.value(QStringLiteral("transcriptUrl")).toString());
        o.insert(QStringLiteral("transcriptType"), e.value(QStringLiteral("transcriptType")).toString());
        o.insert(QStringLiteral("season"), e.value(QStringLiteral("season")).toInt());
        o.insert(QStringLiteral("number"), e.value(QStringLiteral("number")).toInt());
        o.insert(QStringLiteral("persons"), QJsonArray::fromVariantList(e.value(QStringLiteral("persons")).toList()));
        o.insert(QStringLiteral("value"), QJsonArray::fromVariantList(e.value(QStringLiteral("value")).toList()));
        episodes.append(o);
    }
    QJsonObject m;
    m.insert(QStringLiteral("t"), QStringLiteral("pod-show"));
    m.insert(QStringLiteral("feed"), feed);
    m.insert(QStringLiteral("title"), show.value(QStringLiteral("title")).toString());
    m.insert(QStringLiteral("author"), show.value(QStringLiteral("author")).toString());
    m.insert(QStringLiteral("image"), show.value(QStringLiteral("image")).toString());
    m.insert(QStringLiteral("funding"), funding);
    m.insert(QStringLiteral("podcastGuid"), podcastGuid);
    m.insert(QStringLiteral("episodes"), episodes);
    return m;
}

void PhonePodcasts::sendAll(const QString &phone)
{
    QJsonArray feeds;
    for (const QVariant &v : m_podcasts->shows()) {
        const QJsonObject m = showMessage(v.toMap());
        const QString feed = m.value(QStringLiteral("feed")).toString();
        m_sent.insert(feed, QCryptographicHash::hash(QJsonDocument(m).toJson(QJsonDocument::Compact),
                                                     QCryptographicHash::Sha1));
        m_friends->sendMessage(m, phone);
        feeds.append(feed);
    }
    QJsonObject done;
    done.insert(QStringLiteral("t"), QStringLiteral("pod-done"));
    done.insert(QStringLiteral("feeds"), feeds);
    m_friends->sendMessage(done, phone);
}

void PhonePodcasts::pushChanges()
{
    QStringList phones;
    for (const QString &id : std::as_const(m_phones))
        if (m_friends->isOnline(id))
            phones << id;
    if (phones.isEmpty())
        return;
    QSet<QString> still;
    for (const QVariant &v : m_podcasts->shows()) {
        const QJsonObject m = showMessage(v.toMap());
        const QString feed = m.value(QStringLiteral("feed")).toString();
        still.insert(feed);
        const QByteArray h = QCryptographicHash::hash(QJsonDocument(m).toJson(QJsonDocument::Compact),
                                                      QCryptographicHash::Sha1);
        if (m_sent.value(feed) == h)
            continue;
        m_sent.insert(feed, h);
        for (const QString &p : phones)
            m_friends->sendMessage(m, p);
    }
    for (auto it = m_sent.begin(); it != m_sent.end();) {
        if (still.contains(it.key())) {
            ++it;
            continue;
        }
        QJsonObject gone;
        gone.insert(QStringLiteral("t"), QStringLiteral("pod-gone"));
        gone.insert(QStringLiteral("feed"), it.key());
        for (const QString &p : phones)
            m_friends->sendMessage(gone, p);
        it = m_sent.erase(it);
    }
}
