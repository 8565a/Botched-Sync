// zunesync — your phone's podcasts, kept in step with this computer.
//
// The Botched Sync phone app has a podcasts tab that shows this computer's
// subscriptions. It talks to this computer only (messages carry owner = this
// computer's id, from the pairing code), through the same relay as friend sync:
//
//   phone -> computer
//     pod-get {owner}                         send me every show
//     pod-played {owner, feed, guids, played} mark played (played ones lose their download here too)
//     pod-subscribe {owner, feed} / pod-unsubscribe {owner, feed}
//     pod-boost {owner, feed, guid, sats, message, posSec}   paid by this computer's wallet
//     pod-stream {owner, feed, guid, minutes}  value for value: minutes listened × your sats-a-minute
//   computer -> phone
//     pod-show {feed, title, author, image, funding, persons, value, podcastGuid, episodes:[…]}
//     pod-gone {feed}        unsubscribed here
//     pod-done {feeds:[…]}   the full list was sent (anything else the phone has is gone)
//     pod-boosted {ok, message}
//
// Shows are sent again whenever they change here (played on the Zune, a new episode...).
// License: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QTimer>

class FriendSync;
class Podcasts;
class Wallet;

class PhonePodcasts : public QObject
{
    Q_OBJECT
public:
    PhonePodcasts(FriendSync *friends, Podcasts *podcasts, Wallet *wallet, QObject *parent = nullptr);

private:
    void onMessage(const QJsonObject &m);
    QJsonObject showMessage(const QVariantMap &show) const;
    void sendAll(const QString &phone);
    void pushChanges();   // shows that changed since they were last sent, to every phone of yours online
    QVariantMap episode(const QString &feed, const QString &guid) const;

    FriendSync *m_friends;
    Podcasts *m_podcasts;
    Wallet *m_wallet;
    QSet<QString> m_phones;              // your phones that asked for the list (ids)
    QHash<QString, QByteArray> m_sent;   // feed -> hash of what was last sent
    QTimer m_debounce;
    QString m_boostFor;                  // phone waiting to hear how its boost went
};
