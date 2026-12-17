// zunesync — podcast subscriptions: RSS feeds, episode downloads into the
// podcasts folder, hourly refresh, and podcast search (Apple's public
// podcast directory, so you don't need to hunt for feed addresses).
// License: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QFile>
#include <QHash>
#include <QJsonArray>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QSet>
#include <QUrl>
#include <QTimer>
#include <QVariantList>
#include <QVector>

class Library;
class QNetworkReply;

struct Episode {
    QString guid, title, url, type, path;
    QDateTime date;
    int durationSec = 0;
    qint64 size = 0;
    bool played = false;
    bool kept = false;   // you downloaded it yourself: never cleaned up automatically
    bool removed = false; // you deleted its download: not downloaded again automatically
    // Podcasting 2.0 and show notes
    QString description, image, chaptersUrl, transcriptUrl, transcriptType;
    int season = 0, number = 0;
    QJsonArray persons;  // [{ name, role, img, href }]
    QJsonArray value;    // podcast:value lightning recipients for this episode (else the show's)
};

struct Show {
    QString feedUrl, title, author, image;
    QDateTime subscribed, lastRefresh;
    bool autoDownload = true;
    QJsonArray funding;          // podcast:funding [{ url, text }]
    QJsonArray persons;          // podcast:person at the show level
    QJsonArray value;            // podcast:value recipients [{ name, type, address, customKey, customValue, split, fee }]
    QString podcastGuid;         // podcast:guid
    QVector<Episode> episodes;   // newest first
};

class Podcasts : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int revision READ revision NOTIFY changed)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    // How many of each show's newest unplayed episodes go on the Zune each time it
    // connects: 3 (default) or 5; 0 = off. That many stay downloaded (at least 3).
    // QSettings podcasts/zuneCount.
    Q_PROPERTY(int zuneCount READ zuneCount WRITE setZuneCount NOTIFY settingsChanged)

public:
    explicit Podcasts(Library *library, QObject *parent = nullptr);
    void start();

    int revision() const { return m_revision; }
    QString status() const { return m_status; }
    bool busy() const { return !m_pendingFeeds.isEmpty() || m_download || !m_queue.isEmpty(); }

    // Accepts a feed address; anything else is treated as a search.
    Q_INVOKABLE void addPodcast(const QString &text);
    Q_INVOKABLE void subscribe(const QString &feedUrl);
    Q_INVOKABLE void unsubscribe(const QString &feedUrl);
    Q_INVOKABLE void refresh(const QString &feedUrl = QString());   // "" = every show

    Q_INVOKABLE QVariantList shows() const;
    Q_INVOKABLE QVariantMap showByTitle(const QString &title) const;
    Q_INVOKABLE QVariantList episodes(const QString &feedUrl) const;
    // Episodes the Zune says were played (device.podcasts entries with played: true)
    // matched to your subscriptions by feed and episode address: episode maps plus
    // zuneId, zuneMs and streamed (sats already streamed for it from the Zune).
    Q_INVOKABLE QVariantList finishedOnZune(const QVariantList &onZune) const;
    // Episodes on the Zune (device.podcasts) that are played here or on the phone,
    // though the Zune doesn't know: they come off it too.
    Q_INVOKABLE QVariantList playedElsewhere(const QVariantList &onZune) const;
    Q_INVOKABLE void markStreamed(const QString &guid);
    int zuneCount() const;
    void setZuneCount(int n);
    // The episodes that go on the Zune: the newest zuneCount unplayed ones of each show that
    // are downloaded (episode maps, oldest show first). Ones not downloaded yet are
    // queued, so they go next time.
    Q_INVOKABLE QVariantList zuneSyncEpisodes();

    Q_INVOKABLE void download(const QString &feedUrl, const QStringList &guids);
    Q_INVOKABLE void deleteDownloads(const QString &feedUrl, const QStringList &guids);
    Q_INVOKABLE void setPlayed(const QString &feedUrl, const QStringList &guids, bool played);

    // Where you stopped in each episode, shared with your phone (phonepodcasts.cpp).
    // Each spot carries when it was set, so the newest one wins between the two.
    Q_INVOKABLE double positionFor(const QString &guid) const;
    // Your place in each episode on the Zune: kept when it moved since the last time it was plugged in.
    Q_INVOKABLE int takeZuneSpots(const QVariantList &onZune);
    Q_INVOKABLE void savePosition(const QString &feedUrl, const QString &guid, double positionMs, double durationMs);
    void setPositionFrom(const QString &guid, double positionMs, qint64 at);   // from the phone: no echo
    QHash<QString, QPair<double, qint64>> positions() const { return m_positions; }
    // Every played episode's guid, per feed (newest first, up to max per feed).
    QHash<QString, QStringList> playedGuids(int maxPerFeed) const;
    Q_INVOKABLE void cancelDownloads();

    // Podcast lists in OPML, the format every podcast app imports and exports.
    // Import subscribes to every feed you aren't already subscribed to.
    Q_INVOKABLE int importOpml(const QUrl &file);   // feeds being added; -1 = couldn't read it
    Q_INVOKABLE bool exportOpml(const QUrl &file) const;

    // Podcasting 2.0: fetch an episode's chapters and transcript. Answers with
    // extrasLoaded(guid, "chapters" | "transcript", list).
    //   chapters:   [{ start (ms), title, img, url }]
    //   transcript: [{ start, end (ms), text, speaker }]
    Q_INVOKABLE void loadExtras(const QString &guid, const QString &chaptersUrl,
                                const QString &transcriptUrl, const QString &transcriptType);

signals:
    void changed();
    void statusChanged();
    void settingsChanged();
    void searchResults(const QString &term, const QVariantList &results);
    void problem(const QString &title, const QString &message);
    void importFinished(int added, int failed);
    void extrasLoaded(const QString &guid, const QString &kind, const QVariantList &items);
    void positionSaved(const QString &feedUrl, const QString &guid, double positionMs, qint64 at);

private:
    struct Job { QString feedUrl, guid; bool manual = false; };   // manual: you asked for it

    void fetchFeed(const QString &feedUrl, bool isNew);
    void feedFinished(QNetworkReply *reply, const QString &feedUrl, bool isNew);
    void search(const QString &term);
    void startNextDownload();
    // Queue the newest few unplayed episodes of a show that aren't downloaded
    // (3, or 5 with Zune sync on). Returns how many were queued.
    int downloadNewest(int showIdx);
    void downloadFinished();
    void setStatus(const QString &status);
    void bump();
    void load();
    void save() const;
    int showIndex(const QString &feedUrl) const;
    void tidyShow(int showIdx);   // keep only the newest few automatic downloads
    QString folderFor(const Show &show) const;
    QString showTitleFor(const QString &feedUrl) const;

    Library *m_library;
    QNetworkAccessManager m_net;
    QVector<Show> m_shows;
    QHash<QString, bool> m_pendingFeeds;     // feed url -> isNew
    QSet<QString> m_importing;               // feeds from an import (no error box per feed)
    QHash<QString, QPair<double, qint64>> m_positions;   // guid -> (ms, when it was set)
    void loadPositions();
    void savePositions() const;
    int m_importAdded = 0, m_importFailed = 0;
    QQueue<Job> m_queue;
    QPointer<QNetworkReply> m_download;
    Job m_current;
    QFile m_partFile;
    QString m_finalPath;
    QHash<QString, int> m_progress;          // guid -> percent (downloading) or -1 (queued)
    QHash<QString, QVariantList> m_extrasCache;   // url -> parsed chapters / transcript
    QTimer m_hourly;
    QString m_status;
    int m_revision = 0;
    qint64 m_lastBump = 0;
};
