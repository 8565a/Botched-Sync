// Botched Sync — watch party: friends in your friend-sync group watch the same
// movie or episode at the same time, each in their own Botched Sync.
//
// Nobody's video goes over the relay. Each person streams it from Jellyfin with
// their own sign-in: friends on the same server open the very same item, friends
// on another server get it matched by name (movie title + year, or show +
// season + episode). Jellyfin sign-ins and stream links never leave this computer.
//
// The host keeps the clock: where the video is and whether it's playing goes to
// everyone every 3 seconds and right away on any change. Anyone can pause, play
// or skip: a guest's button works on their own screen right away and goes to the
// host, who passes it on to everyone. Guests stay in step by nudging their speed
// a little (small drift, so nothing jumps) and only skip when far off. Someone
// still loading doesn't hold everyone else up; they catch up when it starts.
//
// Messages (over the friend-sync relay, all "watch-…"):
//   watch-open    {name, title}                     host -> everyone, every 20 s while hosting
//   watch-close   {}                                host -> everyone
//   watch-join / watch-leave                        guest -> host
//   watch-members {names}                           host -> everyone
//   watch-state   {seq, ref, key, posMs, playing, by}  host -> everyone (or one who just joined)
//   watch-ctl     {action: play|pause|seek, posMs}  guest -> host
// ref: {server, id, kind: movie|tv|other, title, year, show, season, episode}
// License: GPL-3.0-or-later
#pragma once

#include <QElapsedTimer>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QPointer>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class FriendSync;
class Jellyfin;
class MpvVideo;

class WatchParty : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)          // hosting or joined
    Q_PROPERTY(bool hosting READ hosting NOTIFY changed)
    Q_PROPERTY(QString hostName READ hostName NOTIFY changed)
    Q_PROPERTY(QStringList members READ members NOTIFY changed) // everyone watching
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QString title READ title NOTIFY changed)         // what's on
    Q_PROPERTY(QVariantList parties READ parties NOTIFY changed) // open ones: {id, name, title}

public:
    WatchParty(FriendSync *friends, Jellyfin *jellyfin, QObject *parent = nullptr);

    bool active() const { return m_hosting || !m_hostId.isEmpty(); }
    bool hosting() const { return m_hosting; }
    QString hostName() const { return m_hostName; }
    QStringList members() const;
    QString status() const { return m_status; }
    QString title() const;
    QVariantList parties() const;

    // The player in the video view (once, at start-up).
    Q_INVOKABLE void setVideo(QObject *video);
    // Host one: with what's playing now, or the next thing opened.
    Q_INVOKABLE void host();
    Q_INVOKABLE void join(const QString &hostId);
    Q_INVOKABLE void leave();                         // guests leave; the host ends it
    // The video view opened something (QML item map). Host: announce it.
    Q_INVOKABLE void setItem(const QVariant &item);
    // Guests: your own pause / play / skip (seek to posMs). Done here right away
    // and sent to the host, who passes it on to everyone.
    Q_INVOKABLE void control(const QString &action, double posMs);
    // The video view was closed: the host ends the party, a guest leaves it.
    Q_INVOKABLE void videoClosed();

signals:
    void changed();
    // Guests: open this (a Jellyfin item map) at posMs.
    void openItem(const QVariantMap &item, double posMs, bool playing);
    // Guests: the party is over, close the video.
    void closeVideo();

private:
    void onMessage(const QJsonObject &m);
    void onPeerLeft(const QString &id);
    void setStatus(const QString &s);
    void endAsGuest(const QString &why);
    // host
    void sendOpen();
    void sendMembers();
    void sendState(const QString &to = QStringLiteral("*"));
    // guest
    void applyState();
    double expectedPosition() const;

    static QJsonObject refOf(const QVariantMap &item);
    static QString keyOf(const QJsonObject &ref);

    FriendSync *m_friends;
    Jellyfin *m_jellyfin;
    QPointer<MpvVideo> m_video;
    QString m_status;

    // hosting
    bool m_hosting = false;
    QHash<QString, QString> m_memberNames;   // id -> name
    QJsonObject m_ref;                       // what's on
    QString m_key;
    QString m_by;                            // who last paused/played/skipped
    int m_seq = 0;
    double m_lastPos = 0;
    QElapsedTimer m_lastPosClock;
    QTimer m_heartbeat, m_openTimer;

    // joined
    QString m_hostId, m_hostName;
    QStringList m_names;
    QJsonObject m_state;                     // last watch-state
    QElapsedTimer m_stateClock;              // since it arrived
    QString m_openedKey;                     // what we've opened here
    QString m_findingKey, m_missingKey;      // being looked up / not found on our Jellyfin
    QElapsedTimer m_lastSeek, m_ownAction;   // our own correction / our own button
    double m_speed = 1.0;
    QTimer m_sync;                           // keeps us in step between messages
    QTimer m_watch;                          // host gone quiet

    // open parties others are hosting: id -> {id, name, title, seen}
    QHash<QString, QVariantMap> m_open;
};
