// zunesync — Jellyfin browsing, streaming and downloads.
// License: GPL-3.0-or-later
#include "jellyfin.h"
#include <QDateTime>

#include "library.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSettings>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QTimer>
#include <QUuid>
#include <QRegularExpression>
#include <cstdlib>

namespace {

QString clean(const QString &name)
{
    QString out = name.trimmed();
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : out)
        if (bad.contains(c))
            c = QLatin1Char('_');
    while (out.startsWith(QLatin1Char('.')))
        out.remove(0, 1);
    return out.left(120).trimmed();
}

QString mmssTicks(qint64 ticks)   // Jellyfin times are in 100 ns ticks
{
    const qint64 s = ticks / 10000000;
    if (s <= 0)
        return QString();
    if (s >= 3600)
        return QStringLiteral("%1:%2:%3").arg(s / 3600).arg((s / 60) % 60, 2, 10, QLatin1Char('0'))
                                         .arg(s % 60, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

} // namespace

Jellyfin::Jellyfin(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    QSettings s;
    m_server = s.value(QStringLiteral("jellyfin/server")).toString();
    m_user = s.value(QStringLiteral("jellyfin/user")).toString();
    m_userId = s.value(QStringLiteral("jellyfin/userId")).toString();
    m_token = s.value(QStringLiteral("jellyfin/token")).toString();
    m_deviceId = s.value(QStringLiteral("jellyfin/deviceId")).toString();
    if (m_deviceId.isEmpty()) {
        m_deviceId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        s.setValue(QStringLiteral("jellyfin/deviceId"), m_deviceId);
    }
    // Leftovers from a send to the Zune that never finished (app closed, crash).
    QDir(sendFolder()).removeRecursively();
}

QString Jellyfin::sendFolder() const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/send-to-zune");
}

void Jellyfin::sendToZune(const QVariantList &items)
{
    for (const QVariant &v : items) {
        QVariantMap m = v.toMap();
        m.insert(QStringLiteral("toZune"), true);
        m_queue.enqueue(m);
    }
    if (!m_download)
        nextDownload();
}

void Jellyfin::setStatus(const QString &s)
{
    m_status = s;
    emit statusChanged();
}

QByteArray Jellyfin::authHeader() const
{
    QString h = QStringLiteral("MediaBrowser Client=\"Botched Sync\", Device=\"Linux\", DeviceId=\"%1\", Version=\"0.2\"")
                    .arg(m_deviceId);
    if (!m_token.isEmpty())
        h += QStringLiteral(", Token=\"%1\"").arg(m_token);
    return h.toUtf8();
}

QNetworkRequest Jellyfin::request(const QString &path, const QList<QPair<QString, QString>> &query) const
{
    QUrl url(m_server + path);
    QUrlQuery q;
    for (const auto &kv : query)
        q.addQueryItem(kv.first, kv.second);
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", authHeader());
    if (!m_token.isEmpty())
        req.setRawHeader("X-Emby-Token", m_token.toUtf8());   // older servers
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(30000);
    return req;
}

void Jellyfin::getJson(const QString &path, const QList<QPair<QString, QString>> &query,
                       std::function<void(const QJsonObject &)> done)
{
    ++m_loading;
    emit statusChanged();
    QNetworkReply *reply = m_net.get(request(path, query));
    connect(reply, &QNetworkReply::finished, this, [this, reply, done] {
        reply->deleteLater();
        --m_loading;
        emit statusChanged();
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 401) {
            signOut();
            emit problem(QStringLiteral("signed out of Jellyfin"),
                         QStringLiteral("The server didn't accept the saved sign-in. Sign in again in settings."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            emit problem(QStringLiteral("couldn't reach Jellyfin"), reply->errorString());
            return;
        }
        const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
        done(doc.isObject() ? doc.object() : QJsonObject{{QStringLiteral("Items"), doc.array()}});
    });
}

// ---- account ----

void Jellyfin::signIn(const QString &server, const QString &user, const QString &password)
{
    QString base = server.trimmed();
    if (base.isEmpty() || user.trimmed().isEmpty()) {
        emit problem(QStringLiteral("couldn't sign in"), QStringLiteral("Enter your server address and username."));
        return;
    }
    if (!base.startsWith(QLatin1String("http://")) && !base.startsWith(QLatin1String("https://")))
        base.prepend(QStringLiteral("http://"));
    while (base.endsWith(QLatin1Char('/')))
        base.chop(1);

    m_server = base;
    m_token.clear();
    setStatus(QStringLiteral("signing in..."));
    QNetworkRequest req = request(QStringLiteral("/Users/AuthenticateByName"));
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QJsonObject body;
    body.insert(QStringLiteral("Username"), user.trimmed());
    body.insert(QStringLiteral("Pw"), password);
    QNetworkReply *reply = m_net.post(req, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [this, reply, user] {
        reply->deleteLater();
        setStatus(QString());
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QJsonObject o = QJsonDocument::fromJson(reply->readAll()).object();
        const QString token = o.value(QStringLiteral("AccessToken")).toString();
        if (token.isEmpty()) {
            emit problem(QStringLiteral("couldn't sign in to Jellyfin"),
                         http == 401 ? QStringLiteral("The username or password wasn't accepted.")
                                     : (reply->error() != QNetworkReply::NoError ? reply->errorString()
                                                                                 : QStringLiteral("The server didn't answer like a Jellyfin server.")));
            emit accountChanged();
            return;
        }
        m_token = token;
        m_user = user.trimmed();
        m_userId = o.value(QStringLiteral("User")).toObject().value(QStringLiteral("Id")).toString();
        QSettings s;
        s.setValue(QStringLiteral("jellyfin/server"), m_server);
        s.setValue(QStringLiteral("jellyfin/user"), m_user);
        s.setValue(QStringLiteral("jellyfin/userId"), m_userId);
        s.setValue(QStringLiteral("jellyfin/token"), m_token);
        emit accountChanged();
        loadMovies();
        loadShows();
    });
}

void Jellyfin::signOut()
{
    if (!m_token.isEmpty())
        m_net.post(request(QStringLiteral("/Sessions/Logout")), QByteArray());   // best effort
    m_token.clear();
    QSettings().remove(QStringLiteral("jellyfin/token"));
    m_movies.clear();
    m_shows.clear();
    m_seasons.clear();
    m_episodes.clear();
    emit moviesChanged();
    emit showsChanged();
    emit seasonsChanged();
    emit episodesChanged();
    emit accountChanged();
}

// ---- browsing ----

QVariantMap Jellyfin::itemMap(const QJsonObject &o) const
{
    const QString id = o.value(QStringLiteral("Id")).toString();
    const QString type = o.value(QStringLiteral("Type")).toString();
    const int year = o.value(QStringLiteral("ProductionYear")).toInt();
    const qint64 ticks = qint64(o.value(QStringLiteral("RunTimeTicks")).toDouble());
    const QString stream = QStringLiteral("%1/Videos/%2/stream?static=true&api_key=%3").arg(m_server, id, m_token);
    QString imageId = id;
    if (o.value(QStringLiteral("ImageTags")).toObject().value(QStringLiteral("Primary")).isUndefined()
        && type == QLatin1String("Episode"))
        imageId = o.value(QStringLiteral("SeriesId")).toString();   // no still: use the show's poster

    QVariantMap m;
    m.insert(QStringLiteral("id"), id);
    m.insert(QStringLiteral("type"), type);
    m.insert(QStringLiteral("title"), o.value(QStringLiteral("Name")).toString());
    m.insert(QStringLiteral("year"), year);
    m.insert(QStringLiteral("length"), mmssTicks(ticks));
    m.insert(QStringLiteral("art"), QStringLiteral("%1/Items/%2/Images/Primary?maxHeight=360").arg(m_server, imageId));
    // Wide picture for the continue watching row: the episode still, or a backdrop.
    m.insert(QStringLiteral("wideArt"), imageId == id && type == QLatin1String("Episode")
        ? QStringLiteral("%1/Items/%2/Images/Primary?maxWidth=480").arg(m_server, id)
        : QStringLiteral("%1/Items/%2/Images/Backdrop?maxWidth=480").arg(m_server, imageId));
    m.insert(QStringLiteral("url"), stream);
    m.insert(QStringLiteral("path"), stream);     // identifies it in lists
    m.insert(QStringLiteral("album"), QString());
    m.insert(QStringLiteral("serverPath"), o.value(QStringLiteral("Path")).toString());
    m.insert(QStringLiteral("container"), o.value(QStringLiteral("Container")).toString());
    // Watch progress, as the server keeps it for this user
    const QJsonObject ud = o.value(QStringLiteral("UserData")).toObject();
    const double posMs = ud.value(QStringLiteral("PlaybackPositionTicks")).toDouble() / 10000.0;
    m.insert(QStringLiteral("jellyfin"), true);
    m.insert(QStringLiteral("played"), ud.value(QStringLiteral("Played")).toBool());
    m.insert(QStringLiteral("positionMs"), posMs);
    m.insert(QStringLiteral("runtimeMs"), double(ticks) / 10000.0);
    m.insert(QStringLiteral("progress"), ticks > 0 ? qBound(0.0, posMs * 10000.0 / double(ticks), 1.0) : 0.0);
    m.insert(QStringLiteral("unplayedCount"), ud.value(QStringLiteral("UnplayedItemCount")).toInt());
    m.insert(QStringLiteral("seriesId"), o.value(QStringLiteral("SeriesId")).toString());
    m.insert(QStringLiteral("seasonId"), o.value(QStringLiteral("SeasonId")).toString());
    if (type == QLatin1String("Episode")) {
        const int ep = o.value(QStringLiteral("IndexNumber")).toInt();
        m.insert(QStringLiteral("kind"), QStringLiteral("tv"));
        m.insert(QStringLiteral("show"), o.value(QStringLiteral("SeriesName")).toString());
        m.insert(QStringLiteral("season"), o.value(QStringLiteral("ParentIndexNumber")).toInt());
        m.insert(QStringLiteral("episode"), ep);
        m.insert(QStringLiteral("artist"), ep > 0 ? QStringLiteral("episode %1").arg(ep) : QString());
    } else {
        m.insert(QStringLiteral("kind"), type == QLatin1String("Movie") ? QStringLiteral("movie") : QStringLiteral("other"));
        m.insert(QStringLiteral("artist"), year > 0 ? QString::number(year) : mmssTicks(ticks));
        m.insert(QStringLiteral("season"), o.value(QStringLiteral("IndexNumber")).toInt());   // for Season items
    }
    return m;
}

// ---- watch party ----

namespace {
QString plainName(const QString &s)
{
    return s.toLower().replace(QRegularExpression(QStringLiteral("[^\\p{L}\\p{N}]+")), QStringLiteral(" ")).simplified();
}
QString plainServer(QString s)
{
    s = s.trimmed().toLower();
    while (s.endsWith(QLatin1Char('/')))
        s.chop(1);
    return s;
}
}

void Jellyfin::findForParty(const QJsonObject &ref, std::function<void(const QVariantMap &)> done)
{
    if (!signedIn()) {
        done({});
        return;
    }
    // Like getJson, but a miss (not found, no access) answers instead of complaining.
    auto fetch = [this](const QString &path, const QList<QPair<QString, QString>> &query,
                        std::function<void(bool, const QJsonObject &)> cb) {
        QNetworkReply *reply = m_net.get(request(path, query));
        connect(reply, &QNetworkReply::finished, this, [reply, cb] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                cb(false, {});
                return;
            }
            const QJsonDocument doc = QJsonDocument::fromJson(reply->readAll());
            cb(true, doc.isObject() ? doc.object() : QJsonObject{{QStringLiteral("Items"), doc.array()}});
        });
    };
    const QString kind = ref.value(QStringLiteral("kind")).toString();
    const QString title = ref.value(QStringLiteral("title")).toString();
    const int year = ref.value(QStringLiteral("year")).toInt();
    const QString show = ref.value(QStringLiteral("show")).toString();
    const int season = ref.value(QStringLiteral("season")).toInt();
    const int episode = ref.value(QStringLiteral("episode")).toInt();

    // By name, on whatever server this account is on.
    auto byName = [=]() {
        if (kind == QLatin1String("tv")) {
            if (show.isEmpty() || episode <= 0) {
                done({});
                return;
            }
            fetch(QStringLiteral("/Items"), {{QStringLiteral("userId"), m_userId},
                                             {QStringLiteral("IncludeItemTypes"), QStringLiteral("Series")},
                                             {QStringLiteral("Recursive"), QStringLiteral("true")},
                                             {QStringLiteral("searchTerm"), show},
                                             {QStringLiteral("Limit"), QStringLiteral("20")}},
                  [=](bool ok, const QJsonObject &o) {
                const QJsonArray items = o.value(QStringLiteral("Items")).toArray();
                QString seriesId;
                for (const QJsonValue &v : items)
                    if (plainName(v.toObject().value(QStringLiteral("Name")).toString()) == plainName(show)) {
                        seriesId = v.toObject().value(QStringLiteral("Id")).toString();
                        break;
                    }
                if (seriesId.isEmpty() && items.size() == 1)
                    seriesId = items.first().toObject().value(QStringLiteral("Id")).toString();
                if (!ok || seriesId.isEmpty()) {
                    done({});
                    return;
                }
                fetch(QStringLiteral("/Shows/%1/Episodes").arg(seriesId),
                      {{QStringLiteral("userId"), m_userId},
                       {QStringLiteral("season"), QString::number(season)},
                       {QStringLiteral("Fields"), QStringLiteral("Path")}},
                      [=](bool ok2, const QJsonObject &eps) {
                    if (ok2)
                        for (const QJsonValue &v : eps.value(QStringLiteral("Items")).toArray())
                            if (v.toObject().value(QStringLiteral("IndexNumber")).toInt() == episode
                                && v.toObject().value(QStringLiteral("ParentIndexNumber")).toInt() == season) {
                                done(itemMap(v.toObject()));
                                return;
                            }
                    done({});
                });
            });
            return;
        }
        if (title.isEmpty()) {
            done({});
            return;
        }
        fetch(QStringLiteral("/Items"), {{QStringLiteral("userId"), m_userId},
                                         {QStringLiteral("IncludeItemTypes"), kind == QLatin1String("movie")
                                              ? QStringLiteral("Movie") : QStringLiteral("Movie,Video")},
                                         {QStringLiteral("Recursive"), QStringLiteral("true")},
                                         {QStringLiteral("searchTerm"), title},
                                         {QStringLiteral("Fields"), QStringLiteral("Path,ProductionYear")},
                                         {QStringLiteral("Limit"), QStringLiteral("30")}},
              [=](bool ok, const QJsonObject &o) {
            const QJsonObject *best = nullptr;
            const QJsonArray items = o.value(QStringLiteral("Items")).toArray();
            QList<QJsonObject> list;
            for (const QJsonValue &v : items)
                list.append(v.toObject());
            for (const QJsonObject &it : list) {
                if (plainName(it.value(QStringLiteral("Name")).toString()) != plainName(title))
                    continue;
                const int y = it.value(QStringLiteral("ProductionYear")).toInt();
                if (year > 0 && y > 0 && std::abs(y - year) > 1)
                    continue;   // a remake with the same name
                best = &it;
                break;
            }
            done(ok && best ? itemMap(*best) : QVariantMap());
        });
    };

    const QString id = ref.value(QStringLiteral("id")).toString();
    if (!id.isEmpty() && plainServer(ref.value(QStringLiteral("server")).toString()) == plainServer(m_server)) {
        // the same server: the very same item, if this account can see it
        fetch(QStringLiteral("/Users/%1/Items/%2").arg(m_userId, id), {},
              [=](bool ok, const QJsonObject &o) {
            if (ok && o.value(QStringLiteral("Id")).toString() == id)
                done(itemMap(o));
            else
                byName();
        });
        return;
    }
    byName();
}

void Jellyfin::loadMovies()
{
    if (!signedIn())
        return;
    getJson(QStringLiteral("/Items"), {{QStringLiteral("userId"), m_userId},
                                       {QStringLiteral("IncludeItemTypes"), QStringLiteral("Movie")},
                                       {QStringLiteral("Recursive"), QStringLiteral("true")},
                                       {QStringLiteral("SortBy"), QStringLiteral("SortName")},
                                       {QStringLiteral("Fields"), QStringLiteral("Path,ProductionYear")}},
            [this](const QJsonObject &o) {
        m_movies.clear();
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
            m_movies.append(itemMap(v.toObject()));
        emit moviesChanged();
    });
}

void Jellyfin::loadShows()
{
    if (!signedIn())
        return;
    getJson(QStringLiteral("/Items"), {{QStringLiteral("userId"), m_userId},
                                       {QStringLiteral("IncludeItemTypes"), QStringLiteral("Series")},
                                       {QStringLiteral("Recursive"), QStringLiteral("true")},
                                       {QStringLiteral("SortBy"), QStringLiteral("SortName")}},
            [this](const QJsonObject &o) {
        m_shows.clear();
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
            m_shows.append(itemMap(v.toObject()));
        emit showsChanged();
    });
}

void Jellyfin::loadSeasons(const QString &seriesId)
{
    m_seasons.clear();
    m_episodes.clear();
    emit seasonsChanged();
    emit episodesChanged();
    getJson(QStringLiteral("/Shows/%1/Seasons").arg(seriesId), {{QStringLiteral("userId"), m_userId}},
            [this](const QJsonObject &o) {
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
            m_seasons.append(itemMap(v.toObject()));
        emit seasonsChanged();
    });
}

void Jellyfin::loadEpisodes(const QString &seriesId, const QString &seasonId)
{
    m_episodes.clear();
    emit episodesChanged();
    getJson(QStringLiteral("/Shows/%1/Episodes").arg(seriesId), {{QStringLiteral("userId"), m_userId},
                                                                  {QStringLiteral("seasonId"), seasonId},
                                                                  {QStringLiteral("Fields"), QStringLiteral("Path")}},
            [this](const QJsonObject &o) {
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
            m_episodes.append(itemMap(v.toObject()));
        emit episodesChanged();
    });
}

// ---- downloads ----

QString Jellyfin::destinationFor(const QVariantMap &item, const QString &ext) const
{
    const QString root = item.value(QStringLiteral("toZune")).toBool() ? sendFolder() : m_library->videoFolder();
    if (item.value(QStringLiteral("kind")).toString() == QLatin1String("tv")) {
        const QString show = clean(item.value(QStringLiteral("show")).toString());
        const int season = item.value(QStringLiteral("season")).toInt();
        const int ep = item.value(QStringLiteral("episode")).toInt();
        // TV Shows/Show/Season 1/Show - S01E05 - Title.mkv : the app files this under tv shows
        return QStringLiteral("%1/TV Shows/%2/Season %3/%2 - S%4E%5 - %6.%7")
            .arg(root, show).arg(season)
            .arg(season, 2, 10, QLatin1Char('0')).arg(ep, 2, 10, QLatin1Char('0'))
            .arg(clean(item.value(QStringLiteral("title")).toString()), ext);
    }
    const int year = item.value(QStringLiteral("year")).toInt();
    const QString title = clean(item.value(QStringLiteral("title")).toString());
    return QStringLiteral("%1/Movies/%2.%3").arg(root, year > 0 ? QStringLiteral("%1 (%2)").arg(title).arg(year) : title, ext);
}

void Jellyfin::download(const QVariantList &items)
{
    for (const QVariant &v : items)
        m_queue.enqueue(v.toMap());
    if (!m_download)
        nextDownload();
}

void Jellyfin::cancelDownloads()
{
    m_queue.clear();
    if (m_download)
        m_download->abort();
}

void Jellyfin::nextDownload()
{
    if (m_queue.isEmpty()) {
        setStatus(QString());
        if (m_collectionChanged)
            m_library->rescan();
        m_collectionChanged = false;
        return;
    }
    m_current = m_queue.dequeue();
    const bool toZune = m_current.value(QStringLiteral("toZune")).toBool();
    QString ext = QFileInfo(m_current.value(QStringLiteral("serverPath")).toString()).suffix().toLower();
    if (ext.isEmpty())
        ext = m_current.value(QStringLiteral("container")).toString().section(QLatin1Char(','), 0, 0);
    if (ext.isEmpty())
        ext = QStringLiteral("mkv");
    m_finalPath = destinationFor(m_current, ext);
    if (QFileInfo::exists(m_finalPath)) {   // already downloaded
        if (toZune)
            emit readyForZune(m_finalPath, m_current);
        nextDownload();
        return;
    }
    QDir().mkpath(QFileInfo(m_finalPath).absolutePath());
    m_part.setFileName(m_finalPath + QStringLiteral(".part"));
    if (!m_part.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit problem(QStringLiteral("couldn't save a download"),
                     QStringLiteral("Can't write to %1. Check your videos folder in settings.").arg(QFileInfo(m_finalPath).absolutePath()));
        m_queue.clear();
        setStatus(QString());
        return;
    }

    QNetworkRequest req = request(QStringLiteral("/Items/%1/Download").arg(m_current.value(QStringLiteral("id")).toString()));
    req.setTransferTimeout(0);   // big files: no overall timeout
    QNetworkReply *reply = m_net.get(req);
    m_download = reply;
    const QString title = m_current.value(QStringLiteral("title")).toString();
    const int left = int(m_queue.size());
    const QString verb = toZune ? QStringLiteral("getting \"%1\" for the Zune") : QStringLiteral("downloading \"%1\"");
    setStatus((verb + QStringLiteral("%2")).arg(title, left > 0 ? QStringLiteral(" (%1 more after this)").arg(left) : QString()));
    connect(reply, &QNetworkReply::readyRead, this, [this, reply] { m_part.write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, title, left, verb](qint64 got, qint64 total) {
        if (total > 0)
            setStatus((verb + QStringLiteral(": %2%%3")).arg(title).arg(got * 100 / total)
                          .arg(left > 0 ? QStringLiteral(" (%1 more after this)").arg(left) : QString()));
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, title] {
        reply->deleteLater();
        m_download = nullptr;
        m_part.write(reply->readAll());
        m_part.close();
        if (reply->error() != QNetworkReply::NoError) {
            m_part.remove();
            if (reply->error() != QNetworkReply::OperationCanceledError)
                emit problem(QStringLiteral("a download didn't finish"), title + QStringLiteral(": ") + reply->errorString());
        } else if (!QFile::rename(m_part.fileName(), m_finalPath)) {
            m_part.remove();
        } else if (m_current.value(QStringLiteral("toZune")).toBool()) {
            emit readyForZune(m_finalPath, m_current);
        } else {
            m_collectionChanged = true;
        }
        nextDownload();
    });
}

// ---------------------------------------------------------------------------
// Watch progress on the server (Continue watching, Next up, resume, watched).

void Jellyfin::send(const QByteArray &verb, const QString &path, const QList<QPair<QString, QString>> &query,
                    const QJsonObject &body, std::function<void(int)> done)
{
    if (!signedIn())
        return;
    QNetworkRequest req = request(path, query);
    req.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
    QNetworkReply *reply = m_net.sendCustomRequest(req, verb, QJsonDocument(body).toJson(QJsonDocument::Compact));
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (done)
            done(reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt());
    });
}

void Jellyfin::fetchWatchHistory()
{
    if (!signedIn())
        return;
    getJson(QStringLiteral("/Items"), {{QStringLiteral("userId"), m_userId},
                                       {QStringLiteral("IncludeItemTypes"), QStringLiteral("Movie,Episode")},
                                       {QStringLiteral("Recursive"), QStringLiteral("true")},
                                       {QStringLiteral("Filters"), QStringLiteral("IsPlayed")},
                                       {QStringLiteral("EnableUserData"), QStringLiteral("true")},
                                       {QStringLiteral("Fields"), QStringLiteral("RunTimeTicks")}},
            [this](const QJsonObject &o) {
        QVariantList out;
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray()) {
            const QJsonObject i = v.toObject();
            const QJsonObject ud = i.value(QStringLiteral("UserData")).toObject();
            const QDateTime last = QDateTime::fromString(ud.value(QStringLiteral("LastPlayedDate")).toString(), Qt::ISODate);
            if (!last.isValid())
                continue;   // marked watched without a date: nothing to put it on
            const QDate d = last.toLocalTime().date();
            QVariantMap m;
            const bool movie = i.value(QStringLiteral("Type")).toString() == QLatin1String("Movie");
            m.insert(QStringLiteral("kind"), movie ? QStringLiteral("movie") : QStringLiteral("tv"));
            m.insert(QStringLiteral("title"), i.value(QStringLiteral("Name")).toString());
            m.insert(QStringLiteral("show"), i.value(QStringLiteral("SeriesName")).toString());
            m.insert(QStringLiteral("ms"), i.value(QStringLiteral("RunTimeTicks")).toDouble() / 10000.0);
            m.insert(QStringLiteral("plays"), qMax(1, ud.value(QStringLiteral("PlayCount")).toInt()));
            m.insert(QStringLiteral("day"), d.year() * 10000 + d.month() * 100 + d.day());
            out.append(m);
        }
        emit watchHistory(out);
    });
}

void Jellyfin::loadHome()
{
    if (!signedIn())
        return;
    const QList<QPair<QString, QString>> q = {{QStringLiteral("userId"), m_userId},
                                              {QStringLiteral("MediaTypes"), QStringLiteral("Video")},
                                              {QStringLiteral("Limit"), QStringLiteral("24")},
                                              {QStringLiteral("Fields"), QStringLiteral("Path")}};
    auto fill = [this](QVariantList &into) {
        return [this, &into](const QJsonObject &o) {
            into.clear();
            for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
                into.append(itemMap(v.toObject()));
            emit homeChanged();
        };
    };
    // Newer servers: /UserItems/Resume; older ones: /Users/{id}/Items/Resume.
    QNetworkReply *probe = m_net.get(request(QStringLiteral("/UserItems/Resume"), q));
    connect(probe, &QNetworkReply::finished, this, [this, probe, q, fill] {
        probe->deleteLater();
        const int http = probe->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 200) {
            fill(m_resume)(QJsonDocument::fromJson(probe->readAll()).object());
            return;
        }
        getJson(QStringLiteral("/Users/%1/Items/Resume").arg(m_userId), q, fill(m_resume));
    });
    getJson(QStringLiteral("/Shows/NextUp"), {{QStringLiteral("userId"), m_userId},
                                              {QStringLiteral("Limit"), QStringLiteral("24")},
                                              {QStringLiteral("Fields"), QStringLiteral("Path")}},
            fill(m_nextUp));
}

void Jellyfin::setProgressLocally(const QString &itemId, double positionMs, int played)
{
    // Keep the lists on screen in step without reloading them.
    auto patch = [&](QVariantList &list) {
        bool hit = false;
        for (QVariant &v : list) {
            QVariantMap m = v.toMap();
            if (m.value(QStringLiteral("id")).toString() != itemId)
                continue;
            const double run = m.value(QStringLiteral("runtimeMs")).toDouble();
            if (positionMs >= 0) {
                m.insert(QStringLiteral("positionMs"), positionMs);
                m.insert(QStringLiteral("progress"), run > 0 ? qBound(0.0, positionMs / run, 1.0) : 0.0);
            }
            if (played >= 0)
                m.insert(QStringLiteral("played"), played == 1);
            v = m;
            hit = true;
        }
        return hit;
    };
    if (patch(m_movies)) emit moviesChanged();
    if (patch(m_shows)) emit showsChanged();
    if (patch(m_episodes)) emit episodesChanged();
    if (patch(m_resume) | patch(m_nextUp)) emit homeChanged();
}

void Jellyfin::markPlayed(const QString &itemId, bool played)
{
    const QByteArray verb = played ? "POST" : "DELETE";
    // Newer servers: /UserPlayedItems/{id}; older ones: /Users/{user}/PlayedItems/{id}.
    send(verb, QStringLiteral("/UserPlayedItems/%1").arg(itemId), {{QStringLiteral("userId"), m_userId}}, QJsonObject(),
         [this, verb, itemId](int http) {
        if (http == 404 || http == 405)
            send(verb, QStringLiteral("/Users/%1/PlayedItems/%2").arg(m_userId, itemId), {}, QJsonObject(),
                 [this, itemId](int) { emit playedChanged(itemId); });
        else
            emit playedChanged(itemId);
    });
    setProgressLocally(itemId, 0, played ? 1 : 0);
    QTimer::singleShot(1500, this, &Jellyfin::loadHome);
}

namespace {
QJsonObject playState(const QVariantMap &item, double positionMs, bool paused)
{
    QJsonObject o;
    o.insert(QStringLiteral("ItemId"), item.value(QStringLiteral("id")).toString());
    o.insert(QStringLiteral("PositionTicks"), qint64(positionMs * 10000.0));
    o.insert(QStringLiteral("IsPaused"), paused);
    o.insert(QStringLiteral("CanSeek"), true);
    o.insert(QStringLiteral("PlayMethod"), QStringLiteral("DirectPlay"));
    return o;
}
} // namespace

void Jellyfin::reportStart(const QVariantMap &item, double positionMs)
{
    if (!item.value(QStringLiteral("jellyfin")).toBool())
        return;
    send("POST", QStringLiteral("/Sessions/Playing"), {}, playState(item, positionMs, false));
}

void Jellyfin::reportProgress(const QVariantMap &item, double positionMs, bool paused)
{
    if (!item.value(QStringLiteral("jellyfin")).toBool())
        return;
    QJsonObject o = playState(item, positionMs, paused);
    o.insert(QStringLiteral("EventName"), paused ? QStringLiteral("pause") : QStringLiteral("timeupdate"));
    send("POST", QStringLiteral("/Sessions/Playing/Progress"), {}, o);   // lists update when you stop
}

void Jellyfin::reportStopped(const QVariantMap &item, double positionMs)
{
    if (!item.value(QStringLiteral("jellyfin")).toBool())
        return;
    const QString id = item.value(QStringLiteral("id")).toString();
    send("POST", QStringLiteral("/Sessions/Playing/Stopped"), {}, playState(item, positionMs, false),
         [this](int) { QTimer::singleShot(800, this, &Jellyfin::loadHome); });   // server decides "watched"
    const double run = item.value(QStringLiteral("runtimeMs")).toDouble();
    const bool done = run > 0 && positionMs >= run * 0.9;
    setProgressLocally(id, done ? 0 : positionMs, done ? 1 : -1);
}

void Jellyfin::fetchSeason(const QString &seriesId, const QString &seasonId, const QString &forItemId)
{
    if (seriesId.isEmpty() || seasonId.isEmpty())
        return;
    getJson(QStringLiteral("/Shows/%1/Episodes").arg(seriesId), {{QStringLiteral("userId"), m_userId},
                                                                  {QStringLiteral("seasonId"), seasonId},
                                                                  {QStringLiteral("Fields"), QStringLiteral("Path")}},
            [this, forItemId](const QJsonObject &o) {
        QVariantList list;
        for (const QJsonValue &v : o.value(QStringLiteral("Items")).toArray())
            list.append(itemMap(v.toObject()));
        emit seasonFetched(forItemId, list);
    });
}
