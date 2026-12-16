// zunesync — album art lookup: MusicBrainz (find the album) + Cover Art
// Archive (get its front cover). Both are free and open; MusicBrainz asks
// for at most one request per second, which the queue here respects.
//
// An album ("release group") can have many editions ("releases"), and the
// Cover Art Archive often has a cover for only some of them. Before showing
// a result, the finder checks the album's own cover, then each edition it
// knows about, then asks MusicBrainz for the rest of the editions.
// License: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QNetworkAccessManager>
#include <QObject>
#include <QUrlQuery>
#include <QJsonObject>
#include <QQueue>
#include <QSet>
#include <QStringList>
#include <QTimer>
#include <QUrl>
#include <QVariantList>

#include <functional>

class Library;
class QNetworkReply;

class ArtFinder : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(int requestCoverRev READ requestCoverRev NOTIFY requestCoversChanged)

public:
    explicit ArtFinder(Library *library, QObject *parent = nullptr);

    bool busy() const { return m_bulkActive || m_fixActive || m_inFlight || !m_queue.isEmpty(); }
    QString status() const { return m_status; }

    // Search for an album; answers with results(). Each result:
    // { title, artist, year, tracks, country, groupId, thumb, cover, hasCover }
    // thumb = small cover URL, cover = full-size URL ("" when no edition has one).
    Q_INVOKABLE void search(const QString &artist, const QString &album);
    // Use a cover (a result's "cover" URL) for this album.
    Q_INVOKABLE void apply(const QString &artist, const QString &album, const QString &coverUrl);
    // Use an image file from the computer.
    Q_INVOKABLE bool applyFile(const QString &artist, const QString &album, const QUrl &file);
    // Fill in every album without art where the match is exact.
    Q_INVOKABLE void findMissing();
    Q_INVOKABLE void cancel();

    // ---- tag fixer ----
    // Looks each album (library.messyAlbums / albumForTags) up on MusicBrainz and works out
    // what to fix: track and disc numbers, year, numbers stuck on titles, spelling, album
    // artist, Unknown Artist. Nothing is changed here: answers with tagFixes() for you
    // to look over (library.applyTagFixes writes the ones you keep).
    Q_INVOKABLE void fixTags(const QVariantList &albums);

    // ---- TV show and movie covers (need the user's TMDB or TheTVDB key) ----
    // Looks up every show/movie without a cover (each at most once per session).
    Q_INVOKABLE void findVideoPosters();
    // Looks one up again, replacing what's there.
    Q_INVOKABLE void findPoster(const QString &kind, const QString &name);
    // Audiobooks: cover and series from Audible's catalog, cover from Open Library
    // if Audible has none. all = look every book up again (otherwise only new ones).
    Q_INVOKABLE void findBookInfo(bool all = false);
    // Look up again every book that has no cover at all (its own or a downloaded one).
    Q_INVOKABLE void findMissingBookCovers();
    // Pick a book's cover yourself: covers from Audible and Open Library for a title and
    // author (bookCoverResults), then the one you click, or an image file of your own.
    // A cover you pick wins over the book's own.
    Q_INVOKABLE void searchBookCovers(const QString &title, const QString &author);
    Q_INVOKABLE void applyBookCover(const QString &infoKey, const QString &url);
    Q_INVOKABLE bool applyBookCoverFile(const QString &infoKey, const QUrl &file);

    // Covers for requested albums (ones nobody has yet), from MusicBrainz and the
    // Cover Art Archive. Returns the cover URL if known, "" otherwise, and looks it
    // up in the background the first time (requestCoverRev changes when it lands).
    // either = the artist and album might be the other way round ("X - Y").
    Q_INVOKABLE QString requestCover(const QString &artist, const QString &album, bool either = false);
    int requestCoverRev() const { return m_requestCoverRev; }
    // A picture of an artist (artist requests): the relay's link if it sent one
    // (hint), otherwise looked up here (MusicBrainz -> Wikidata -> Wikimedia
    // Commons). Downloaded once into the cache; returns its file URL, or "" while
    // it's being fetched (requestCoverRev changes when it lands).
    Q_INVOKABLE QString artistPicture(const QString &artist, const QString &hint = QString());

signals:
    void results(const QString &artist, const QString &album, const QVariantList &results, const QString &error);
    void applied(const QString &artist, const QString &album, bool ok, const QString &message);
    void bulkFinished(int found, int notFound);
    // albums: [{ artist, album, mbArtist, mbAlbum, mbYear, fixes: [{ path, title, changes, what }] }]
    void tagFixes(const QVariantList &albums, int checked, int notFound, bool stopped);
    void posterResult(const QString &kind, const QString &name, bool found, const QString &message);
    void statusChanged();
    void requestCoversChanged();
    // results: [{ cover, thumb, title, artist, year, hasCover, source }]
    void bookCoverResults(const QString &title, const QString &author, const QVariantList &results);
    void bookCoverApplied(const QString &infoKey, bool ok);

private:
    using MbCallback = std::function<void(const QVariantList &results, const QString &error)>;
    // kind = "release-group" or "release", id = its MBID; both empty = no cover anywhere.
    using CoverCallback = std::function<void(const QString &kind, const QString &id)>;

    void mbGet(const QUrl &url, std::function<void(const QByteArray &data, const QString &error)> done,
               int attempt = 1);
    void mbSearch(const QString &artist, const QString &album, MbCallback done);
    void mbEditions(const QString &groupId, std::function<void(const QStringList &releaseIds)> done);
    void hasFront(const QString &kind, const QString &id, std::function<void(bool)> done);
    void tryEditions(const QStringList &ids, int index, CoverCallback done);
    void resolveCover(const QString &groupId, const QStringList &releaseIds, bool askForMore,
                      CoverCallback done);
    void pump();
    void fetchCover(const QUrl &url, std::function<void(const QByteArray &)> done);
    bool saveCover(const QString &artist, const QString &album, const QByteArray &imageData);
    void bulkNext();
    void fixNext();
    void fixFromRelease(const QVariantMap &album, const QStringList &releaseIds, int index);
    void setStatus(const QString &s);
    void posterNext();
    void lookupPoster(const QString &kind, const QString &name, std::function<void(const QString &imageUrl, const QString &error)> done);
    void tmdbSearch(const QString &kind, const QString &name, std::function<void(const QString &, const QString &)> done);
    void tvdbSearch(const QString &name, std::function<void(const QString &, const QString &)> done, bool retried = false);

    // official show/episode/movie names
    using JsonCallback = std::function<void(const QJsonObject &root, const QString &error)>;
    void tvdbGet(const QUrl &url, JsonCallback done, bool retried = false);
    void tmdbGet(const QString &path, QUrlQuery query, JsonCallback done);
    void namesNext();
    void tvNamesFromTvdb(const QString &key, std::function<void(bool)> done);
    void tvNamesFromTmdb(const QString &key, std::function<void(bool)> done);
    void tvdbEpisodePage(const QString &key, const QString &name, const QString &id, int page,
                         QJsonObject eps, bool english, std::function<void(bool)> done);
    void tmdbSeasons(const QString &key, const QString &name, int id, QList<int> seasons,
                     QJsonObject eps, std::function<void(bool)> done);

    Library *m_library;
    QNetworkAccessManager m_net;
    QQueue<std::function<void()>> m_queue;   // MusicBrainz requests, 1 per second
    QTimer m_spacing;
    bool m_inFlight = false;

    // bulk "find missing"
    bool m_bulkActive = false;
    bool m_cancelled = false;
    QVariantList m_bulkAlbums;
    int m_bulkIndex = 0, m_found = 0, m_notFound = 0;
    QString m_status;

    // tag fixer
    bool m_fixActive = false;
    QVariantList m_fixAlbums, m_fixResults;
    int m_fixIndex = 0, m_fixMissed = 0;

    // video covers
    QList<QPair<QString, QString>> m_posterQueue;   // (kind, name)
    QSet<QString> m_posterTried;
    bool m_posterActive = false;
    bool m_posterManual = false;
    QString m_tvdbToken;
    void bookNext();
    void lookupRequestCover(const QString &key, const QString &artist, const QString &album, bool either, bool swapped);
    void saveRequestCovers() const;
    void lookupArtistPicture(const QString &key, const QString &artist);
    // Downloads a picture into the request-art cache (with our User-Agent; some
    // sites refuse requests without one) and records its file URL under key.
    void cacheRequestArt(const QString &key, const QUrl &url, std::function<void(bool)> fallback = {});
    void requestArtMissing(const QString &key);
    QString requestArtPath(const QString &key) const;
    QHash<QString, QString> m_requestCovers;   // "artist|album" or "artist:name" -> local file URL (or web URL)
    QHash<QString, qint64> m_requestMiss;      // key -> when nothing was found (tried again after a while)
    QSet<QString> m_requestCoverBusy;
    int m_requestCoverRev = 0;
    QVariantList m_bookQueue;
    bool m_booksActive = false;
    int m_booksFound = 0;
    QList<QPair<QString, QString>> m_nameQueue;   // (kind, key)
    QSet<QString> m_nameTried;
    bool m_namesActive = false;
};
