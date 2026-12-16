// zunesync — album art lookup (MusicBrainz + Cover Art Archive).
// License: GPL-3.0-or-later
#include "artfinder.h"

#include "library.h"

#include <QBuffer>
#include <QFileInfo>
#include <QDateTime>
#include <QCryptographicHash>
#include <QFile>
#include <QDir>
#include <QSaveFile>
#include <QStandardPaths>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QSet>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>
#include <memory>

namespace {

// MusicBrainz asks every app to identify itself.
const QByteArray kUserAgent = "BotchedSync/0.2 ( personal Zune sync app for Linux )";
const int kMaxEditionsChecked = 25;   // per album, so a huge box set can't take forever

QString luceneEscape(QString s)
{
    s.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    s.replace(QLatin1Char('"'), QStringLiteral("\\\""));
    return s;
}

// For "is this the same album?": lowercase, drop bracketed extras like
// "(Deluxe Edition)" and anything that isn't a letter or digit.
QString norm(QString s)
{
    static const QRegularExpression brackets(QStringLiteral("[\\(\\[][^\\)\\]]*[\\)\\]]"));
    static const QRegularExpression other(QStringLiteral("[^\\p{L}\\p{N}]"));
    s = s.toLower();
    s.remove(brackets);
    s.remove(other);
    if (s.startsWith(QLatin1String("the")) && s.size() > 6)
        s = s.mid(3);
    return s;
}

bool unknownArtist(const QString &a)
{
    return a.isEmpty() || a.compare(QLatin1String("Unknown Artist"), Qt::CaseInsensitive) == 0;
}

QString coverUrl(const QString &kind, const QString &id, int size)
{
    return QStringLiteral("https://coverartarchive.org/%1/%2/front-%3").arg(kind, id).arg(size);
}

} // namespace

ArtFinder::ArtFinder(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    // Covers for requested albums found earlier (so the list shows them straight away).
    QFile rc(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/request-covers.json"));
    if (rc.open(QIODevice::ReadOnly)) {
        const QJsonObject o = QJsonDocument::fromJson(rc.readAll()).object();
        for (auto it = o.constBegin(); it != o.constEnd(); ++it)
            if (!it.value().toString().isEmpty())   // "nothing found" isn't kept: it's looked up again
                m_requestCovers.insert(it.key(), it.value().toString());
    }
    m_spacing.setSingleShot(true);
    m_spacing.setInterval(1100);
    connect(&m_spacing, &QTimer::timeout, this, &ArtFinder::pump);
}

void ArtFinder::setStatus(const QString &s)
{
    m_status = s;
    emit statusChanged();
}

// ---- MusicBrainz (one request per second, retries when busy) ----

void ArtFinder::mbGet(const QUrl &url, std::function<void(const QByteArray &, const QString &)> done, int attempt)
{
    m_queue.enqueue([this, url, done, attempt] {
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        req.setRawHeader("Accept", "application/json");
        req.setTransferTimeout(20000);
        m_inFlight = true;
        emit statusChanged();

        QNetworkReply *reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, url, done, attempt] {
            reply->deleteLater();
            m_inFlight = false;
            const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();

            // 503 = MusicBrainz is busy or we're going too fast: back off and retry.
            if ((http == 503 || reply->error() == QNetworkReply::TimeoutError) && attempt < 4) {
                m_spacing.start(2000 * attempt);   // 2 s, 4 s, 6 s
                emit statusChanged();
                mbGet(url, done, attempt + 1);
                return;
            }
            m_spacing.start(1100);
            emit statusChanged();

            if (reply->error() != QNetworkReply::NoError) {
                done(QByteArray(), http == 503
                     ? QStringLiteral("MusicBrainz is busy right now (it said 503 four times). Try again in a minute.")
                     : reply->errorString());
                return;
            }
            done(reply->readAll(), QString());
        });
    });
    pump();
}

void ArtFinder::pump()
{
    if (m_inFlight || m_spacing.isActive() || m_queue.isEmpty())
        return;
    m_queue.dequeue()();
}

void ArtFinder::mbSearch(const QString &artist, const QString &album, MbCallback done)
{
    QString q = QStringLiteral("release:\"%1\"").arg(luceneEscape(album));
    if (!unknownArtist(artist))
        q += QStringLiteral(" AND artist:\"%1\"").arg(luceneEscape(artist));
    QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/release/"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("query"), q);
    query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("50"));
    url.setQuery(query);

    mbGet(url, [done](const QByteArray &data, const QString &error) {
        if (!error.isEmpty()) {
            done({}, error);
            return;
        }
        // One result per album (release group), remembering every edition seen.
        QVariantList out;
        QHash<QString, int> indexOfGroup;
        const QJsonArray releases = QJsonDocument::fromJson(data).object()
                                        .value(QStringLiteral("releases")).toArray();
        for (const QJsonValue &v : releases) {
            const QJsonObject r = v.toObject();
            const QString groupId = r.value(QStringLiteral("release-group")).toObject()
                                        .value(QStringLiteral("id")).toString();
            const QString releaseId = r.value(QStringLiteral("id")).toString();
            if (groupId.isEmpty())
                continue;
            if (indexOfGroup.contains(groupId)) {
                QVariantMap m = out.at(indexOfGroup.value(groupId)).toMap();
                QStringList ids = m.value(QStringLiteral("releaseIds")).toStringList();
                ids << releaseId;
                m.insert(QStringLiteral("releaseIds"), ids);
                out[indexOfGroup.value(groupId)] = m;
                continue;
            }
            if (out.size() >= 12)
                continue;

            QString artistName;
            for (const QJsonValue &c : r.value(QStringLiteral("artist-credit")).toArray()) {
                const QJsonObject co = c.toObject();
                artistName += co.value(QStringLiteral("name")).toString()
                              + co.value(QStringLiteral("joinphrase")).toString();
            }
            QVariantMap m;
            m.insert(QStringLiteral("title"), r.value(QStringLiteral("title")).toString());
            m.insert(QStringLiteral("artist"), artistName);
            m.insert(QStringLiteral("year"), r.value(QStringLiteral("date")).toString().left(4));
            m.insert(QStringLiteral("tracks"), r.value(QStringLiteral("track-count")).toInt());
            m.insert(QStringLiteral("country"), r.value(QStringLiteral("country")).toString());
            m.insert(QStringLiteral("groupId"), groupId);
            m.insert(QStringLiteral("releaseIds"), QStringList{releaseId});
            indexOfGroup.insert(groupId, int(out.size()));
            out.append(m);
        }
        done(out, QString());
    });
}

// Every edition of an album (MusicBrainz browse), for when the search
// results didn't include one with a cover.
void ArtFinder::mbEditions(const QString &groupId, std::function<void(const QStringList &)> done)
{
    QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/release"));
    QUrlQuery query;
    query.addQueryItem(QStringLiteral("release-group"), groupId);
    query.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    query.addQueryItem(QStringLiteral("limit"), QStringLiteral("100"));
    url.setQuery(query);
    mbGet(url, [done](const QByteArray &data, const QString &) {
        QStringList ids;
        const QJsonArray releases = QJsonDocument::fromJson(data).object()
                                        .value(QStringLiteral("releases")).toArray();
        for (const QJsonValue &v : releases) {
            const QJsonObject r = v.toObject();
            // Editions MusicBrainz already knows have art go first.
            const bool front = r.value(QStringLiteral("cover-art-archive")).toObject()
                                   .value(QStringLiteral("front")).toBool();
            const QString id = r.value(QStringLiteral("id")).toString();
            if (front)
                ids.prepend(id);
            else
                ids.append(id);
        }
        done(ids);
    });
}

// ---- Cover Art Archive ----

// Does this album / edition have a front cover? (Asks the archive's index,
// which is small, instead of downloading the image.)
void ArtFinder::hasFront(const QString &kind, const QString &id, std::function<void(bool)> done)
{
    QNetworkRequest req(QUrl(QStringLiteral("https://coverartarchive.org/%1/%2").arg(kind, id)));
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(false);
            return;
        }
        const QJsonArray images = QJsonDocument::fromJson(reply->readAll()).object()
                                      .value(QStringLiteral("images")).toArray();
        for (const QJsonValue &v : images)
            if (v.toObject().value(QStringLiteral("front")).toBool())
                return done(true);
        done(false);
    });
}

void ArtFinder::tryEditions(const QStringList &ids, int index, CoverCallback done)
{
    if (index >= ids.size() || index >= kMaxEditionsChecked) {
        done(QString(), QString());
        return;
    }
    const QString id = ids.at(index);
    hasFront(QStringLiteral("release"), id, [this, ids, index, done, id](bool yes) {
        if (yes)
            done(QStringLiteral("release"), id);
        else
            tryEditions(ids, index + 1, done);
    });
}

// The album's own cover first, then each edition we know of, then (if
// askForMore) the rest of the album's editions from MusicBrainz.
void ArtFinder::resolveCover(const QString &groupId, const QStringList &releaseIds, bool askForMore,
                             CoverCallback done)
{
    hasFront(QStringLiteral("release-group"), groupId, [=](bool yes) {
        if (yes) {
            done(QStringLiteral("release-group"), groupId);
            return;
        }
        tryEditions(releaseIds, 0, [=](const QString &kind, const QString &id) {
            if (!id.isEmpty() || !askForMore) {
                done(kind, id);
                return;
            }
            mbEditions(groupId, [=](const QStringList &all) {
                QStringList fresh;
                for (const QString &r : all)
                    if (!releaseIds.contains(r))
                        fresh << r;
                tryEditions(fresh, 0, done);
            });
        });
    });
}

void ArtFinder::search(const QString &artist, const QString &album)
{
    setStatus(QStringLiteral("searching MusicBrainz..."));
    mbSearch(artist, album, [this, artist, album](const QVariantList &list, const QString &error) {
        if (!error.isEmpty() || list.isEmpty()) {
            setStatus(QString());
            emit results(artist, album, list, error);
            return;
        }
        setStatus(QStringLiteral("checking for covers..."));
        // Check every result for a real cover, then answer once all are done.
        auto pending = std::make_shared<int>(int(list.size()));
        auto filled = std::make_shared<QVariantList>(list);
        for (int i = 0; i < list.size(); ++i) {
            const QVariantMap r = list.at(i).toMap();
            // Ask MusicBrainz for more editions only for the best three matches,
            // to keep the search quick.
            resolveCover(r.value(QStringLiteral("groupId")).toString(),
                         r.value(QStringLiteral("releaseIds")).toStringList(), i < 3,
                         [this, i, pending, filled, artist, album](const QString &kind, const QString &id) {
                QVariantMap m = filled->at(i).toMap();
                const bool has = !id.isEmpty();
                m.insert(QStringLiteral("hasCover"), has);
                m.insert(QStringLiteral("thumb"), has ? coverUrl(kind, id, 250) : QString());
                m.insert(QStringLiteral("cover"), has ? coverUrl(kind, id, 500) : QString());
                (*filled)[i] = m;
                if (--(*pending) > 0)
                    return;
                QVariantList sorted = *filled;   // covers first, otherwise MusicBrainz's order
                std::stable_sort(sorted.begin(), sorted.end(), [](const QVariant &a, const QVariant &b) {
                    return a.toMap().value(QStringLiteral("hasCover")).toBool()
                           && !b.toMap().value(QStringLiteral("hasCover")).toBool();
                });
                setStatus(QString());
                emit results(artist, album, sorted, QString());
            });
        }
    });
}

void ArtFinder::fetchCover(const QUrl &url, std::function<void(const QByteArray &)> done)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_net.get(req);   // redirects to archive.org are followed
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        done(reply->error() == QNetworkReply::NoError ? reply->readAll() : QByteArray());
    });
}

bool ArtFinder::saveCover(const QString &artist, const QString &album, const QByteArray &imageData)
{
    QImage img;
    if (!img.loadFromData(imageData))
        return false;
    if (img.width() > 1000 || img.height() > 1000)
        img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const QString base = m_library->artCacheBase(artist, album);
    QFile::remove(base + QStringLiteral(".png"));
    const QString file = base + QStringLiteral(".jpg");
    if (!img.convertToFormat(QImage::Format_RGB32).save(file, "JPG", 90))
        return false;
    m_library->setAlbumArt(artist, album, file, !m_bulkActive);

    // Also embed it in the song files themselves: 500 px JPEG, small enough
    // for the Zune and other players, big enough to look sharp.
    QImage embed = img.convertToFormat(QImage::Format_RGB32);
    if (embed.width() > 500 || embed.height() > 500)
        embed = embed.scaled(500, 500, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    QByteArray jpeg;
    QBuffer buffer(&jpeg);
    buffer.open(QIODevice::WriteOnly);
    if (embed.save(&buffer, "JPG", 90))
        m_library->embedAlbumArt(artist, album, jpeg);
    return true;
}

void ArtFinder::apply(const QString &artist, const QString &album, const QString &cover)
{
    if (cover.isEmpty()) {
        emit applied(artist, album, false, QStringLiteral("That album has no cover in the Cover Art Archive."));
        return;
    }
    setStatus(QStringLiteral("downloading the cover for %1...").arg(album));
    fetchCover(QUrl(cover), [this, artist, album](const QByteArray &data) {
        setStatus(QString());
        if (data.isEmpty()) {
            emit applied(artist, album, false,
                         QStringLiteral("The cover didn't download. Check your internet connection and try again."));
            return;
        }
        const bool ok = saveCover(artist, album, data);
        emit applied(artist, album, ok, ok ? QString() : QStringLiteral("The downloaded cover couldn't be read."));
    });
}

bool ArtFinder::applyFile(const QString &artist, const QString &album, const QUrl &file)
{
    QFile f(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (!f.open(QIODevice::ReadOnly)) {
        emit applied(artist, album, false, QStringLiteral("Couldn't open that file."));
        return false;
    }
    const bool ok = saveCover(artist, album, f.readAll());
    emit applied(artist, album, ok, ok ? QString() : QStringLiteral("That file isn't an image the app can read."));
    return ok;
}

// ---- fill in everything missing ----

void ArtFinder::findMissing()
{
    if (m_bulkActive)
        return;
    m_bulkAlbums = m_library->albumsMissingArt();
    m_bulkIndex = m_found = m_notFound = 0;
    m_cancelled = false;
    if (m_bulkAlbums.isEmpty()) {
        emit bulkFinished(0, 0);
        return;
    }
    m_bulkActive = true;
    bulkNext();
}

void ArtFinder::cancel()
{
    m_cancelled = true;
}

// ---- tag fixer ----

namespace {
// Same text apart from case and punctuation.
QString loose(const QString &s)
{
    QString out;
    for (const QChar c : s.normalized(QString::NormalizationForm_KD).toLower())
        if (c.isLetterOrNumber())
            out += c;
    return out;
}
bool numbered(const QString &title)   // "08 - Song", "08. Song", "08 Song"
{
    static const QRegularExpression re(QStringLiteral("^\\d{1,3}(\\s*[-–.]\\s*|\\s+)\\S"));
    return re.match(title).hasMatch();
}
QString withoutNumber(const QString &title)
{
    static const QRegularExpression re(QStringLiteral("^(?:\\d{1,3}(?:\\s*[-–.]\\s*|\\s+))+"));
    QString t = title;
    t.remove(re);
    return t.trimmed();
}
QString credit(const QJsonArray &a)
{
    QString s;
    for (const QJsonValue &c : a)
        s += c.toObject().value(QStringLiteral("name")).toString() + c.toObject().value(QStringLiteral("joinphrase")).toString();
    return s;
}
}

void ArtFinder::fixTags(const QVariantList &albums)
{
    if (m_fixActive || m_bulkActive)
        return;
    m_fixAlbums = albums;
    m_fixResults.clear();
    m_fixIndex = m_fixMissed = 0;
    m_cancelled = false;
    if (albums.isEmpty()) {
        emit tagFixes({}, 0, 0, false);
        return;
    }
    m_fixActive = true;
    fixNext();
}

void ArtFinder::fixNext()
{
    if (m_cancelled || m_fixIndex >= m_fixAlbums.size()) {
        const bool stopped = m_cancelled && m_fixIndex < m_fixAlbums.size();
        m_fixActive = false;
        setStatus(QString());
        emit tagFixes(m_fixResults, m_fixIndex, m_fixMissed, stopped);
        return;
    }
    const QVariantMap a = m_fixAlbums.at(m_fixIndex++).toMap();
    const QString artist = a.value(QStringLiteral("artist")).toString();
    const QString album = a.value(QStringLiteral("album")).toString();
    const int count = a.value(QStringLiteral("tracks")).toList().size();
    setStatus(QStringLiteral("checking tags on MusicBrainz: %1 of %2").arg(m_fixIndex).arg(m_fixAlbums.size()));

    mbSearch(artist, album, [this, a, album, artist, count](const QVariantList &list, const QString &) {
        // The album with the same name (and artist), preferring one with enough tracks.
        QVariantMap pick;
        int pickScore = -1;
        for (const QVariant &v : list) {
            const QVariantMap r = v.toMap();
            if (norm(r.value(QStringLiteral("title")).toString()) != norm(album))
                continue;
            const bool artistOk = unknownArtist(artist) || norm(r.value(QStringLiteral("artist")).toString()) == norm(artist);
            if (!artistOk)
                continue;
            const int tracks = r.value(QStringLiteral("tracks")).toInt();
            const int score = (loose(r.value(QStringLiteral("title")).toString()) == loose(album) ? 2 : 0)
                            + (tracks >= count ? 2 : 0) + (tracks == count ? 1 : 0);
            if (score > pickScore) {
                pick = r;
                pickScore = score;
            }
        }
        if (pick.isEmpty()) {
            ++m_fixMissed;
            fixNext();
            return;
        }
        fixFromRelease(a, pick.value(QStringLiteral("releaseIds")).toStringList(), 0);
    });
}

void ArtFinder::fixFromRelease(const QVariantMap &album, const QStringList &releaseIds, int index)
{
    if (m_cancelled || index >= releaseIds.size() || index >= 4) {
        if (!m_cancelled)
            ++m_fixMissed;
        fixNext();
        return;
    }
    QUrl url(QStringLiteral("https://musicbrainz.org/ws/2/release/%1").arg(releaseIds.at(index)));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("inc"), QStringLiteral("recordings+artist-credits+release-groups"));
    q.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    url.setQuery(q);
    mbGet(url, [this, album, releaseIds, index](const QByteArray &data, const QString &error) {
        const QJsonObject rel = QJsonDocument::fromJson(data).object();
        const QVariantList local = album.value(QStringLiteral("tracks")).toList();
        struct MbTrack { QString title, artist; int no = 0, disc = 0, ms = 0; bool used = false; };
        QList<MbTrack> mb;
        const QJsonArray media = rel.value(QStringLiteral("media")).toArray();
        for (int d = 0; d < media.size(); ++d) {
            const QJsonObject m = media.at(d).toObject();
            const int discNo = m.value(QStringLiteral("position")).toInt(d + 1);
            for (const QJsonValue &tv : m.value(QStringLiteral("tracks")).toArray()) {
                const QJsonObject t = tv.toObject();
                const QJsonObject rec = t.value(QStringLiteral("recording")).toObject();
                MbTrack x;
                x.title = t.value(QStringLiteral("title")).toString(rec.value(QStringLiteral("title")).toString());
                x.artist = credit(t.value(QStringLiteral("artist-credit")).toArray());
                if (x.artist.isEmpty())
                    x.artist = credit(rec.value(QStringLiteral("artist-credit")).toArray());
                x.no = t.value(QStringLiteral("position")).toInt();
                x.disc = discNo;
                x.ms = t.value(QStringLiteral("length")).toInt(rec.value(QStringLiteral("length")).toInt());
                mb.append(x);
            }
        }
        if (!error.isEmpty() || mb.size() < local.size()) {
            fixFromRelease(album, releaseIds, index + 1);   // this edition has fewer songs: try another
            return;
        }
        const bool multiDisc = media.size() > 1;
        const QString relArtist = credit(rel.value(QStringLiteral("artist-credit")).toArray());
        const QString relTitle = rel.value(QStringLiteral("title")).toString();
        QString date = rel.value(QStringLiteral("release-group")).toObject().value(QStringLiteral("first-release-date")).toString();
        if (date.isEmpty())
            date = rel.value(QStringLiteral("date")).toString();
        const int year = date.left(4).toInt();

        QVariantList fixes;
        for (const QVariant &lv : local) {
            const QVariantMap t = lv.toMap();
            const QString title = t.value(QStringLiteral("title")).toString();
            const QString clean = numbered(title) ? withoutNumber(title) : title;
            const int ms = t.value(QStringLiteral("durationMs")).toInt();
            const int no = t.value(QStringLiteral("trackNo")).toInt();
            // the matching song: same title (any case/punctuation), else one starting the same, with the length close
            int best = -1;
            double bestScore = 0;
            for (int i = 0; i < mb.size(); ++i) {
                if (mb[i].used)
                    continue;
                const QString a = loose(clean), b = loose(mb[i].title);
                double s = a == b ? 3 : (!a.isEmpty() && !b.isEmpty() && (a.startsWith(b) || b.startsWith(a))) ? 1.5 : 0;
                if (s == 0)
                    continue;
                if (ms > 0 && mb[i].ms > 0)
                    s += std::abs(ms - mb[i].ms) <= 4000 ? 1 : -1;
                if (no > 0 && no == mb[i].no)
                    s += 0.5;
                if (s > bestScore) {
                    best = i;
                    bestScore = s;
                }
            }
            if (best < 0 || bestScore < 2)
                continue;   // not sure which song it is: leave it alone
            MbTrack &m = mb[best];
            m.used = true;

            QVariantMap changes;
            QStringList what;
            if (m.title != title && (loose(m.title) == loose(clean) || numbered(title))) {
                changes.insert(QStringLiteral("title"), m.title);
                what << QStringLiteral("title \"%1\"").arg(m.title);
            }
            if (m.no > 0 && m.no != no) {
                changes.insert(QStringLiteral("trackNo"), QString::number(m.no));
                what << QStringLiteral("track %1").arg(m.no);
            }
            if (multiDisc && m.disc != t.value(QStringLiteral("disc")).toInt()) {
                changes.insert(QStringLiteral("disc"), QString::number(m.disc));
                what << QStringLiteral("disc %1").arg(m.disc);
            }
            if (year > 0 && t.value(QStringLiteral("year")).toInt() <= 0) {
                changes.insert(QStringLiteral("year"), QString::number(year));
                what << QStringLiteral("year %1").arg(year);
            }
            const QString artist = t.value(QStringLiteral("artist")).toString();
            if (!m.artist.isEmpty() && m.artist != artist
                && (unknownArtist(artist) || loose(m.artist) == loose(artist))) {
                changes.insert(QStringLiteral("artist"), m.artist);
                what << QStringLiteral("artist \"%1\"").arg(m.artist);
            }
            const QString albumArtist = t.value(QStringLiteral("albumArtist")).toString();
            if (!relArtist.isEmpty() && albumArtist != relArtist
                && (albumArtist.trimmed().isEmpty() || loose(albumArtist) == loose(relArtist))) {
                changes.insert(QStringLiteral("albumArtist"), relArtist);
                what << QStringLiteral("album artist \"%1\"").arg(relArtist);
            }
            const QString albumName = t.value(QStringLiteral("album")).toString();
            if (!relTitle.isEmpty() && albumName != relTitle && loose(albumName) == loose(relTitle)) {
                changes.insert(QStringLiteral("album"), relTitle);
                what << QStringLiteral("album \"%1\"").arg(relTitle);
            }
            if (changes.isEmpty())
                continue;
            QVariantMap f;
            f.insert(QStringLiteral("path"), t.value(QStringLiteral("path")));
            f.insert(QStringLiteral("title"), title);
            f.insert(QStringLiteral("changes"), changes);
            f.insert(QStringLiteral("what"), what.join(QStringLiteral(", ")));
            fixes.append(f);
        }
        if (!fixes.isEmpty()) {
            QVariantMap r;
            r.insert(QStringLiteral("artist"), album.value(QStringLiteral("artist")));
            r.insert(QStringLiteral("album"), album.value(QStringLiteral("album")));
            r.insert(QStringLiteral("mbArtist"), relArtist);
            r.insert(QStringLiteral("mbAlbum"), relTitle);
            r.insert(QStringLiteral("mbYear"), year);
            r.insert(QStringLiteral("fixes"), fixes);
            m_fixResults.append(r);
        }
        fixNext();
    });
}

void ArtFinder::bulkNext()
{
    if (m_cancelled || m_bulkIndex >= m_bulkAlbums.size()) {
        m_bulkActive = false;
        m_library->commitArtChanges();
        setStatus(QString());
        emit bulkFinished(m_found, m_notFound);
        return;
    }
    const QVariantMap a = m_bulkAlbums.at(m_bulkIndex++).toMap();
    const QString artist = a.value(QStringLiteral("artist")).toString();
    const QString album = a.value(QStringLiteral("title")).toString();
    setStatus(QStringLiteral("finding album art: %1 of %2").arg(m_bulkIndex).arg(m_bulkAlbums.size()));

    mbSearch(artist, album, [this, artist, album](const QVariantList &list, const QString &) {
        // Only an exact match (same album, same artist) is used automatically.
        QVariantMap pick;
        for (const QVariant &v : list) {
            const QVariantMap r = v.toMap();
            if (norm(r.value(QStringLiteral("title")).toString()) != norm(album))
                continue;
            if (!unknownArtist(artist) && norm(r.value(QStringLiteral("artist")).toString()) != norm(artist))
                continue;
            pick = r;
            break;
        }
        if (pick.isEmpty()) {
            ++m_notFound;
            bulkNext();
            return;
        }
        resolveCover(pick.value(QStringLiteral("groupId")).toString(),
                     pick.value(QStringLiteral("releaseIds")).toStringList(), true,
                     [this, artist, album](const QString &kind, const QString &id) {
            if (id.isEmpty()) {
                ++m_notFound;
                bulkNext();
                return;
            }
            fetchCover(QUrl(coverUrl(kind, id, 500)), [this, artist, album](const QByteArray &data) {
                if (!data.isEmpty() && saveCover(artist, album, data))
                    ++m_found;
                else
                    ++m_notFound;
                bulkNext();
            });
        });
    });
}


// ---------------------------------------------------------------------------
// TV show and movie covers: TheTVDB (TV) and The Movie Database (movies, and
// TV when there's no TheTVDB key). Both need a key the user enters in settings.
// ---------------------------------------------------------------------------

namespace {
const QString kTmdbImages = QStringLiteral("https://image.tmdb.org/t/p/w500");

// "Movie Title (2005)" -> ("Movie Title", "2005")
QPair<QString, QString> splitYear(const QString &title)
{
    static const QRegularExpression re(QStringLiteral("^(.*?)[\\s._(\\[-]*((?:19|20)\\d{2})[)\\]]?\\s*$"));
    const QRegularExpressionMatch m = re.match(title.trimmed());
    if (m.hasMatch() && !m.captured(1).trimmed().isEmpty())
        return {m.captured(1).trimmed(), m.captured(2)};
    return {title.trimmed(), QString()};
}
} // namespace

void ArtFinder::findVideoPosters()
{
    const bool tv = !m_library->tvdbKey().isEmpty() || !m_library->tmdbKey().isEmpty();
    const bool movies = !m_library->tmdbKey().isEmpty();
    if (tv)
        for (const QString &s : m_library->showsWithoutPoster())
            if (!m_posterTried.contains(QStringLiteral("tv:") + s))
                m_posterQueue.append({QStringLiteral("tv"), s});
    if (movies)
        for (const QString &t : m_library->moviesWithoutPoster())
            if (!m_posterTried.contains(QStringLiteral("movie:") + t))
                m_posterQueue.append({QStringLiteral("movie"), t});
    if (!m_posterActive)
        posterNext();

    // Official show, episode and movie names, quietly in the background.
    if (!m_library->tvdbKey().isEmpty() || !m_library->tmdbKey().isEmpty())
        for (const QString &s : m_library->showsNeedingNames())
            if (!m_nameTried.contains(QStringLiteral("tv:") + s))
                m_nameQueue.append({QStringLiteral("tv"), s});
    if (!m_library->tmdbKey().isEmpty())
        for (const QString &t : m_library->moviesNeedingNames())
            if (!m_nameTried.contains(QStringLiteral("movie:") + t))
                m_nameQueue.append({QStringLiteral("movie"), t});
    if (!m_namesActive)
        namesNext();
}

void ArtFinder::findPoster(const QString &kind, const QString &name)
{
    m_posterQueue.prepend({kind, name});
    m_posterManual = true;
    if (!m_posterActive)
        posterNext();
}

void ArtFinder::posterNext()
{
    if (m_posterQueue.isEmpty()) {
        m_posterActive = false;
        m_posterManual = false;
        setStatus(QString());
        return;
    }
    m_posterActive = true;
    const auto job = m_posterQueue.takeFirst();
    const QString kind = job.first, name = job.second;
    m_posterTried.insert(kind + QLatin1Char(':') + name);
    setStatus(QStringLiteral("finding the cover for %1...").arg(name));

    lookupPoster(kind, name, [this, kind, name](const QString &imageUrl, const QString &error) {
        if (imageUrl.isEmpty()) {
            emit posterResult(kind, name, false, error.isEmpty() ? QStringLiteral("No match found.") : error);
            posterNext();
            return;
        }
        fetchCover(QUrl(imageUrl), [this, kind, name](const QByteArray &data) {
            QImage img;
            bool ok = !data.isEmpty() && img.loadFromData(data);
            if (ok) {
                if (img.width() > 1000 || img.height() > 1000)
                    img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                ok = img.convertToFormat(QImage::Format_RGB32).save(m_library->posterPath(kind, name), "JPG", 90);
                if (ok)
                    m_library->posterSaved();
            }
            emit posterResult(kind, name, ok, ok ? QString() : QStringLiteral("The cover didn't download."));
            posterNext();
        });
    });
}

void ArtFinder::lookupPoster(const QString &kind, const QString &name,
                             std::function<void(const QString &, const QString &)> done)
{
    if (kind == QLatin1String("tv") && !m_library->tvdbKey().isEmpty()) {
        // TheTVDB first; fall back to TMDB if it finds nothing and there's a key.
        tvdbSearch(name, [this, kind, name, done](const QString &url, const QString &err) {
            if (!url.isEmpty() || m_library->tmdbKey().isEmpty())
                done(url, err);
            else
                tmdbSearch(kind, name, done);
        });
    } else if (!m_library->tmdbKey().isEmpty()) {
        tmdbSearch(kind, name, done);
    } else {
        done(QString(), QStringLiteral("Add a TMDB or TheTVDB key in settings to look up covers."));
    }
}

void ArtFinder::tmdbSearch(const QString &kind, const QString &name,
                           std::function<void(const QString &, const QString &)> done)
{
    const QString key = m_library->tmdbKey();
    const bool movie = kind == QLatin1String("movie");
    const auto titleYear = movie ? splitYear(name) : QPair<QString, QString>{name, QString()};
    QUrl url(QStringLiteral("https://api.themoviedb.org/3/search/%1").arg(movie ? QStringLiteral("movie") : QStringLiteral("tv")));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), titleYear.first);
    if (!titleYear.second.isEmpty())
        q.addQueryItem(QStringLiteral("year"), titleYear.second);
    QNetworkRequest req;
    // TMDB gives two kinds of key: the short "API key" and the long "read access token".
    if (key.size() > 60) {
        req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    } else {
        q.addQueryItem(QStringLiteral("api_key"), key);
    }
    url.setQuery(q);
    req.setUrl(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 401) {
            done(QString(), QStringLiteral("The Movie Database didn't accept the key in settings."));
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(QString(), reply->errorString());
            return;
        }
        const QJsonArray results = QJsonDocument::fromJson(reply->readAll()).object()
                                       .value(QStringLiteral("results")).toArray();
        for (const QJsonValue &v : results) {
            const QString poster = v.toObject().value(QStringLiteral("poster_path")).toString();
            if (!poster.isEmpty()) {
                done(kTmdbImages + poster, QString());
                return;
            }
        }
        done(QString(), QStringLiteral("No match on The Movie Database."));
    });
}

void ArtFinder::tvdbSearch(const QString &name, std::function<void(const QString &, const QString &)> done, bool retried)
{
    if (m_tvdbToken.isEmpty()) {
        // TheTVDB v4: trade the key for a token first.
        QNetworkRequest login(QUrl(QStringLiteral("https://api4.thetvdb.com/v4/login")));
        login.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        login.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        login.setTransferTimeout(20000);
        QJsonObject body;
        body.insert(QStringLiteral("apikey"), m_library->tvdbKey());
        QNetworkReply *reply = m_net.post(login, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, name, done] {
            reply->deleteLater();
            m_tvdbToken = QJsonDocument::fromJson(reply->readAll()).object()
                              .value(QStringLiteral("data")).toObject().value(QStringLiteral("token")).toString();
            if (m_tvdbToken.isEmpty()) {
                done(QString(), QStringLiteral("TheTVDB didn't accept the key in settings."));
                return;
            }
            tvdbSearch(name, done, true);
        });
        return;
    }
    QUrl url(QStringLiteral("https://api4.thetvdb.com/v4/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), name);
    q.addQueryItem(QStringLiteral("type"), QStringLiteral("series"));
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", "Bearer " + m_tvdbToken.toUtf8());
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, name, done, retried] {
        reply->deleteLater();
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 401 && !retried) {   // token expired: log in again once
            m_tvdbToken.clear();
            tvdbSearch(name, done, true);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(QString(), reply->errorString());
            return;
        }
        const QJsonArray data = QJsonDocument::fromJson(reply->readAll()).object()
                                    .value(QStringLiteral("data")).toArray();
        for (const QJsonValue &v : data) {
            const QJsonObject o = v.toObject();
            const QString img = o.value(QStringLiteral("image_url")).toString();
            if (!img.isEmpty()) {
                done(img, QString());
                return;
            }
        }
        done(QString(), QStringLiteral("No match on TheTVDB."));
    });
}

// ---------------------------------------------------------------------------
// Official names: TV shows and episode titles from TheTVDB (TMDB as a backup),
// movie titles from TMDB. Saved in video-names.json; the files keep their names.

void ArtFinder::tvdbGet(const QUrl &url, JsonCallback done, bool retried)
{
    if (m_tvdbToken.isEmpty()) {
        QNetworkRequest login(QUrl(QStringLiteral("https://api4.thetvdb.com/v4/login")));
        login.setHeader(QNetworkRequest::ContentTypeHeader, QStringLiteral("application/json"));
        login.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        login.setTransferTimeout(20000);
        QJsonObject body;
        body.insert(QStringLiteral("apikey"), m_library->tvdbKey());
        QNetworkReply *reply = m_net.post(login, QJsonDocument(body).toJson(QJsonDocument::Compact));
        connect(reply, &QNetworkReply::finished, this, [this, reply, url, done] {
            reply->deleteLater();
            m_tvdbToken = QJsonDocument::fromJson(reply->readAll()).object()
                              .value(QStringLiteral("data")).toObject().value(QStringLiteral("token")).toString();
            if (m_tvdbToken.isEmpty()) {
                done(QJsonObject(), QStringLiteral("TheTVDB didn't accept the key in settings."));
                return;
            }
            tvdbGet(url, done, true);
        });
        return;
    }
    QNetworkRequest req(url);
    req.setRawHeader("Authorization", "Bearer " + m_tvdbToken.toUtf8());
    req.setRawHeader("Accept", "application/json");
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [this, reply, url, done, retried] {
        reply->deleteLater();
        const int http = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        if (http == 401 && !retried) {
            m_tvdbToken.clear();
            tvdbGet(url, done, true);
            return;
        }
        if (reply->error() != QNetworkReply::NoError) {
            done(QJsonObject(), reply->errorString());
            return;
        }
        done(QJsonDocument::fromJson(reply->readAll()).object(), QString());
    });
}

void ArtFinder::tmdbGet(const QString &path, QUrlQuery q, JsonCallback done)
{
    const QString key = m_library->tmdbKey();
    QNetworkRequest req;
    if (key.size() > 60)
        req.setRawHeader("Authorization", "Bearer " + key.toUtf8());
    else
        q.addQueryItem(QStringLiteral("api_key"), key);
    QUrl url(QStringLiteral("https://api.themoviedb.org/3") + path);
    url.setQuery(q);
    req.setUrl(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setRawHeader("Accept", "application/json");
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, done] {
        reply->deleteLater();
        if (reply->error() != QNetworkReply::NoError) {
            done(QJsonObject(), reply->errorString());
            return;
        }
        done(QJsonDocument::fromJson(reply->readAll()).object(), QString());
    });
}

void ArtFinder::namesNext()
{
    if (m_nameQueue.isEmpty()) {
        m_namesActive = false;
        return;
    }
    m_namesActive = true;
    const auto job = m_nameQueue.takeFirst();
    const QString kind = job.first, key = job.second;
    m_nameTried.insert(kind + QLatin1Char(':') + key);

    auto next = [this](bool) { namesNext(); };

    if (kind == QLatin1String("tv")) {
        if (!m_library->tvdbKey().isEmpty()) {
            tvNamesFromTvdb(key, [this, key, next](bool found) {
                if (!found && !m_library->tmdbKey().isEmpty())
                    tvNamesFromTmdb(key, next);
                else
                    next(found);
            });
        } else {
            tvNamesFromTmdb(key, next);
        }
        return;
    }

    // movie: TMDB title for "Some Movie (2005)" / "Some.Movie.2005"
    const auto ty = splitYear(key);
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), ty.first);
    if (!ty.second.isEmpty())
        q.addQueryItem(QStringLiteral("year"), ty.second);
    tmdbGet(QStringLiteral("/search/movie"), q, [this, key, next](const QJsonObject &root, const QString &err) {
        if (!err.isEmpty()) { next(false); return; }   // network trouble: try again next scan
        const QJsonArray results = root.value(QStringLiteral("results")).toArray();
        const QString name = results.isEmpty() ? QString()
            : results.first().toObject().value(QStringLiteral("title")).toString();
        m_library->setVideoNames(QStringLiteral("movie"), key, name, QJsonObject());
        next(!name.isEmpty());
    });
}

void ArtFinder::tvNamesFromTvdb(const QString &key, std::function<void(bool)> done)
{
    QUrl url(QStringLiteral("https://api4.thetvdb.com/v4/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), key);
    q.addQueryItem(QStringLiteral("type"), QStringLiteral("series"));
    url.setQuery(q);
    tvdbGet(url, [this, key, done](const QJsonObject &root, const QString &err) {
        if (!err.isEmpty()) { done(false); return; }
        const QJsonArray data = root.value(QStringLiteral("data")).toArray();
        if (data.isEmpty()) {
            if (m_library->tmdbKey().isEmpty())
                m_library->setVideoNames(QStringLiteral("tv"), key, QString(), QJsonObject());
            done(false);
            return;
        }
        const QJsonObject hit = data.first().toObject();
        QString id = hit.value(QStringLiteral("tvdb_id")).toString();
        if (id.isEmpty())
            id = hit.value(QStringLiteral("id")).toString().remove(QStringLiteral("series-"));
        QString name = hit.value(QStringLiteral("translations")).toObject().value(QStringLiteral("eng")).toString();
        if (name.isEmpty())
            name = hit.value(QStringLiteral("name")).toString();
        tvdbEpisodePage(key, name, id, 0, QJsonObject(), true, done);
    });
}

void ArtFinder::tvdbEpisodePage(const QString &key, const QString &name, const QString &id, int page,
                                QJsonObject eps, bool english, std::function<void(bool)> done)
{
    QUrl url(QStringLiteral("https://api4.thetvdb.com/v4/series/%1/episodes/default%2")
                 .arg(id, english ? QStringLiteral("/eng") : QString()));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("page"), QString::number(page));
    url.setQuery(q);
    tvdbGet(url, [this, key, name, id, page, eps, english, done](const QJsonObject &root, const QString &err) mutable {
        if (!err.isEmpty()) {
            if (english && page == 0) {   // no English list: use the show's own language
                tvdbEpisodePage(key, name, id, 0, eps, false, done);
                return;
            }
            m_library->setVideoNames(QStringLiteral("tv"), key, name, eps);
            done(!name.isEmpty());
            return;
        }
        const QJsonObject data = root.value(QStringLiteral("data")).toObject();
        for (const QJsonValue &v : data.value(QStringLiteral("episodes")).toArray()) {
            const QJsonObject e = v.toObject();
            const QString title = e.value(QStringLiteral("name")).toString();
            if (!title.isEmpty())
                eps.insert(QStringLiteral("%1:%2").arg(e.value(QStringLiteral("seasonNumber")).toInt())
                                                   .arg(e.value(QStringLiteral("number")).toInt()), title);
        }
        const QJsonValue more = root.value(QStringLiteral("links")).toObject().value(QStringLiteral("next"));
        if (!more.isNull() && !more.toString().isEmpty() && page < 30) {
            tvdbEpisodePage(key, name, id, page + 1, eps, english, done);
            return;
        }
        m_library->setVideoNames(QStringLiteral("tv"), key, name, eps);
        done(true);
    });
}

void ArtFinder::tvNamesFromTmdb(const QString &key, std::function<void(bool)> done)
{
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("query"), key);
    tmdbGet(QStringLiteral("/search/tv"), q, [this, key, done](const QJsonObject &root, const QString &err) {
        if (!err.isEmpty()) { done(false); return; }
        const QJsonArray results = root.value(QStringLiteral("results")).toArray();
        if (results.isEmpty()) {
            m_library->setVideoNames(QStringLiteral("tv"), key, QString(), QJsonObject());
            done(false);
            return;
        }
        const QJsonObject hit = results.first().toObject();
        tmdbSeasons(key, hit.value(QStringLiteral("name")).toString(), hit.value(QStringLiteral("id")).toInt(),
                    m_library->seasonsOfShowKey(key), QJsonObject(), done);
    });
}

void ArtFinder::tmdbSeasons(const QString &key, const QString &name, int id, QList<int> seasons,
                            QJsonObject eps, std::function<void(bool)> done)
{
    if (seasons.isEmpty()) {
        m_library->setVideoNames(QStringLiteral("tv"), key, name, eps);
        done(true);
        return;
    }
    const int season = seasons.takeFirst();
    tmdbGet(QStringLiteral("/tv/%1/season/%2").arg(id).arg(season), QUrlQuery(),
            [this, key, name, id, seasons, eps, season, done](const QJsonObject &root, const QString &) mutable {
        for (const QJsonValue &v : root.value(QStringLiteral("episodes")).toArray()) {
            const QJsonObject e = v.toObject();
            const QString title = e.value(QStringLiteral("name")).toString();
            if (!title.isEmpty())
                eps.insert(QStringLiteral("%1:%2").arg(season).arg(e.value(QStringLiteral("episode_number")).toInt()), title);
        }
        tmdbSeasons(key, name, id, seasons, eps, done);
    });
}

// ---------------------------------------------------------------------------
// Audiobooks: Audible's public catalog (what Audiobookshelf uses; no key) gives
// the series, the book's number in it and a cover; Open Library covers books
// Audible doesn't have.

namespace {
// "The Way of Kings (Unabridged) [Part 1]" -> "The Way of Kings"
QString searchTitle(QString t)
{
    static const QRegularExpression brackets(QStringLiteral("\\s*[\\(\\[][^\\)\\]]*[\\)\\]]"));
    t.remove(brackets);
    return t.simplified();
}
} // namespace

void ArtFinder::findBookInfo(bool all)
{
    for (const QVariant &v : m_library->booksNeedingInfo(all))
        m_bookQueue.append(v);
    if (!m_booksActive) {
        m_booksFound = 0;
        bookNext();
    }
}

void ArtFinder::bookNext()
{
    if (m_bookQueue.isEmpty()) {
        m_booksActive = false;
        if (!m_posterActive && !m_bulkActive)
            setStatus(QString());
        return;
    }
    m_booksActive = true;
    const QVariantMap book = m_bookQueue.takeFirst().toMap();
    const QString infoKey = book.value(QStringLiteral("infoKey")).toString();
    const QString title = searchTitle(book.value(QStringLiteral("title")).toString());
    QString author = book.value(QStringLiteral("author")).toString();
    if (author.compare(QLatin1String("Unknown Author"), Qt::CaseInsensitive) == 0)
        author.clear();
    const bool hasCover = book.value(QStringLiteral("hasCover")).toBool();
    setStatus(QStringLiteral("looking up \"%1\"...").arg(title));

    // Save what we found; fetch the cover if the book doesn't have its own.
    auto finish = [this, infoKey, hasCover](QVariantMap info, const QString &coverUrl) {
        auto save = [this, infoKey, info]() mutable {
            m_library->setBookInfo(infoKey, info);
            QTimer::singleShot(400, this, &ArtFinder::bookNext);   // gentle on the servers
        };
        if (coverUrl.isEmpty() || hasCover) {
            save();
            return;
        }
        fetchCover(QUrl(coverUrl), [this, infoKey, save](const QByteArray &data) mutable {
            QImage img;
            if (!data.isEmpty() && img.loadFromData(data)) {
                if (img.width() > 1000 || img.height() > 1000)
                    img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                img.convertToFormat(QImage::Format_RGB32).save(m_library->bookCoverPath(infoKey), "JPG", 90);
                ++m_booksFound;
            }
            save();
        });
    };

    // Open Library: covers only.
    auto openLibrary = [this, title, author, finish](QVariantMap info) {
        QUrl url(QStringLiteral("https://openlibrary.org/search.json"));
        QUrlQuery q;
        q.addQueryItem(QStringLiteral("title"), title);
        if (!author.isEmpty())
            q.addQueryItem(QStringLiteral("author"), author);
        q.addQueryItem(QStringLiteral("limit"), QStringLiteral("5"));
        q.addQueryItem(QStringLiteral("fields"), QStringLiteral("title,author_name,cover_i"));
        url.setQuery(q);
        QNetworkRequest req(url);
        req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [reply, info, finish]() mutable {
            reply->deleteLater();
            QString cover;
            for (const QJsonValue &v : QJsonDocument::fromJson(reply->readAll()).object()
                                           .value(QStringLiteral("docs")).toArray()) {
                const int id = v.toObject().value(QStringLiteral("cover_i")).toInt();
                if (id > 0) {
                    cover = QStringLiteral("https://covers.openlibrary.org/b/id/%1-L.jpg").arg(id);
                    break;
                }
            }
            if (!cover.isEmpty() && info.value(QStringLiteral("source")).toString().isEmpty())
                info.insert(QStringLiteral("source"), QStringLiteral("openlibrary"));
            finish(info, cover);
        });
    };

    // Audible first.
    QUrl url(QStringLiteral("https://api.audible.com/1.0/catalog/products"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("title"), title);
    if (!author.isEmpty())
        q.addQueryItem(QStringLiteral("author"), author);
    q.addQueryItem(QStringLiteral("response_groups"), QStringLiteral("media,series,contributors"));
    q.addQueryItem(QStringLiteral("image_sizes"), QStringLiteral("500,1000"));
    q.addQueryItem(QStringLiteral("num_results"), QStringLiteral("5"));
    url.setQuery(q);
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, title, openLibrary, finish] {
        reply->deleteLater();
        const QJsonArray products = QJsonDocument::fromJson(reply->readAll()).object()
                                        .value(QStringLiteral("products")).toArray();
        // The closest title wins; otherwise Audible's first answer.
        QJsonObject pick;
        for (const QJsonValue &v : products) {
            const QJsonObject p = v.toObject();
            if (searchTitle(p.value(QStringLiteral("title")).toString()).compare(title, Qt::CaseInsensitive) == 0) {
                pick = p;
                break;
            }
        }
        if (pick.isEmpty() && !products.isEmpty())
            pick = products.first().toObject();

        QVariantMap info;
        if (pick.isEmpty()) {
            openLibrary(info);
            return;
        }
        info.insert(QStringLiteral("source"), QStringLiteral("audible"));
        info.insert(QStringLiteral("asin"), pick.value(QStringLiteral("asin")).toString());
        // A book can be in several series ("The Cosmere", "The Stormlight Archive"):
        // use the one that gives it a number.
        QJsonObject series;
        for (const QJsonValue &s : pick.value(QStringLiteral("series")).toArray()) {
            const QJsonObject o = s.toObject();
            if (!o.value(QStringLiteral("sequence")).toString().isEmpty()) {
                series = o;
                break;
            }
            if (series.isEmpty())
                series = o;
        }
        if (!series.isEmpty()) {
            info.insert(QStringLiteral("series"), series.value(QStringLiteral("title")).toString());
            info.insert(QStringLiteral("seq"), series.value(QStringLiteral("sequence")).toString());
        }
        const QJsonObject images = pick.value(QStringLiteral("product_images")).toObject();
        const QString cover = images.value(QStringLiteral("1000")).toString().isEmpty()
            ? images.value(QStringLiteral("500")).toString() : images.value(QStringLiteral("1000")).toString();
        if (cover.isEmpty())
            openLibrary(info);
        else
            finish(info, cover);
    });
}

// ---------------------------------------------------------------------------
// Covers for requested albums: the first MusicBrainz match that has a cover.

QString ArtFinder::requestArtPath(const QString &key) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/request-art");
    return dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex()) + QStringLiteral(".jpg");
}

void ArtFinder::requestArtMissing(const QString &key)
{
    m_requestMiss.insert(key, QDateTime::currentSecsSinceEpoch());
    m_requestCoverBusy.remove(key);
}

void ArtFinder::cacheRequestArt(const QString &key, const QUrl &url, std::function<void(bool)> fallback)
{
    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_net.get(req);   // redirects (archive.org, upload.wikimedia.org) are followed
    connect(reply, &QNetworkReply::finished, this, [this, reply, key, url, fallback] {
        reply->deleteLater();
        const QByteArray data = reply->readAll();
        QImage img;
        if (reply->error() != QNetworkReply::NoError || !img.loadFromData(data)) {
            if (fallback) { fallback(false); return; }
            requestArtMissing(key);
            return;
        }
        const QString path = requestArtPath(key);
        QDir().mkpath(QFileInfo(path).absolutePath());
        if (img.width() > 500 || img.height() > 500)
            img = img.scaled(500, 500, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        if (!img.convertToFormat(QImage::Format_RGB32).save(path, "JPG", 88)) {
            requestArtMissing(key);
            return;
        }
        m_requestCovers.insert(key, QUrl::fromLocalFile(path).toString());
        m_requestCoverBusy.remove(key);
        ++m_requestCoverRev;
        saveRequestCovers();
        emit requestCoversChanged();
    });
}

// A cached answer, a web link still to download, or "" (and starts a look-up).
// Nothing found / network trouble: looked up again after 6 hours.
QString ArtFinder::requestCover(const QString &artist, const QString &album, bool either)
{
    const QString key = artist.trimmed().toLower() + QLatin1Char('|') + album.trimmed().toLower();
    const auto it = m_requestCovers.constFind(key);
    if (it != m_requestCovers.constEnd()) {
        if (it->startsWith(QLatin1String("file:")) && QFile::exists(QUrl(*it).toLocalFile()))
            return *it;
        if (it->startsWith(QLatin1String("http")) && !m_requestCoverBusy.contains(key)) {
            m_requestCoverBusy.insert(key);            // found before this version: download it now
            const QString web = *it;
            cacheRequestArt(key, QUrl(web), [this, key](bool) { m_requestCoverBusy.remove(key); });
            return web;
        }
        if (it->startsWith(QLatin1String("http")))
            return *it;
    }
    if (m_requestCoverBusy.contains(key) || album.trimmed().isEmpty())
        return QString();
    if (QDateTime::currentSecsSinceEpoch() - m_requestMiss.value(key, 0) < 6 * 3600)
        return QString();
    m_requestCoverBusy.insert(key);
    lookupRequestCover(key, artist.trimmed(), album.trimmed(), either, false);
    return QString();
}

QString ArtFinder::artistPicture(const QString &artist, const QString &hint)
{
    const QString name = artist.trimmed();
    const QString key = QStringLiteral("artist:") + name.toLower();
    const auto it = m_requestCovers.constFind(key);
    if (it != m_requestCovers.constEnd() && QFile::exists(QUrl(*it).toLocalFile()))
        return *it;
    if (name.isEmpty() || m_requestCoverBusy.contains(key))
        return QString();
    if (QDateTime::currentSecsSinceEpoch() - m_requestMiss.value(key, 0) < 6 * 3600)
        return QString();
    m_requestCoverBusy.insert(key);
    if (hint.startsWith(QLatin1String("http")))
        cacheRequestArt(key, QUrl(hint), [this, key, name](bool) { lookupArtistPicture(key, name); });
    else
        lookupArtistPicture(key, name);
    return QString();
}

// MusicBrainz finds the artist, its Wikidata link names their photo on Wikimedia Commons.
void ArtFinder::lookupArtistPicture(const QString &key, const QString &artist)
{
    QUrl search(QStringLiteral("https://musicbrainz.org/ws/2/artist/"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("fmt"), QStringLiteral("json"));
    q.addQueryItem(QStringLiteral("limit"), QStringLiteral("3"));
    q.addQueryItem(QStringLiteral("query"), QStringLiteral("artist:\"%1\"").arg(QString(artist).remove(QLatin1Char('"'))));
    search.setQuery(q);
    mbGet(search, [this, key](const QByteArray &data, const QString &error) {
        if (!error.isEmpty()) { requestArtMissing(key); return; }
        const QJsonArray artists = QJsonDocument::fromJson(data).object().value(QStringLiteral("artists")).toArray();
        if (artists.isEmpty() || artists.first().toObject().value(QStringLiteral("score")).toInt() < 90) {
            requestArtMissing(key);
            return;
        }
        const QString mbid = artists.first().toObject().value(QStringLiteral("id")).toString();
        mbGet(QUrl(QStringLiteral("https://musicbrainz.org/ws/2/artist/%1?fmt=json&inc=url-rels").arg(mbid)),
              [this, key](const QByteArray &data, const QString &error) {
            QString qid;
            if (error.isEmpty()) {
                for (const QJsonValue &v : QJsonDocument::fromJson(data).object().value(QStringLiteral("relations")).toArray()) {
                    const QJsonObject r = v.toObject();
                    if (r.value(QStringLiteral("type")).toString() == QLatin1String("wikidata"))
                        qid = r.value(QStringLiteral("url")).toObject().value(QStringLiteral("resource")).toString().section(QLatin1Char('/'), -1);
                }
            }
            if (qid.isEmpty()) { requestArtMissing(key); return; }
            QNetworkRequest req(QUrl(QStringLiteral("https://www.wikidata.org/wiki/Special:EntityData/%1.json").arg(qid)));
            req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
            req.setTransferTimeout(20000);
            QNetworkReply *reply = m_net.get(req);
            connect(reply, &QNetworkReply::finished, this, [this, reply, key, qid] {
                reply->deleteLater();
                const QJsonObject ent = QJsonDocument::fromJson(reply->readAll()).object()
                    .value(QStringLiteral("entities")).toObject();
                const QJsonObject item = ent.value(qid).toObject().isEmpty() && !ent.isEmpty()
                    ? ent.begin()->toObject() : ent.value(qid).toObject();
                const QJsonArray p18 = item.value(QStringLiteral("claims")).toObject().value(QStringLiteral("P18")).toArray();
                const QString file = p18.isEmpty() ? QString()
                    : p18.first().toObject().value(QStringLiteral("mainsnak")).toObject()
                        .value(QStringLiteral("datavalue")).toObject().value(QStringLiteral("value")).toString();
                if (file.isEmpty()) { requestArtMissing(key); return; }
                QUrl pic(QStringLiteral("https://commons.wikimedia.org/wiki/Special:FilePath/")
                         + QString(file).replace(QLatin1Char(' '), QLatin1Char('_')));
                pic.setQuery(QStringLiteral("width=400"));
                cacheRequestArt(key, pic);
            });
        });
    });
}

void ArtFinder::lookupRequestCover(const QString &key, const QString &artist, const QString &album,
                                   bool either, bool swapped)
{
    mbSearch(artist, album, [this, key, artist, album, either, swapped](const QVariantList &list, const QString &error) {
        if (!error.isEmpty()) {          // network trouble: try again in a while
            requestArtMissing(key);
            return;
        }
        if (list.isEmpty()) {
            if (either && !swapped) {    // "X - Y" could be album - artist
                lookupRequestCover(key, album, artist, either, true);
                return;
            }
            requestArtMissing(key);
            return;
        }
        const QVariantMap best = list.first().toMap();
        resolveCover(best.value(QStringLiteral("groupId")).toString(),
                     best.value(QStringLiteral("releaseIds")).toStringList(), true,
                     [this, key](const QString &kind, const QString &id) {
            if (id.isEmpty()) { requestArtMissing(key); return; }
            cacheRequestArt(key, QUrl(coverUrl(kind, id, 250)));
        });
    });
}

void ArtFinder::saveRequestCovers() const
{
    QJsonObject o;
    for (auto it = m_requestCovers.constBegin(); it != m_requestCovers.constEnd(); ++it)
        o.insert(it.key(), it.value());
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    QSaveFile f(dir + QStringLiteral("/request-covers.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

// ---------------------------------------------------------------------------
// Book covers: every book without one, or one you pick.

void ArtFinder::findMissingBookCovers()
{
    for (const QVariant &v : m_library->booksNeedingInfo(true)) {
        const QVariantMap b = v.toMap();
        if (!b.value(QStringLiteral("hasCover")).toBool()
            && !QFileInfo::exists(m_library->bookCoverPath(b.value(QStringLiteral("infoKey")).toString())))
            m_bookQueue.append(v);
    }
    if (!m_booksActive) {
        m_booksFound = 0;
        bookNext();
    }
}

void ArtFinder::searchBookCovers(const QString &title, const QString &author)
{
    struct Pending { QVariantList audible, openLibrary; int left = 2; };
    auto pending = std::make_shared<Pending>();
    auto done = [this, pending, title, author] {
        if (--pending->left > 0)
            return;
        emit bookCoverResults(title, author, pending->audible + pending->openLibrary);
    };
    const QString t = searchTitle(title);
    QString a = author;
    if (a.compare(QLatin1String("Unknown Author"), Qt::CaseInsensitive) == 0)
        a.clear();

    QUrl au(QStringLiteral("https://api.audible.com/1.0/catalog/products"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("title"), t);
    if (!a.isEmpty())
        q.addQueryItem(QStringLiteral("author"), a);
    q.addQueryItem(QStringLiteral("response_groups"), QStringLiteral("media,contributors,product_desc"));
    q.addQueryItem(QStringLiteral("image_sizes"), QStringLiteral("252,500,1000"));
    q.addQueryItem(QStringLiteral("num_results"), QStringLiteral("12"));
    au.setQuery(q);
    QNetworkRequest req(au);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *r1 = m_net.get(req);
    connect(r1, &QNetworkReply::finished, this, [r1, pending, done] {
        r1->deleteLater();
        for (const QJsonValue &v : QJsonDocument::fromJson(r1->readAll()).object().value(QStringLiteral("products")).toArray()) {
            const QJsonObject p = v.toObject();
            const QJsonObject img = p.value(QStringLiteral("product_images")).toObject();
            QString big = img.value(QStringLiteral("1000")).toString();
            if (big.isEmpty()) big = img.value(QStringLiteral("500")).toString();
            if (big.isEmpty()) continue;
            QStringList authors;
            for (const QJsonValue &x : p.value(QStringLiteral("authors")).toArray())
                authors << x.toObject().value(QStringLiteral("name")).toString();
            QVariantMap m;
            m.insert(QStringLiteral("cover"), big);
            m.insert(QStringLiteral("thumb"), img.value(QStringLiteral("252")).toString().isEmpty() ? big : img.value(QStringLiteral("252")).toString());
            m.insert(QStringLiteral("title"), p.value(QStringLiteral("title")).toString());
            m.insert(QStringLiteral("artist"), authors.join(QStringLiteral(", ")));
            m.insert(QStringLiteral("year"), p.value(QStringLiteral("release_date")).toString().left(4));
            m.insert(QStringLiteral("hasCover"), true);
            m.insert(QStringLiteral("source"), QStringLiteral("Audible"));
            pending->audible.append(m);
        }
        done();
    });

    QUrl ol(QStringLiteral("https://openlibrary.org/search.json"));
    QUrlQuery q2;
    q2.addQueryItem(QStringLiteral("title"), t);
    if (!a.isEmpty())
        q2.addQueryItem(QStringLiteral("author"), a);
    q2.addQueryItem(QStringLiteral("limit"), QStringLiteral("12"));
    q2.addQueryItem(QStringLiteral("fields"), QStringLiteral("title,author_name,cover_i,first_publish_year"));
    ol.setQuery(q2);
    QNetworkRequest req2(ol);
    req2.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req2.setTransferTimeout(20000);
    QNetworkReply *r2 = m_net.get(req2);
    connect(r2, &QNetworkReply::finished, this, [r2, pending, done] {
        r2->deleteLater();
        for (const QJsonValue &v : QJsonDocument::fromJson(r2->readAll()).object().value(QStringLiteral("docs")).toArray()) {
            const QJsonObject d = v.toObject();
            const int id = d.value(QStringLiteral("cover_i")).toInt();
            if (id <= 0) continue;
            QStringList authors;
            for (const QJsonValue &x : d.value(QStringLiteral("author_name")).toArray())
                authors << x.toString();
            QVariantMap m;
            m.insert(QStringLiteral("cover"), QStringLiteral("https://covers.openlibrary.org/b/id/%1-L.jpg").arg(id));
            m.insert(QStringLiteral("thumb"), QStringLiteral("https://covers.openlibrary.org/b/id/%1-M.jpg").arg(id));
            m.insert(QStringLiteral("title"), d.value(QStringLiteral("title")).toString());
            m.insert(QStringLiteral("artist"), authors.join(QStringLiteral(", ")));
            const int y = d.value(QStringLiteral("first_publish_year")).toInt();
            m.insert(QStringLiteral("year"), y > 0 ? QString::number(y) : QString());
            m.insert(QStringLiteral("hasCover"), true);
            m.insert(QStringLiteral("source"), QStringLiteral("Open Library"));
            pending->openLibrary.append(m);
        }
        done();
    });
}

void ArtFinder::applyBookCover(const QString &infoKey, const QString &url)
{
    fetchCover(QUrl(url), [this, infoKey](const QByteArray &data) {
        QImage img;
        const bool ok = !data.isEmpty() && img.loadFromData(data);
        if (ok) {
            if (img.width() > 1000 || img.height() > 1000)
                img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
            img.convertToFormat(QImage::Format_RGB32).save(m_library->bookCoverPath(infoKey), "JPG", 90);
            m_library->useChosenBookCover(infoKey);
        }
        emit bookCoverApplied(infoKey, ok);
    });
}

bool ArtFinder::applyBookCoverFile(const QString &infoKey, const QUrl &file)
{
    QImage img(file.toLocalFile());
    if (img.isNull()) {
        emit bookCoverApplied(infoKey, false);
        return false;
    }
    if (img.width() > 1000 || img.height() > 1000)
        img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    img.convertToFormat(QImage::Format_RGB32).save(m_library->bookCoverPath(infoKey), "JPG", 90);
    m_library->useChosenBookCover(infoKey);
    emit bookCoverApplied(infoKey, true);
    return true;
}
