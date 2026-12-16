// zunesync — friend music sync through a relay server (server/botched_relay.py).
//
// Everyone in a group (same server + group code) tells the others which songs
// they have. Each copy then fetches the songs it's missing, one at a time, from
// whichever friend has them and is online, into <music>/From Friends/<name>/.
// Per friend you choose: everything, only what I pick (albums or songs), or off.
// Nothing is ever deleted because a friend deleted it: the library only grows.
// Audiobooks are shared as a list too, but only come over when you ask for a
// book (Friends > a friend > audiobooks), into <audiobooks>/From Friends/<name>/.
// License: GPL-3.0-or-later
#pragma once

#include <QCryptographicHash>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <functional>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QTimer>
#include <QVariantList>
#include <QVector>
#include <QWebSocket>

class Library;

class FriendSync : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool enabled READ enabled NOTIFY settingsChanged)
    Q_PROPERTY(QString server READ server NOTIFY settingsChanged)
    Q_PROPERTY(QString password READ password NOTIFY settingsChanged)
    Q_PROPERTY(QString group READ group NOTIFY settingsChanged)
    Q_PROPERTY(QString myName READ myName NOTIFY settingsChanged)
    Q_PROPERTY(bool online READ online NOTIFY stateChanged)
    Q_PROPERTY(QString status READ status NOTIFY stateChanged)
    Q_PROPERTY(int revision READ revision NOTIFY friendsChanged)
    Q_PROPERTY(QString myPicture READ myPicture NOTIFY settingsChanged)   // url, "" = none
    Q_PROPERTY(QString matrixId READ matrixId NOTIFY settingsChanged)     // @you:server, "" = none
    // Album requests (kept by the relay, sorted: most +1s first): [{ id, kind ("album"|"artist"), artist, album,
    // text, either, by, at, plus: [names], picture (artist requests), status ("open"|"found"), foundIn, foundAs }]
    Q_PROPERTY(QVariantList requests READ requests NOTIFY requestsChanged)
    // Goes up when a friend's album cover arrives (albumCover() has something new).
    Q_PROPERTY(int coverRev READ coverRev NOTIFY coversChanged)

public:
    FriendSync(Library *library, QObject *parent = nullptr);

    bool enabled() const { return m_enabled; }
    QString server() const { return m_server; }
    QString password() const { return m_password; }
    QString group() const { return m_group; }
    QString myName() const { return m_name; }
    bool online() const { return m_online; }
    QString status() const { return m_status; }
    int revision() const { return m_revision; }
    QString myPicture() const;
    QString matrixId() const { return m_matrix; }
    QVariantList requests() const { return m_requests; }
    int coverRev() const { return m_coverRev; }
    // A friend's album cover (file URL): yours if you have the album, else one they sent
    // (small, cached). "" while it's being asked for: coverRev goes up when it lands.
    Q_INVOKABLE QString albumCover(const QString &friendId, const QString &albumKey);
    // "Album by Artist", "Artist - Album" or "Album". Answer comes back as requestResult().
    Q_INVOKABLE void addRequest(const QString &text);
    Q_INVOKABLE void closeRequest(int id);
    // +1 someone's request (on = false takes it back). Most +1s go to the top of the list.
    Q_INVOKABLE void plusOne(int id, bool on = true);
    // Your picture for the group: cropped square, 160 px. Returns false if it isn't an image.
    Q_INVOKABLE bool setMyPicture(const QUrl &file);
    Q_INVOKABLE void clearMyPicture();

    // Save the settings and (re)connect. server: wss://host or ws://host:port
    Q_INVOKABLE void configure(bool enabled, const QString &server, const QString &password,
                               const QString &group, const QString &name, const QString &matrixId = QString());
    Q_INVOKABLE QString newGroupCode() const;
    // A QR code (data: URL of a PNG) the Botched Sync phone app scans to join this group.
    Q_INVOKABLE QString pairingCode() const;

    // [{ id, name, picture, online, mode ("all" | "picked" | "off"), songs, missing, wanted }]
    Q_INVOKABLE QVariantList friends() const;
    Q_INVOKABLE void setMode(const QString &id, const QString &mode);
    Q_INVOKABLE void forgetFriend(const QString &id);
    // A friend's albums: [{ key, artist, album, songs, have, picked }]
    Q_INVOKABLE QVariantList friendAlbums(const QString &id) const;
    // Songs on one album: song maps + { key, status }. albumKey "" = all songs (the ones
    // you don't have first), "missing" = only the songs you don't have.
    Q_INVOKABLE QVariantList friendSongs(const QString &id, const QString &albumKey) const;
    Q_INVOKABLE void pickAlbums(const QString &id, const QStringList &albumKeys, bool on);
    Q_INVOKABLE void pickSongs(const QString &id, const QStringList &songKeys, bool on);
    // A friend's audiobooks: [{ key, author, book, parts, have, wanted, size, ms, status }]
    // status: "have" (all parts here), "getting", "waiting" (asked for, they're offline) or "".
    Q_INVOKABLE QVariantList friendBooks(const QString &id) const;
    // Ask for whole books (on = false stops asking). Parts you already have are skipped.
    Q_INVOKABLE void getBooks(const QString &id, const QStringList &bookKeys, bool on);

    // ---- for the listen party (listenparty.cpp), which rides the same connection ----
    void sendMessage(const QJsonObject &o, const QString &to) { sendJson(o, to); }
    QString myId() const { return m_myId; }
    QString nameOf(const QString &id) const { return m_friends.value(id).name; }
    bool isPhone(const QString &id) const { return m_friends.value(id).phone; }
    // Files other than songs a peer may fetch with "want" (your phone's audiobooks):
    // given who asks and the key, the file's path, or "" when they may not have it.
    void setExtraFiles(std::function<QString(const QString &peer, const QString &key)> lookup) { m_extraFiles = std::move(lookup); }
    bool isOnline(const QString &id) const { return m_friends.value(id).online; }
    // Phones in the group that are online right now (their ids).
    QStringList onlinePhones() const;
    QString localPath(const QString &key) const { return m_localByKey.value(key); }
    QString localArt(const QString &key) const { return m_localArt.value(key); }
    bool canSend() const;   // room in the send buffer (big transfers wait for it)
    // Online friends (not phones) whose song list has this song.
    QStringList peersWithSong(const QString &key) const;
    // The song in your collection at this file: { key, title, artist, album }, or empty.
    QVariantMap songAt(const QString &path) const;
    static QString keyOf(const QString &artist, const QString &album, const QString &title);

signals:
    void partyMessage(const QJsonObject &message);   // "party-…" messages
    void watchMessage(const QJsonObject &message);   // "watch-…" messages (watchparty.cpp)
    void podMessage(const QJsonObject &message);     // "pod-…" messages from your phone (phonepodcasts.cpp)
    void bookMessage(const QJsonObject &message);    // "book-…" messages from your phone (phonebooks.cpp)
    void peerLeft(const QString &id);
    void settingsChanged();
    void stateChanged();
    void friendsChanged();
    void requestsChanged();
    void requestResult(const QString &message, bool collected);
    void coversChanged();

private:
    // A song, or (book = true) an audiobook part: artist = author, album = book, track = part number.
    struct Entry { QString key, artist, albumArtist, album, title, ext, genre; int track = 0, year = 0; qint64 ms = 0, size = 0; bool book = false; };
    struct Remote {
        QString id, name, matrix, mode = QStringLiteral("all");
        bool online = false;
        bool phone = false;                    // the Botched Sync phone app: streams, shares nothing
        QVector<Entry> songs;
        QHash<QString, int> byKey;
        QSet<QString> albums, picks;           // picked albums (album keys) and songs (song keys)
        QSet<QString> skipAlbums, skipSongs;   // ones you said no to
        QVector<Entry> books;                  // their audiobook parts
        QSet<QString> wantBooks;               // book keys you asked for
    };
    struct Upload { QString peer, key, path; };

    void connectNow();
    void dropConnection(const QString &why);
    void sendJson(const QJsonObject &o, const QString &to = QStringLiteral("*"));
    void onText(const QString &text);
    void onBinary(const QByteArray &data);
    void sendIndex(const QString &to);
    void sendProfile(const QString &to);
    void sendCatalog();
    void rebuildLocal();
    bool wanted(const Remote &r, const Entry &e) const;
    bool deletedHere(const Entry &e) const;   // a song you deleted from your collection
    // You have this song: the same file key, one that came from a friend, or the same
    // song (title + artist) on any album in your collection.
    bool haveSong(const Entry &e) const;
    void scheduleNext();
    void finishDownload(bool ok, const QString &why);
    void pumpUpload();
    void startNextUpload();
    void setStatus(const QString &s);
    void bump();
    void loadState();
    void saveState() const;
    void saveIndex(const Remote &r) const;
    QString destinationFor(const Remote &r, const Entry &e) const;
    static QString albumKey(const Entry &e);
    static QString bookKey(const Entry &e);
    void sendBooks(const QString &to);

    Library *m_library;
    QPointer<QWebSocket> m_ws;
    QTimer m_reconnect, m_indexTimer, m_rescanTimer, m_watchdog, m_pump;
    int m_backoff = 5;

    bool m_enabled = false, m_online = false;
    QString m_server, m_password, m_group, m_name, m_myId, m_status, m_matrix;
    QVariantList m_requests;
    int m_revision = 0;

    QHash<QString, Remote> m_friends;          // by id
    QHash<QString, QString> m_localByKey;      // our songs: key -> path
    QHash<QString, QString> m_localArt;        // our songs: key -> cover image file
    QHash<QString, QString> m_coverWanted;     // song key -> album folder waiting for its cover
    // album covers for the squirt tab
    struct ThumbAsk { QString peer, albumKey, songKey; };
    QList<ThumbAsk> m_thumbQueue;
    QHash<QString, QString> m_thumbPending;    // song key -> album key (asked, not answered)
    QSet<QString> m_thumbAsked;                // album keys asked for this session
    int m_coverRev = 0;
    QString thumbPath(const QString &albumKey) const;
    void pumpThumbs();
    QSet<QString> m_received, m_failed;        // keys fetched / given up on this session

    // the song coming in
    QString m_dlPeer, m_dlKey, m_dlFinal;
    Entry m_dlEntry;
    QFile m_dlFile;
    QCryptographicHash m_dlHash{QCryptographicHash::Sha256};
    qint64 m_dlGot = 0, m_dlSize = 0;
    int m_dlDone = 0;

    // songs going out
    QQueue<Upload> m_uploads;
    // Phones can't play some formats (WMA, AIFF, APE...): those are converted to AAC first.
    void sendToPhone(const QString &peer, const QString &key, const QString &path);
    std::function<QString(const QString &, const QString &)> m_extraFiles;
    QHash<QString, QStringList> m_converting;   // song key -> phones waiting for its converted copy
    Upload m_up;
    QFile m_upFile;
    QCryptographicHash m_upHash{QCryptographicHash::Sha256};
    qint64 m_outstanding = 0;
};
