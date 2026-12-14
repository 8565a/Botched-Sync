// Botched Sync — listen party: friends in your friend-sync group listen to the
// same music at the same time, each on their own computer.
//
// One person hosts: what they play (song, position, playing or paused) goes
// to everyone who joined, every few seconds and right away on any change.
// Guests play their own copy of the song if they have it; otherwise the host
// sends it over the relay (into a cache, not into their collection) and they
// join in at the right spot. The host controls the music.
//
// Messages (over the friend-sync relay, all "party-…"):
//   party-open   {name, title, artist}           host -> everyone, every 20 s while hosting
//   party-close  {}                              host -> everyone
//   party-join / party-leave                     guest -> host
//   party-members{host, names}                   host -> everyone
//   party-state  {host, seq, key, title, artist, album, durMs, posMs, playing}
//   party-want   {k}                             guest -> host: send me this song
//   party-file   {k, size, ext, img?}, party-chunk {k, d (base64)}, party-end {k, sha256}
// License: GPL-3.0-or-later
#pragma once

#include <QCryptographicHash>
#include <QElapsedTimer>
#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QObject>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>

class FriendSync;
class Player;

class ListenParty : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool active READ active NOTIFY changed)          // hosting or joined
    Q_PROPERTY(bool hosting READ hosting NOTIFY changed)
    Q_PROPERTY(QString hostName READ hostName NOTIFY changed)
    Q_PROPERTY(QStringList members READ members NOTIFY changed) // names of everyone listening
    Q_PROPERTY(QString status READ status NOTIFY changed)
    Q_PROPERTY(QVariantList parties READ parties NOTIFY changed) // open parties: {id, name, title, artist}

public:
    ListenParty(FriendSync *friends, Player *player, QObject *parent = nullptr);

    bool active() const { return m_hosting || !m_hostId.isEmpty(); }
    bool hosting() const { return m_hosting; }
    QString hostName() const { return m_hostName; }
    QStringList members() const;
    QString status() const { return m_status; }
    QVariantList parties() const;

    Q_INVOKABLE void start();                       // host one
    Q_INVOKABLE void join(const QString &hostId);
    Q_INVOKABLE void leave();                       // guests leave; the host ends it
    // The host's app tells us what's playing (the QML nowPlaying item).
    // Takes a QVariant (not QVariantMap): some Qt 6 versions refuse to turn a JS object
    // into a QVariantMap argument ("Passing incompatible arguments to C++ functions").
    Q_INVOKABLE void setNowPlaying(const QVariant &item);
private:
    QString m_filledFor;   // player source we last worked the song out for
public:

signals:
    void changed();
    // Guests: play this song now (QML puts it in the queue), from posMs.
    void startTrack(const QVariantMap &item, double posMs, bool playing);

private:
    void onMessage(const QJsonObject &m);
    void onPeerLeft(const QString &id);
    void setStatus(const QString &s);
    // host
    void sendState(const QString &to = QStringLiteral("*"));
    void sendOpen();
    void sendMembers();
    void startUpload(const QString &peer, const QString &key);
    void pumpUpload();
    // guest
    void applyState();
    void askForSong();
    bool askNextSource();                     // the host couldn't send it: try a friend who has it
    void finishSong(bool ok, const QString &why = QString());
    QString cachePath(const QString &key, const QString &ext) const;
    QString cachedSong(const QString &key) const;
    double expectedPosition() const;

    FriendSync *m_friends;
    Player *m_player;
    QString m_status;

    // hosting
    bool m_hosting = false;
    QHash<QString, QString> m_memberNames;   // id -> name
    QVariantMap m_now;                       // what's playing (from QML)
    QString m_nowKey;
    QHash<QString, QString> m_pathByKey;     // recent songs we can send
    int m_seq = 0;
    double m_lastPos = 0;
    QElapsedTimer m_lastPosClock;
    QTimer m_heartbeat, m_openTimer, m_upTimer;
    struct Upload { QString peer, key, path; };
    QList<Upload> m_uploads;
    QFile m_upFile;
    Upload m_up;
    QCryptographicHash m_upHash{QCryptographicHash::Sha256};

    // joined
    QString m_hostId, m_hostName;
    QStringList m_names;                     // from party-members
    QJsonObject m_state;                     // last party-state
    QElapsedTimer m_stateClock;              // since it arrived
    QString m_playingKey;                    // what we've started locally
    QString m_wantKey;                       // being fetched
    QString m_wantFrom;                      // from whom (the host, or a friend who has it)
    QSet<QString> m_tried;                   // who couldn't send it
    QTimer m_srcWait;                        // no answer from them: try someone else
    QFile m_dlFile;
    QString m_dlFinal, m_dlImg;
    QCryptographicHash m_dlHash{QCryptographicHash::Sha256};
    qint64 m_dlSize = 0, m_dlGot = 0;
    QTimer m_watch;                          // host gone quiet

    // open parties others are hosting: id -> {name, title, artist, seen}
    QHash<QString, QVariantMap> m_open;
};
