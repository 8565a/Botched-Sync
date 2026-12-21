// zunesync — Zune connection. All libzune calls run on one worker thread,
// as libzune requires; the UI only sees the results.
// License: GPL-3.0-or-later
#pragma once

#include <QByteArray>
#include <QHash>
#include <QObject>
#include <QString>
#include <QThread>
#include <QVariantList>
#include <QVariantMap>

#include <atomic>

class QTimer;
class QNetworkAccessManager;
struct ZuneDevice;

class DeviceWorker : public QObject
{
    Q_OBJECT
public:
    using QObject::QObject;
    std::atomic<bool> m_cancel{false};   // set from the UI thread to stop a long copy
    std::atomic<struct ZuneDevice *> m_live{nullptr};   // the open Zune, for zune_abort from the UI thread
    std::atomic<bool> m_quitting{false}; // the app is closing: stop waiting for a restored Zune

public slots:
    void begin();
    void shutdown();
    void deleteTracks(const QVariantList &ids);
    void copyTracks(const QVariantList &songs, const QString &destRoot);
    // Videos, photos, podcast episodes or audiobook parts (kind), by device item id;
    // reads the Zune again afterwards.
    void deleteMedia(const QVariantList &ids, const QString &kind);
    // Convert a video for this Zune (WMV for the Zune 30, H.264 for the others)
    // and send it as a TV episode or movie, with its poster.
    void sendVideo(const QString &path, const QVariantMap &item, const QByteArray &poster, bool removeAfter);
    // Send songs (maps from the collection), then build their albums and artists
    // on the Zune with album art. Stops early when the Zune is full or on cancel().
    void sendSongs(const QVariantList &songs);
    // Downloaded podcast episodes (path, title, show, author, feedUrl, sourceUrl,
    // description, dateStamp, ms). New shows get their own folder and picture
    // (art: feed -> picture bytes). Episodes already there are skipped.
    void sendPodcasts(const QVariantList &episodes, const QHash<QString, QByteArray> &art);
    // Audiobook parts (path, book, author, title, partNo, ms, art), one book per
    // book + author; parts already there are skipped.
    void sendAudiobooks(const QVariantList &parts);
    // How many times each song was played on the Zune (song maps + plays).
    void readPlayCounts(const QVariantList &songs);
    // Songs on the Zune that aren't in any album ("Unknown Album"): { id, artist,
    // album, albumArtist, genre, art } from your collection; puts them in their albums.
    void fixAlbums(const QVariantList &songs);
    // Songs that no album holds (the Zune shows them as "Unknown Album").
    void findOrphans();
    // Install firmware files (zunerestore): files = [{name, path, verified}] in
    // install order. Then wait for the Zune to restart, reconnect and check it
    // reports expectNk (DeviceVersion prefix) and bootloader expectBuild (0 = no check).
    void restoreFirmware(const QVariantList &files, const QString &expectNk, int expectBuild);
    // Erase everything on the Zune (zunereset.h), then let go of it to rebuild.
    void eraseZune();
    // The Zune's name (what it shows and the computer calls it).
    void renameZune(const QString &name);

signals:
    void tracksDeleted(const QVariantList &deletedIds, int failed);
    void tracksCopied(int copied, int failed, const QString &folder);
    void mediaDeleted(const QString &kind, int deleted, int failed);
    void videoSent(const QString &title, bool ok, const QString &message);
    void songsSent(int sent, int failed, const QString &message);
    void mediaSent(const QString &kind, int sent, int failed, int already, const QString &message);
    void playCountsRead(const QVariantList &songs);
    void albumsFixed(int count);
    void orphansFound(const QVariantList &songs);
    void restoreDone(bool ok, const QString &title, const QString &message);
    void eraseDone(bool ok, const QString &title, const QString &message);
    void renamed(bool ok, const QString &name, const QString &error);
    // other: {videos, photos, podcasts, audiobooks} lists
    void attached(const QVariantMap &info, const QVariantList &songs, const QVariantMap &other);
    void detached();
    void storageChanged(double freeBytes, double capacityBytes);
    void statusChanged(const QString &status);

private:
    void poll();
    void readDevice();

    QTimer *m_timer = nullptr;
    struct ZuneDevice *m_dev = nullptr;
    bool m_recovery = false;   // connected in the bootloader's USB recovery mode
};

class Device : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY connectedChanged)
    Q_PROPERTY(QVariantMap info READ info NOTIFY infoChanged)
    Q_PROPERTY(QVariantList songs READ songs NOTIFY infoChanged)
    // What else is on it (device page sections). Each entry: id, title, artist
    // (show / album / author), album (extra detail), length, size.
    Q_PROPERTY(QVariantList videos READ videos NOTIFY infoChanged)
    Q_PROPERTY(QVariantList photos READ photos NOTIFY infoChanged)
    Q_PROPERTY(QVariantList podcasts READ podcasts NOTIFY infoChanged)
    Q_PROPERTY(QVariantList audiobooks READ audiobooks NOTIFY infoChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(QString libraryVersion READ libraryVersion CONSTANT)
    Q_PROPERTY(bool busy READ busy NOTIFY busyChanged)
    // True once sending video to the Zune is built (step 3: convert to WMV + transfer).
    Q_PROPERTY(bool canSendVideo READ canSendVideo CONSTANT)
    // A firmware restore is running (the Zune drops off and comes back during it).
    Q_PROPERTY(bool restoring READ restoring NOTIFY busyChanged)

public:
    explicit Device(QObject *parent = nullptr);
    ~Device() override;

    void start();

    bool connected() const { return m_connected; }
    QVariantMap info() const { return m_info; }
    QVariantList songs() const { return m_songs; }
    QVariantList videos() const { return m_other.value(QStringLiteral("videos")).toList(); }
    QVariantList photos() const { return m_other.value(QStringLiteral("photos")).toList(); }
    QVariantList podcasts() const { return m_other.value(QStringLiteral("podcasts")).toList(); }
    QVariantList audiobooks() const { return m_other.value(QStringLiteral("audiobooks")).toList(); }
    QString status() const { return m_status; }
    QString libraryVersion() const;
    bool busy() const { return m_busy; }

    // Right-click actions on the device page. `songs` are the maps from
    // the songs property (they carry the device item "id").
    Q_INVOKABLE void deleteSongs(const QVariantList &songs);
    Q_INVOKABLE void copySongs(const QVariantList &songs, const QString &destRoot);
    Q_INVOKABLE void cancel();   // stops a copy after the current song
    // Send songs from the collection (skips ones already on the Zune).
    // alreadyOn: songs the caller already left out as being on the Zune (library.notOnZune).
    Q_INVOKABLE void sendSongs(const QVariantList &songs, int alreadyOn = 0);
    // Delete videos / photos / podcasts / audiobooks (kind) from the Zune.
    Q_INVOKABLE void deleteMedia(const QVariantList &items, const QString &kind);
    bool canSendVideo() const { return true; }
    // Convert a video for the Zune and send it. removeAfter: delete the file
    // afterwards (Jellyfin "send to Zune" downloads), whether or not it worked.
    Q_INVOKABLE void sendVideo(const QString &path, const QVariantMap &item, bool removeAfter);
    // Podcast episodes (downloaded ones) and audiobook parts; see DeviceWorker.
    Q_INVOKABLE void sendPodcasts(const QVariantList &episodes);
    Q_INVOKABLE void sendAudiobooks(const QVariantList &parts);
    // The Zune's play count for every song (for "your year"); answers with playCountsRead.
    Q_INVOKABLE void readPlayCounts();
    // Put songs that show "Unknown Album" on the Zune into their albums (see library.albumRepairs).
    Q_INVOKABLE void fixAlbums(const QVariantList &songs);
    // Songs on the Zune in no album ({id, title, artist, album, durationMs, trackNo});
    // answers with orphansFound.
    Q_INVOKABLE void findOrphans();
    // Firmware restore: installs the files firmware.prepare() got (see firmware.h,
    // zunerestore.h). Ends with restoreFinished.
    Q_INVOKABLE void restoreFirmware(const QVariantList &files, const QString &expectNk, int expectBuild);
    bool restoring() const { return m_restoring; }
    // Factory reset: erase everything on the Zune (settings > zune). Ends with eraseFinished.
    Q_INVOKABLE void eraseZune();
    // Give the Zune a new name (settings > zune). Ends with renameFinished.
    Q_INVOKABLE void renameZune(const QString &name);

signals:
    void connectedChanged();
    void infoChanged();
    void statusChanged();
    void busyChanged();
    void songsDeleted(int deleted, int failed);
    void mediaDeleted(const QString &kind, int deleted, int failed);
    void songsCopied(int copied, int failed, const QString &folder);
    void videoSent(const QString &title, bool ok, const QString &message);
    // already: how many were on the Zune already and weren't sent again
    void songsSent(int sent, int failed, int already, const QString &message);
    // kind: "podcasts" | "audiobooks"
    void mediaSent(const QString &kind, int sent, int failed, int already, const QString &message);
    void playCountsRead(const QVariantList &songs);   // song maps + plays; empty if stopped
    void albumsFixed(int count);
    void orphansFound(const QVariantList &songs);
    void restoreFinished(bool ok, const QString &title, const QString &message);
    void eraseFinished(bool ok, const QString &title, const QString &message);
    void renameFinished(bool ok, const QString &name, const QString &error);

private:
    QThread m_thread;
    DeviceWorker *m_worker = nullptr;
    void setBusy(bool busy);

    bool m_connected = false;
    bool m_busy = false;
    int m_sending = 0;
    int m_alreadyOn = 0;          // skipped in the current song send            // videos waiting to be converted and sent
    bool m_restoring = false;
    QNetworkAccessManager *m_net = nullptr;   // posters
    QVariantMap m_info;
    QVariantList m_songs;
    QVariantMap m_other;
    QString m_status;
};
