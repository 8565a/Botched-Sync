// zunesync — Jellyfin: sign in to a Jellyfin server, browse its movies and
// TV shows, stream them in the built-in player, and download them into the
// videos folder (where they sync to the Zune like any other video).
// Only a sign-in token is stored (in the app's settings), never the password.
// License: GPL-3.0-or-later
#pragma once

#include <QNetworkReply>
#include <QFile>
#include <QJsonObject>
#include <QNetworkRequest>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class Library;
class QNetworkReply;

class Jellyfin : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool signedIn READ signedIn NOTIFY accountChanged)
    Q_PROPERTY(QString server READ server NOTIFY accountChanged)
    Q_PROPERTY(QString user READ user NOTIFY accountChanged)
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool loading READ loading NOTIFY statusChanged)
    Q_PROPERTY(QVariantList movies READ movies NOTIFY moviesChanged)
    Q_PROPERTY(QVariantList shows READ shows NOTIFY showsChanged)
    Q_PROPERTY(QVariantList seasons READ seasons NOTIFY seasonsChanged)
    Q_PROPERTY(QVariantList episodes READ episodes NOTIFY episodesChanged)
    // Home: what you're partway through, and the next episode of each show you watch.
    Q_PROPERTY(QVariantList resume READ resume NOTIFY homeChanged)
    Q_PROPERTY(QVariantList nextUp READ nextUp NOTIFY homeChanged)

public:
    explicit Jellyfin(Library *library, QObject *parent = nullptr);

    bool signedIn() const { return !m_token.isEmpty(); }
    QString server() const { return m_server; }
    QString user() const { return m_user; }
    QString status() const { return m_status; }
    bool loading() const { return m_loading > 0; }
    QVariantList movies() const { return m_movies; }
    QVariantList shows() const { return m_shows; }
    QVariantList seasons() const { return m_seasons; }
    QVariantList episodes() const { return m_episodes; }
    QVariantList resume() const { return m_resume; }
    QVariantList nextUp() const { return m_nextUp; }

    Q_INVOKABLE void signIn(const QString &server, const QString &user, const QString &password);
    Q_INVOKABLE void signOut();
    Q_INVOKABLE void loadMovies();
    Q_INVOKABLE void loadShows();
    Q_INVOKABLE void loadSeasons(const QString &seriesId);
    Q_INVOKABLE void loadEpisodes(const QString &seriesId, const QString &seasonId);
    // Download items (maps from the lists above) into the videos folder.
    Q_INVOKABLE void download(const QVariantList &items);
    Q_INVOKABLE void cancelDownloads();

    // ---- like a Jellyfin app: watch progress lives on the server ----
    Q_INVOKABLE void loadHome();
    Q_INVOKABLE void markPlayed(const QString &itemId, bool played);
    // Everything this account has watched, in any app (for "your year"): answers with
    // watchHistory([{ kind "tv"|"movie", title, show, ms, plays, day (yyyyMMdd of the last watch) }]).
    Q_INVOKABLE void fetchWatchHistory();
    // The player reports what's happening, so the spot is saved on the server
    // and shared with your other Jellyfin apps; past ~90% the server marks it watched.
    Q_INVOKABLE void reportStart(const QVariantMap &item, double positionMs);
    Q_INVOKABLE void reportProgress(const QVariantMap &item, double positionMs, bool paused);
    Q_INVOKABLE void reportStopped(const QVariantMap &item, double positionMs);
    // An episode's whole season, for playing on to the next episode (answer: seasonFetched).
    Q_INVOKABLE void fetchSeason(const QString &seriesId, const QString &seasonId, const QString &forItemId);
    // Download to a temporary folder, hand the file to the Zune, then delete it.
    // Nothing is added to your collection.
    Q_INVOKABLE void sendToZune(const QVariantList &items);
    // Watch party: find what a friend is watching on this account's server (an item map,
    // or empty if it isn't there). ref: {server, id, kind, title, year, show, season, episode}.
    // The same server: the same item; another server: matched by name.
    void findForParty(const QJsonObject &ref, std::function<void(const QVariantMap &)> done);

signals:
    void accountChanged();
    void statusChanged();
    void moviesChanged();
    void showsChanged();
    void seasonsChanged();
    void episodesChanged();
    void homeChanged();
    void seasonFetched(const QString &forItemId, const QVariantList &episodes);
    void playedChanged(const QString &itemId);
    void watchHistory(const QVariantList &items);   // the server has taken a watched/unwatched change
    void problem(const QString &title, const QString &message);
    void readyForZune(const QString &path, const QVariantMap &item);   // temp file: send, then delete

private:
    QNetworkRequest request(const QString &path, const QList<QPair<QString, QString>> &query = {}) const;
    QByteArray authHeader() const;
    void getJson(const QString &path, const QList<QPair<QString, QString>> &query,
                 std::function<void(const QJsonObject &)> done);
    QVariantMap itemMap(const QJsonObject &o) const;
    void setStatus(const QString &s);
    void nextDownload();
    QString destinationFor(const QVariantMap &item, const QString &ext) const;
    QString sendFolder() const;

    Library *m_library;
    QNetworkAccessManager m_net;
    QString m_server, m_user, m_userId, m_token, m_deviceId;
    QString m_status;
    int m_loading = 0;
    QVariantList m_movies, m_shows, m_seasons, m_episodes, m_resume, m_nextUp;
    void send(const QByteArray &verb, const QString &path, const QList<QPair<QString, QString>> &query,
              const QJsonObject &body, std::function<void(int http)> done = nullptr);
    void setProgressLocally(const QString &itemId, double positionMs, int played);   // played: -1 keep, 0, 1

    QQueue<QVariantMap> m_queue;
    QPointer<QNetworkReply> m_download;
    QFile m_part;
    QString m_finalPath;
    QVariantMap m_current;
    bool m_collectionChanged = false;
};
