// zunesync — your phone's podcasts, kept in step with this computer.
//
// The Botched Sync phone app has a podcasts tab. The phone reads each podcast's RSS
// feed itself (episodes, notes, chapters, transcripts...); this computer tells it which
// shows you follow and keeps playback in step: which episodes are played and where you
// stopped in each. It talks to this computer only (messages carry owner = this
// computer's id, from the pairing code), through the same relay as friend sync:
//
//   phone -> computer
//     pod-get {owner}                         send me your shows, played episodes and spots
//     pod-played {owner, feed, guids, played} mark played (played ones lose their download here too)
//     pod-position {owner, feed, guid, ms, at} where you stopped (the newest "at" wins)
//     pod-subscribe {owner, feed} / pod-unsubscribe {owner, feed}
//     pod-boost {owner, feed, guid, sats, message, posSec}   paid by this computer's wallet
//     pod-stream {owner, feed, guid, minutes}  value for value: minutes listened × your sats-a-minute
//   computer -> phone
//     pod-subs {shows:[{feed, title, image}], played:{feed:[guids]}, positions:{guid:[ms, at]}}
//              on asking, and again whenever any of it changes here
//     pod-pos {guid, ms, at}   you stopped somewhere while listening on this computer
//     pod-boosted {ok, message}
//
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
    QJsonObject subsMessage() const;
    void pushChanges();   // the list again, to every phone of yours online, if it changed
    QVariantMap episode(const QString &feed, const QString &guid) const;

    FriendSync *m_friends;
    Podcasts *m_podcasts;
    Wallet *m_wallet;
    QSet<QString> m_phones;              // your phones that asked for the list (ids)
    QByteArray m_sent;                   // hash of the list last sent
    QTimer m_debounce;
    QString m_boostFor;                  // phone waiting to hear how its boost went
};
