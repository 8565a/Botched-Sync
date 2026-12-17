// zunesync — podcast subscriptions.
// License: GPL-3.0-or-later
#include "podcasts.h"
#include <QSettings>

#include "library.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QSaveFile>
#include <QRegularExpression>
#include <QSet>
#include <QStandardPaths>
#include <QUrlQuery>
#include <QXmlStreamReader>
#include <QXmlStreamWriter>

#include <algorithm>
#include <functional>

namespace {

const QString kItunesNs = QStringLiteral("http://www.itunes.com/dtds/podcast-1.0.dtd");
const QString kPodcastNs = QStringLiteral("https://podcastindex.org/namespace/1.0");   // Podcasting 2.0
const QString kContentNs = QStringLiteral("http://purl.org/rss/1.0/modules/content/");

// Which transcript to use when a feed offers several.
int transcriptRank(const QString &type)
{
    const QString t = type.toLower();
    if (t.contains(QLatin1String("json"))) return 4;
    if (t.contains(QLatin1String("vtt"))) return 3;
    if (t.contains(QLatin1String("srt")) || t.contains(QLatin1String("subrip"))) return 2;
    if (t.contains(QLatin1String("html"))) return 1;
    return 0;   // plain text
}
const QByteArray kUserAgent = "zunesync/0.2 (Linux Zune sync; podcast client)";

QString dataFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/podcasts.json");
}

QString cleanName(const QString &name)
{
    QString out = name.trimmed();
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : out)
        if (bad.contains(c))
            c = QLatin1Char('_');
    while (out.startsWith(QLatin1Char('.')))
        out.remove(0, 1);
    return out.left(100).trimmed();
}

int parseDuration(const QString &s)
{
    int total = 0;
    for (const QString &part : s.trimmed().split(QLatin1Char(':')))
        total = total * 60 + part.toInt();
    return total;
}

QDateTime parseDate(QString s)
{
    s = s.trimmed();
    QDateTime d = QDateTime::fromString(s, Qt::RFC2822Date);
    if (!d.isValid()) {
        for (const char *zone : {" UTC", " GMT", " UT", " Z"})
            s.replace(QLatin1String(zone), QStringLiteral(" +0000"));
        d = QDateTime::fromString(s, Qt::RFC2822Date);
    }
    if (!d.isValid())
        d = QDateTime::fromString(s, Qt::ISODate);
    return d;
}

QString mmss(int seconds)
{
    if (seconds <= 0)
        return QString();
    if (seconds >= 3600)
        return QStringLiteral("%1:%2:%3").arg(seconds / 3600)
            .arg((seconds / 60) % 60, 2, 10, QLatin1Char('0')).arg(seconds % 60, 2, 10, QLatin1Char('0'));
    return QStringLiteral("%1:%2").arg(seconds / 60).arg(seconds % 60, 2, 10, QLatin1Char('0'));
}

// Every show keeps this many of its newest unplayed episodes downloaded (the
// rest are listed and stream or download on request); 5 when 5 go to the Zune.
constexpr int kAutoDownloadCount = 3;
// Automatic downloads stay on this computer only while they're among the
// newest this-many episodes of the feed. Episodes you download yourself stay.
constexpr int kKeepNewest = 5;

bool parseFeed(const QByteArray &xml, Show &show, QVector<Episode> &out, QString &error)
{
    QXmlStreamReader r(xml);
    bool inItem = false, inImage = false;
    bool inLightningValue = false, inTimeSplit = false;   // inside <podcast:value type="lightning">
    Episode cur;
    const auto text = [&r] { return r.readElementText(QXmlStreamReader::IncludeChildElements).trimmed(); };

    while (!r.atEnd()) {
        r.readNext();
        if (r.isStartElement()) {
            const QStringView name = r.name();
            const bool itunes = r.namespaceUri() == kItunesNs;
            const bool p20 = r.namespaceUri() == kPodcastNs;
            if (name == u"item") {
                inItem = true;
                cur = Episode();
            } else if (p20 && name == u"value") {
                inLightningValue = r.attributes().value(QLatin1String("type")).compare(QLatin1String("lightning"), Qt::CaseInsensitive) == 0;
                if (inLightningValue)
                    (inItem ? cur.value : show.value) = QJsonArray();   // a later block replaces an earlier one
            } else if (p20 && name == u"valueTimeSplit") {
                inTimeSplit = true;   // splits for a stretch of the episode: not used yet
            } else if (p20 && name == u"valueRecipient") {
                if (inLightningValue && !inTimeSplit) {
                    const QXmlStreamAttributes a = r.attributes();
                    QJsonObject v;
                    v.insert(QStringLiteral("name"), a.value(QLatin1String("name")).toString());
                    v.insert(QStringLiteral("type"), a.value(QLatin1String("type")).toString().toLower());
                    v.insert(QStringLiteral("address"), a.value(QLatin1String("address")).toString().trimmed());
                    v.insert(QStringLiteral("customKey"), a.value(QLatin1String("customKey")).toString());
                    v.insert(QStringLiteral("customValue"), a.value(QLatin1String("customValue")).toString());
                    v.insert(QStringLiteral("split"), a.value(QLatin1String("split")).toString().toDouble());
                    v.insert(QStringLiteral("fee"), a.value(QLatin1String("fee")).compare(QLatin1String("true"), Qt::CaseInsensitive) == 0);
                    (inItem ? cur.value : show.value).append(v);
                }
            } else if (p20 && name == u"guid" && !inItem) {
                show.podcastGuid = text();
            } else if (p20 && name == u"person") {
                const QXmlStreamAttributes a = r.attributes();
                QJsonObject p;
                p.insert(QStringLiteral("role"), a.value(QLatin1String("role")).toString().isEmpty()
                         ? QStringLiteral("host") : a.value(QLatin1String("role")).toString().toLower());
                p.insert(QStringLiteral("img"), a.value(QLatin1String("img")).toString());
                p.insert(QStringLiteral("href"), a.value(QLatin1String("href")).toString());
                p.insert(QStringLiteral("name"), text());
                (inItem ? cur.persons : show.persons).append(p);
            } else if (inItem) {
                if (p20 && name == u"chapters") {
                    cur.chaptersUrl = r.attributes().value(QLatin1String("url")).toString().trimmed();
                } else if (p20 && name == u"transcript") {
                    const QXmlStreamAttributes a = r.attributes();
                    const QString type = a.value(QLatin1String("type")).toString();
                    if (cur.transcriptUrl.isEmpty() || transcriptRank(type) > transcriptRank(cur.transcriptType)) {
                        cur.transcriptUrl = a.value(QLatin1String("url")).toString().trimmed();
                        cur.transcriptType = type;
                    }
                } else if (name == u"season" && (p20 || (itunes && cur.season == 0))) {
                    cur.season = text().toInt();
                } else if (name == u"episode" && (p20 || (itunes && cur.number == 0))) {
                    cur.number = text().toInt();
                } else if (name == u"encoded" && r.namespaceUri() == kContentNs) {
                    const QString d = text();
                    if (d.size() > cur.description.size())
                        cur.description = d;
                } else if ((name == u"description" && r.namespaceUri().isEmpty())
                           || (name == u"summary" && itunes)) {
                    const QString d = text();
                    if (d.size() > cur.description.size())
                        cur.description = d;
                } else if (name == u"image" && itunes) {
                    cur.image = r.attributes().value(QLatin1String("href")).toString();
                } else if (name == u"title" && !itunes)
                    cur.title = text();
                else if (name == u"guid")
                    cur.guid = text();
                else if (name == u"pubDate")
                    cur.date = parseDate(text());
                else if (name == u"enclosure") {
                    const QXmlStreamAttributes a = r.attributes();
                    cur.url = a.value(QLatin1String("url")).toString().trimmed();
                    cur.type = a.value(QLatin1String("type")).toString();
                    cur.size = a.value(QLatin1String("length")).toLongLong();
                } else if (name == u"duration" && itunes)
                    cur.durationSec = parseDuration(text());
            } else {
                if (p20 && name == u"funding") {
                    QJsonObject f;
                    f.insert(QStringLiteral("url"), r.attributes().value(QLatin1String("url")).toString());
                    const QString label = text();
                    f.insert(QStringLiteral("text"), label.isEmpty() ? QStringLiteral("support the show") : label);
                    show.funding.append(f);
                } else if (name == u"image" && itunes) {
                    const QString href = r.attributes().value(QLatin1String("href")).toString();
                    if (!href.isEmpty())
                        show.image = href;
                } else if (name == u"image") {
                    inImage = true;
                } else if (name == u"url" && inImage) {
                    const QString url = text();
                    if (show.image.isEmpty())
                        show.image = url;
                } else if (name == u"title" && !itunes && !inImage && show.title.isEmpty()) {
                    show.title = text();
                } else if (name == u"author" && itunes && show.author.isEmpty()) {
                    show.author = text();
                }
            }
        } else if (r.isEndElement()) {
            if (r.name() == u"item") {
                if (!cur.url.isEmpty()) {
                    if (cur.guid.isEmpty())
                        cur.guid = cur.url;
                    if (cur.title.isEmpty())
                        cur.title = QStringLiteral("untitled episode");
                    out.push_back(cur);
                }
                inItem = false;
            } else if (r.name() == u"image") {
                inImage = false;
            } else if (r.namespaceUri() == kPodcastNs && r.name() == u"value") {
                inLightningValue = false;
            } else if (r.namespaceUri() == kPodcastNs && r.name() == u"valueTimeSplit") {
                inTimeSplit = false;
            }
        }
    }
    if (out.isEmpty() && (r.hasError() || show.title.isEmpty())) {
        error = r.hasError() ? QStringLiteral("That address didn't return a podcast feed (%1).").arg(r.errorString())
                             : QStringLiteral("That address isn't a podcast feed.");
        return false;
    }
    std::stable_sort(out.begin(), out.end(), [](const Episode &a, const Episode &b) {
        return a.date > b.date;
    });
    return true;
}

QString extensionFor(const Episode &e)
{
    static const QStringList known = {
        QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("aac"), QStringLiteral("mp4"),
        QStringLiteral("m4v"), QStringLiteral("mov"), QStringLiteral("ogg"), QStringLiteral("opus"),
        QStringLiteral("wma")};
    const QString suffix = QFileInfo(QUrl(e.url).path()).suffix().toLower();
    if (known.contains(suffix))
        return suffix;
    if (e.type.contains(QLatin1String("mp4")) || e.type.contains(QLatin1String("m4a")))
        return QStringLiteral("m4a");
    return QStringLiteral("mp3");
}

} // namespace

Podcasts::Podcasts(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    m_hourly.setInterval(60 * 60 * 1000);
    connect(&m_hourly, &QTimer::timeout, this, [this] { refresh(); });
}

void Podcasts::start()
{
    load();
    bump();
    refresh();
    m_hourly.start();
}

void Podcasts::setStatus(const QString &status)
{
    if (status == m_status)
        return;
    m_status = status;
    emit statusChanged();
}

void Podcasts::bump()
{
    ++m_revision;
    m_lastBump = QDateTime::currentMSecsSinceEpoch();
    emit changed();
}

int Podcasts::showIndex(const QString &feedUrl) const
{
    for (int i = 0; i < m_shows.size(); ++i)
        if (m_shows.at(i).feedUrl == feedUrl)
            return i;
    return -1;
}

QString Podcasts::folderFor(const Show &show) const
{
    return m_library->podcastFolder() + QLatin1Char('/') + cleanName(show.title);
}

QString Podcasts::showTitleFor(const QString &feedUrl) const
{
    const int i = showIndex(feedUrl);
    return i < 0 ? QString() : m_shows.at(i).title;
}

// ---- adding and refreshing ----

void Podcasts::addPodcast(const QString &text)
{
    QString t = text.trimmed();
    if (t.isEmpty())
        return;
    if (t.startsWith(QLatin1String("feed://")))
        t.replace(0, 7, QStringLiteral("https://"));
    if (t.startsWith(QLatin1String("http://")) || t.startsWith(QLatin1String("https://")))
        subscribe(t);
    else
        search(t);
}

void Podcasts::subscribe(const QString &feedUrl)
{
    if (showIndex(feedUrl) >= 0) {
        emit problem(QStringLiteral("already subscribed"),
                     QStringLiteral("You're already subscribed to %1.").arg(showTitleFor(feedUrl)));
        return;
    }
    fetchFeed(feedUrl, true);
}

void Podcasts::unsubscribe(const QString &feedUrl)
{
    const int i = showIndex(feedUrl);
    if (i < 0)
        return;
    QQueue<Job> keep;
    for (const Job &j : std::as_const(m_queue)) {
        if (j.feedUrl == feedUrl)
            m_progress.remove(j.guid);
        else
            keep.enqueue(j);
    }
    m_queue = keep;
    if (m_download && m_current.feedUrl == feedUrl)
        m_download->abort();
    m_shows.removeAt(i);
    save();
    bump();
}

void Podcasts::refresh(const QString &feedUrl)
{
    if (!feedUrl.isEmpty()) {
        fetchFeed(feedUrl, false);
        return;
    }
    for (const Show &s : std::as_const(m_shows))
        fetchFeed(s.feedUrl, false);
}

void Podcasts::fetchFeed(const QString &feedUrl, bool isNew)
{
    if (m_pendingFeeds.contains(feedUrl))
        return;
    m_pendingFeeds.insert(feedUrl, isNew);

    QNetworkRequest req{QUrl(feedUrl)};
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(30000);
    QNetworkReply *reply = m_net.get(req);
    connect(reply, &QNetworkReply::finished, this,
            [this, reply, feedUrl, isNew] { feedFinished(reply, feedUrl, isNew); });
    setStatus(isNew ? QStringLiteral("adding podcast...") : QStringLiteral("checking for new episodes..."));
}

void Podcasts::feedFinished(QNetworkReply *reply, const QString &feedUrl, bool isNew)
{
    reply->deleteLater();
    m_pendingFeeds.remove(feedUrl);
    const bool imported = m_importing.remove(feedUrl);

    // Imports report once at the end instead of one box per feed.
    auto importDone = [this, imported](bool ok) {
        if (!imported)
            return;
        ok ? ++m_importAdded : ++m_importFailed;
        if (m_importing.isEmpty()) {
            emit importFinished(m_importAdded, m_importFailed);
            m_importAdded = m_importFailed = 0;
        }
    };
    auto done = [this] {
        if (!m_download && m_queue.isEmpty() && m_pendingFeeds.isEmpty())
            setStatus(QString());
        emit statusChanged();
    };

    if (reply->error() != QNetworkReply::NoError) {
        if (isNew && !imported)
            emit problem(QStringLiteral("couldn't add that podcast"), reply->errorString());
        importDone(false);
        done();
        return;
    }

    Show parsed;
    QVector<Episode> eps;
    QString error;
    if (!parseFeed(reply->readAll(), parsed, eps, error)) {
        if (isNew && !imported)
            emit problem(QStringLiteral("couldn't add that podcast"), error);
        importDone(false);
        done();
        return;
    }

    const QDateTime now = QDateTime::currentDateTimeUtc();
    int idx = showIndex(feedUrl);
    if (idx < 0) {
        if (!isNew) {          // unsubscribed while the feed was loading
            importDone(false);
            done();
            return;
        }
        Show s = parsed;
        s.feedUrl = feedUrl;
        if (s.title.isEmpty())
            s.title = QUrl(feedUrl).host();
        s.subscribed = now;
        s.episodes = eps;
        m_shows.push_back(s);
        idx = int(m_shows.size()) - 1;
        // Every episode in the feed is listed; only the newest few download.
        downloadNewest(idx);
    } else {
        Show &s = m_shows[idx];
        if (!parsed.author.isEmpty())
            s.author = parsed.author;
        if (!parsed.image.isEmpty())
            s.image = parsed.image;
        s.funding = parsed.funding;
        s.persons = parsed.persons;
        s.value = parsed.value;
        if (!parsed.podcastGuid.isEmpty())
            s.podcastGuid = parsed.podcastGuid;
        QHash<QString, Episode> old;
        for (const Episode &e : std::as_const(s.episodes))
            old.insert(e.guid, e);
        QSet<QString> seen;
        for (Episode &e : eps) {
            seen.insert(e.guid);
            const auto it = old.constFind(e.guid);
            if (it != old.constEnd()) {
                e.path = it->path;
                e.played = it->played;
                e.kept = it->kept;
                e.removed = it->removed;
            }
        }
        // Keep downloaded episodes that have dropped off the feed.
        for (const Episode &e : std::as_const(s.episodes))
            if (!seen.contains(e.guid) && !e.path.isEmpty())
                eps.push_back(e);
        s.episodes = eps;
    }
    m_shows[idx].lastRefresh = now;
    if (!isNew && m_shows[idx].autoDownload)
        downloadNewest(idx);    // the newest few, including any new ones since last check
    tidyShow(idx);
    save();
    bump();
    startNextDownload();
    importDone(true);
    done();
}

int Podcasts::importOpml(const QUrl &file)
{
    QFile f(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (!f.open(QIODevice::ReadOnly))
        return -1;
    const QByteArray data = f.readAll();

    // <outline ... xmlUrl="https://feed"/>, at any depth (some apps use folders).
    QStringList feeds;
    QXmlStreamReader xml(data);
    while (!xml.atEnd()) {
        xml.readNext();
        if (xml.isStartElement() && xml.name().compare(QLatin1String("outline"), Qt::CaseInsensitive) == 0) {
            for (const QXmlStreamAttribute &a : xml.attributes())
                if (a.name().compare(QLatin1String("xmlUrl"), Qt::CaseInsensitive) == 0) {
                    const QString u = a.value().toString().trimmed();
                    if (!u.isEmpty())
                        feeds << u;
                }
        }
    }
    if (feeds.isEmpty()) {   // not OPML: a plain list of feed addresses, one per line
        for (const QByteArray &line : data.split('\n')) {
            const QString u = QString::fromUtf8(line).trimmed();
            if (u.startsWith(QLatin1String("http://")) || u.startsWith(QLatin1String("https://")))
                feeds << u;
        }
    }

    int added = 0;
    QSet<QString> seen;
    for (QString u : std::as_const(feeds)) {
        if (u.startsWith(QLatin1String("feed://")))
            u.replace(0, 7, QStringLiteral("https://"));
        if (seen.contains(u.toLower()) || showIndex(u) >= 0 || m_pendingFeeds.contains(u))
            continue;
        seen.insert(u.toLower());
        m_importing.insert(u);
        fetchFeed(u, true);
        ++added;
    }
    if (added > 0)
        setStatus(QStringLiteral("adding %1 podcasts...").arg(added));
    return added;
}

bool Podcasts::exportOpml(const QUrl &file) const
{
    QString path = file.isLocalFile() ? file.toLocalFile() : file.toString();
    if (QFileInfo(path).suffix().isEmpty())
        path += QStringLiteral(".opml");
    QSaveFile f(path);
    if (!f.open(QIODevice::WriteOnly))
        return false;
    QXmlStreamWriter w(&f);
    w.setAutoFormatting(true);
    w.writeStartDocument();
    w.writeStartElement(QStringLiteral("opml"));
    w.writeAttribute(QStringLiteral("version"), QStringLiteral("2.0"));
    w.writeStartElement(QStringLiteral("head"));
    w.writeTextElement(QStringLiteral("title"), QStringLiteral("Botched Sync podcasts"));
    w.writeTextElement(QStringLiteral("dateCreated"),
                       QDateTime::currentDateTimeUtc().toString(Qt::RFC2822Date));
    w.writeEndElement();   // head
    w.writeStartElement(QStringLiteral("body"));
    for (const Show &s : m_shows) {
        w.writeEmptyElement(QStringLiteral("outline"));
        w.writeAttribute(QStringLiteral("type"), QStringLiteral("rss"));
        w.writeAttribute(QStringLiteral("text"), s.title);
        w.writeAttribute(QStringLiteral("title"), s.title);
        w.writeAttribute(QStringLiteral("xmlUrl"), s.feedUrl);
    }
    w.writeEndElement();   // body
    w.writeEndElement();   // opml
    w.writeEndDocument();
    return f.commit();
}

void Podcasts::search(const QString &term)
{
    QUrl url(QStringLiteral("https://itunes.apple.com/search"));
    QUrlQuery q;
    q.addQueryItem(QStringLiteral("media"), QStringLiteral("podcast"));
    q.addQueryItem(QStringLiteral("limit"), QStringLiteral("25"));
    q.addQueryItem(QStringLiteral("term"), term);
    url.setQuery(q);

    QNetworkRequest req(url);
    req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
    req.setTransferTimeout(20000);
    QNetworkReply *reply = m_net.get(req);
    setStatus(QStringLiteral("searching for podcasts..."));
    connect(reply, &QNetworkReply::finished, this, [this, reply, term] {
        reply->deleteLater();
        setStatus(QString());
        if (reply->error() != QNetworkReply::NoError) {
            emit problem(QStringLiteral("podcast search didn't work"), reply->errorString());
            return;
        }
        QVariantList results;
        const QJsonArray arr = QJsonDocument::fromJson(reply->readAll()).object()
                                   .value(QStringLiteral("results")).toArray();
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const QString feed = o.value(QStringLiteral("feedUrl")).toString();
            if (feed.isEmpty())
                continue;
            QVariantMap m;
            m.insert(QStringLiteral("title"), o.value(QStringLiteral("collectionName")).toString());
            m.insert(QStringLiteral("author"), o.value(QStringLiteral("artistName")).toString());
            m.insert(QStringLiteral("feedUrl"), feed);
            m.insert(QStringLiteral("image"), o.value(QStringLiteral("artworkUrl100")).toString());
            m.insert(QStringLiteral("subscribed"), showIndex(feed) >= 0);
            results.append(m);
        }
        emit searchResults(term, results);
    });
}

// ---- episodes ----

void Podcasts::download(const QString &feedUrl, const QStringList &guids)
{
    const int i = showIndex(feedUrl);
    if (i < 0)
        return;
    for (const QString &g : guids) {
        if (m_progress.contains(g)) {   // already on its way automatically: now it's yours
            for (Job &j : m_queue)
                if (j.guid == g)
                    j.manual = true;
            if (m_current.guid == g)
                m_current.manual = true;
            continue;
        }
        for (Episode &e : m_shows[i].episodes) {
            if (e.guid != g)
                continue;
            e.removed = false;
            if (e.path.isEmpty()) {
                m_queue.enqueue({feedUrl, g, true});
                m_progress.insert(g, -1);
            } else {
                e.kept = true;            // downloaded automatically before: keep it now
            }
        }
    }
    bump();
    startNextDownload();
}

void Podcasts::cancelDownloads()
{
    for (const Job &j : std::as_const(m_queue))
        m_progress.remove(j.guid);
    m_queue.clear();
    if (m_download)
        m_download->abort();
    bump();
}

void Podcasts::startNextDownload()
{
    if (m_download)
        return;
    while (!m_queue.isEmpty()) {
        m_current = m_queue.dequeue();
        const int si = showIndex(m_current.feedUrl);
        if (si < 0) {
            m_progress.remove(m_current.guid);
            continue;
        }
        const Show &show = m_shows.at(si);
        const Episode *ep = nullptr;
        for (const Episode &e : show.episodes)
            if (e.guid == m_current.guid)
                ep = &e;
        if (!ep || !ep->path.isEmpty()) {
            m_progress.remove(m_current.guid);
            continue;
        }

        const QString dir = folderFor(show);
        QDir().mkpath(dir);
        const QString base = (ep->date.isValid() ? ep->date.toString(QStringLiteral("yyyy-MM-dd ")) : QString())
                             + cleanName(ep->title);
        const QString ext = extensionFor(*ep);
        m_finalPath = dir + QLatin1Char('/') + base + QLatin1Char('.') + ext;
        for (int n = 2; QFileInfo::exists(m_finalPath); ++n)
            m_finalPath = dir + QLatin1Char('/') + base + QStringLiteral(" (%1).").arg(n) + ext;

        m_partFile.setFileName(m_finalPath + QStringLiteral(".part"));
        if (!m_partFile.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
            m_progress.remove(m_current.guid);
            emit problem(QStringLiteral("couldn't save an episode"),
                         QStringLiteral("Can't write to %1. Check your podcasts folder in settings.").arg(dir));
            continue;
        }

        QNetworkRequest req{QUrl(ep->url)};
        req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        req.setTransferTimeout(60000);
        m_download = m_net.get(req);
        m_progress.insert(m_current.guid, 0);
        setStatus(QStringLiteral("downloading \"%1\"").arg(ep->title));

        QNetworkReply *reply = m_download;
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
            m_partFile.write(reply->readAll());
        });
        connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
            if (total > 0)
                m_progress.insert(m_current.guid, int(got * 100 / total));
            if (QDateTime::currentMSecsSinceEpoch() - m_lastBump > 500)
                bump();
        });
        connect(reply, &QNetworkReply::finished, this, &Podcasts::downloadFinished);
        bump();
        return;
    }
    // Queue empty: let the collection pick up what was downloaded.
    if (m_pendingFeeds.isEmpty())
        setStatus(QString());
    m_library->rescan();
}

void Podcasts::downloadFinished()
{
    QNetworkReply *reply = m_download;
    m_download = nullptr;
    if (!reply)
        return;
    reply->deleteLater();
    m_partFile.write(reply->readAll());
    m_partFile.close();
    m_progress.remove(m_current.guid);

    const int si = showIndex(m_current.feedUrl);
    if (reply->error() != QNetworkReply::NoError || si < 0) {
        m_partFile.remove();
        if (reply->error() != QNetworkReply::OperationCanceledError && si >= 0)
            emit problem(QStringLiteral("an episode didn't download"), reply->errorString());
    } else if (QFile::rename(m_partFile.fileName(), m_finalPath)) {
        for (Episode &e : m_shows[si].episodes)
            if (e.guid == m_current.guid) {
                e.path = m_finalPath;
                e.kept = m_current.manual;
            }
        tidyShow(si);
        save();
    } else {
        m_partFile.remove();
    }
    bump();
    startNextDownload();
}

void Podcasts::deleteDownloads(const QString &feedUrl, const QStringList &guids)
{
    const int i = showIndex(feedUrl);
    if (i < 0)
        return;
    QStringList paths;
    for (Episode &e : m_shows[i].episodes) {
        if (guids.contains(e.guid) && !e.path.isEmpty()) {
            paths << e.path;
            e.path.clear();
            e.removed = true;     // you took it off: don't download it again by itself
        }
    }
    if (!paths.isEmpty())
        m_library->deleteFiles(paths);   // to the trash, like everywhere else
    save();
    bump();
}

void Podcasts::tidyShow(int showIdx)
{
    if (showIdx < 0 || showIdx >= m_shows.size())
        return;
    QStringList paths;
    QVector<Episode> &eps = m_shows[showIdx].episodes;   // newest first
    for (int i = kKeepNewest; i < eps.size(); ++i) {
        Episode &e = eps[i];
        if (!e.path.isEmpty() && !e.kept && !m_progress.contains(e.guid)) {
            paths << e.path;
            e.path.clear();
        }
    }
    if (!paths.isEmpty())
        m_library->deleteFiles(paths);   // to the trash
}

void Podcasts::setPlayed(const QString &feedUrl, const QStringList &guids, bool played)
{
    const int i = showIndex(feedUrl);
    if (i < 0)
        return;
    for (Episode &e : m_shows[i].episodes)
        if (guids.contains(e.guid))
            e.played = played;
    save();
    bump();
}

// ---- for the UI ----

QVariantList Podcasts::shows() const
{
    QVariantList out;
    for (const Show &s : m_shows) {
        int downloaded = 0;
        for (const Episode &e : s.episodes)
            if (!e.path.isEmpty())
                ++downloaded;
        QVariantMap m;
        m.insert(QStringLiteral("title"), s.title);
        m.insert(QStringLiteral("folder"), cleanName(s.title));
        m.insert(QStringLiteral("feedUrl"), s.feedUrl);
        m.insert(QStringLiteral("author"), s.author);
        m.insert(QStringLiteral("image"), s.image);
        m.insert(QStringLiteral("episodeCount"), int(s.episodes.size()));
        m.insert(QStringLiteral("downloadedCount"), downloaded);
        out.append(m);
    }
    return out;
}

QVariantMap Podcasts::showByTitle(const QString &title) const
{
    for (const QVariant &v : shows()) {
        const QVariantMap m = v.toMap();
        if (m.value(QStringLiteral("folder")).toString().compare(title, Qt::CaseInsensitive) == 0
            || m.value(QStringLiteral("title")).toString().compare(title, Qt::CaseInsensitive) == 0)
            return m;
    }
    return {};
}

QVariantList Podcasts::finishedOnZune(const QVariantList &onZune) const
{
    QVariantList out;
    const QStringList streamed = QSettings().value(QStringLiteral("podcasts/streamedOnZune")).toStringList();
    QHash<QString, QVariantList> byFeed;   // episode lists, read once per show
    for (const QVariant &v : onZune) {
        const QVariantMap z = v.toMap();
        if (!z.value(QStringLiteral("played")).toBool())
            continue;
        const QString feed = z.value(QStringLiteral("feedUrl")).toString();
        const QString from = z.value(QStringLiteral("sourceUrl")).toString();
        if (showIndex(feed) < 0)
            continue;
        if (!byFeed.contains(feed))
            byFeed.insert(feed, episodes(feed));
        for (const QVariant &e : byFeed.value(feed)) {
            QVariantMap m = e.toMap();
            if (m.value(QStringLiteral("sourceUrl")).toString() != from)
                continue;
            m.insert(QStringLiteral("zuneId"), z.value(QStringLiteral("id")));
            m.insert(QStringLiteral("zuneMs"), z.value(QStringLiteral("ms")));
            m.insert(QStringLiteral("streamed"), streamed.contains(m.value(QStringLiteral("guid")).toString()));
            out.append(m);
            break;
        }
    }
    return out;
}

int Podcasts::takeZuneSpots(const QVariantList &onZune)
{
    // What the Zune said last time, so a place that moved means you listened there since.
    QSettings settings;
    const QVariantMap seen = settings.value(QStringLiteral("podcasts/zuneSpots")).toMap();
    QVariantMap now;
    QHash<QString, QVariantList> byFeed;
    int taken = 0;
    if (m_positions.isEmpty())
        loadPositions();
    for (const QVariant &v : onZune) {
        const QVariantMap z = v.toMap();
        if (!z.contains(QStringLiteral("spotMs")))
            continue;
        const QString feed = z.value(QStringLiteral("feedUrl")).toString();
        const QString from = z.value(QStringLiteral("sourceUrl")).toString();
        if (feed.isEmpty() || from.isEmpty())
            continue;
        const QString key = feed + QChar(0x1F) + from;
        const double ms = z.value(QStringLiteral("spotMs")).toDouble();
        now.insert(key, ms);
        if (z.value(QStringLiteral("played")).toBool())
            continue;   // finished there: marked played instead
        const bool known = seen.contains(key);
        if (known && qAbs(seen.value(key).toDouble() - ms) < 2000)
            continue;   // not listened to on the Zune since last time
        if (showIndex(feed) < 0)
            continue;
        if (!byFeed.contains(feed))
            byFeed.insert(feed, episodes(feed));
        for (const QVariant &e : byFeed.value(feed)) {
            const QVariantMap m = e.toMap();
            if (m.value(QStringLiteral("sourceUrl")).toString() != from)
                continue;
            const QString guid = m.value(QStringLiteral("guid")).toString();
            // first time this episode is seen on the Zune: only fill in a place we don't have
            if (!known && (ms < 5000 || m_positions.value(guid).first > 0))
                break;
            savePosition(feed, guid, ms, z.value(QStringLiteral("ms")).toDouble());
            ++taken;
            break;
        }
    }
    settings.setValue(QStringLiteral("podcasts/zuneSpots"), now);
    return taken;
}

QVariantList Podcasts::playedElsewhere(const QVariantList &onZune) const
{
    QVariantList out;
    for (const QVariant &v : onZune) {
        const QVariantMap z = v.toMap();
        if (z.value(QStringLiteral("played")).toBool())
            continue;   // finishedOnZune has those
        const int i = showIndex(z.value(QStringLiteral("feedUrl")).toString());
        if (i < 0)
            continue;
        const QString from = z.value(QStringLiteral("sourceUrl")).toString();
        for (const Episode &e : m_shows[i].episodes)
            if (e.played && !from.isEmpty() && e.url == from) {
                out.append(z);
                break;
            }
    }
    return out;
}

int Podcasts::zuneCount() const
{
    const int n = QSettings().value(QStringLiteral("podcasts/zuneCount"), 3).toInt();
    return n <= 0 ? 0 : (n >= 5 ? 5 : 3);
}

void Podcasts::setZuneCount(int n)
{
    n = n <= 0 ? 0 : (n >= 5 ? 5 : 3);
    if (n == zuneCount())
        return;
    QSettings().setValue(QStringLiteral("podcasts/zuneCount"), n);
    emit settingsChanged();
    if (n > kAutoDownloadCount) {   // get the extra episodes now
        int queued = 0;
        for (int i = 0; i < m_shows.size(); ++i)
            if (m_shows.at(i).autoDownload)
                queued += downloadNewest(i);
        if (queued > 0) {
            bump();
            startNextDownload();
        }
    }
}

int Podcasts::downloadNewest(int showIdx)
{
    if (showIdx < 0 || showIdx >= m_shows.size())
        return 0;
    const Show &s = m_shows.at(showIdx);
    const int want = qMax(kAutoDownloadCount, zuneCount());
    int counted = 0, queued = 0;
    for (const Episode &e : s.episodes) {          // newest first
        if (counted >= want)
            break;
        if (e.played || e.removed)
            continue;
        ++counted;
        if (!e.path.isEmpty() || m_progress.contains(e.guid) || e.url.isEmpty())
            continue;
        m_queue.enqueue({s.feedUrl, e.guid});
        m_progress.insert(e.guid, -1);
        ++queued;
    }
    return queued;
}

QVariantList Podcasts::zuneSyncEpisodes()
{
    QVariantList out;
    const int count = zuneCount();
    if (count <= 0)
        return out;
    int queued = 0;
    for (int i = 0; i < m_shows.size(); ++i) {
        const Show &s = m_shows.at(i);
        queued += downloadNewest(i);
        QSet<QString> ready;
        int counted = 0;
        for (const Episode &e : s.episodes) {
            if (counted >= count)
                break;
            if (e.played || e.removed)
                continue;
            ++counted;
            if (!e.path.isEmpty() && QFileInfo::exists(e.path))
                ready.insert(e.guid);
        }
        if (ready.isEmpty())
            continue;
        for (const QVariant &v : episodes(s.feedUrl))
            if (ready.contains(v.toMap().value(QStringLiteral("guid")).toString()))
                out.append(v);
    }
    if (queued > 0) {
        bump();
        startNextDownload();
    }
    return out;
}

void Podcasts::markStreamed(const QString &guid)
{
    QSettings settings;
    QStringList list = settings.value(QStringLiteral("podcasts/streamedOnZune")).toStringList();
    if (list.contains(guid))
        return;
    list.append(guid);
    while (list.size() > 2000)
        list.removeFirst();
    settings.setValue(QStringLiteral("podcasts/streamedOnZune"), list);
}

QVariantList Podcasts::episodes(const QString &feedUrl) const
{
    QVariantList out;
    const int i = showIndex(feedUrl);
    if (i < 0)
        return out;
    const Show &s = m_shows.at(i);
    for (const Episode &e : s.episodes) {
        const bool downloaded = !e.path.isEmpty() && QFileInfo::exists(e.path);
        QString state;
        if (downloaded)
            state = e.played ? QStringLiteral("downloaded · played") : QStringLiteral("downloaded");
        else if (m_progress.contains(e.guid))
            state = m_progress.value(e.guid) < 0 ? QStringLiteral("queued")
                                                 : QStringLiteral("downloading %1%").arg(m_progress.value(e.guid));
        else
            state = e.played ? QStringLiteral("played") : QStringLiteral("not downloaded");

        QVariantMap m;
        m.insert(QStringLiteral("guid"), e.guid);
        m.insert(QStringLiteral("title"), e.title);
        m.insert(QStringLiteral("artist"), e.date.isValid()
                 ? QLocale().toString(e.date.toLocalTime().date(), QLocale::ShortFormat) : QString());
        m.insert(QStringLiteral("album"), state);
        m.insert(QStringLiteral("length"), mmss(e.durationSec));
        m.insert(QStringLiteral("downloaded"), downloaded);
        m.insert(QStringLiteral("played"), e.played);
        m.insert(QStringLiteral("show"), s.title);
        m.insert(QStringLiteral("feedUrl"), s.feedUrl);
        m.insert(QStringLiteral("author"), s.author);
        m.insert(QStringLiteral("sourceUrl"), e.url);          // the episode's address in the feed (its id on the Zune)
        m.insert(QStringLiteral("ms"), double(e.durationSec) * 1000);
        m.insert(QStringLiteral("dateStamp"), e.date.isValid()
                 ? e.date.toUTC().toString(QStringLiteral("yyyyMMdd'T'HHmmss'Z'")) : QString());
        m.insert(QStringLiteral("art"), e.image.isEmpty() ? s.image : e.image);
        m.insert(QStringLiteral("showArt"), s.image);
        // Podcasting 2.0 and show notes
        m.insert(QStringLiteral("description"), e.description);
        m.insert(QStringLiteral("chaptersUrl"), e.chaptersUrl);
        m.insert(QStringLiteral("transcriptUrl"), e.transcriptUrl);
        m.insert(QStringLiteral("transcriptType"), e.transcriptType);
        m.insert(QStringLiteral("season"), e.season);
        m.insert(QStringLiteral("number"), e.number);
        m.insert(QStringLiteral("date"), e.date.isValid()
                 ? QLocale().toString(e.date.toLocalTime().date(), QLocale::LongFormat) : QString());
        m.insert(QStringLiteral("persons"), (e.persons.isEmpty() ? s.persons : e.persons).toVariantList());
        m.insert(QStringLiteral("funding"), s.funding.toVariantList());
        m.insert(QStringLiteral("value"), (e.value.isEmpty() ? s.value : e.value).toVariantList());
        m.insert(QStringLiteral("podcastGuid"), s.podcastGuid);
        m.insert(QStringLiteral("podcast"), true);
        // Downloaded episodes play from disk; others stream from the feed.
        m.insert(QStringLiteral("path"), downloaded ? e.path : e.url);
        m.insert(QStringLiteral("url"), downloaded ? QUrl::fromLocalFile(e.path).toString(QUrl::FullyEncoded) : e.url);
        out.append(m);
    }
    return out;
}

// ---- storage ----

void Podcasts::load()
{
    loadPositions();
    QFile f(dataFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonArray arr = QJsonDocument::fromJson(f.readAll()).object()
                               .value(QStringLiteral("shows")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject o = v.toObject();
        Show s;
        s.feedUrl = o.value(QStringLiteral("feedUrl")).toString();
        s.title = o.value(QStringLiteral("title")).toString();
        s.author = o.value(QStringLiteral("author")).toString();
        s.image = o.value(QStringLiteral("image")).toString();
        s.subscribed = QDateTime::fromString(o.value(QStringLiteral("subscribed")).toString(), Qt::ISODate);
        s.lastRefresh = QDateTime::fromString(o.value(QStringLiteral("lastRefresh")).toString(), Qt::ISODate);
        s.autoDownload = o.value(QStringLiteral("autoDownload")).toBool(true);
        s.funding = o.value(QStringLiteral("funding")).toArray();
        s.persons = o.value(QStringLiteral("persons")).toArray();
        s.value = o.value(QStringLiteral("value")).toArray();
        s.podcastGuid = o.value(QStringLiteral("podcastGuid")).toString();
        for (const QJsonValue &ev : o.value(QStringLiteral("episodes")).toArray()) {
            const QJsonObject eo = ev.toObject();
            Episode e;
            e.guid = eo.value(QStringLiteral("guid")).toString();
            e.title = eo.value(QStringLiteral("title")).toString();
            e.url = eo.value(QStringLiteral("url")).toString();
            e.type = eo.value(QStringLiteral("type")).toString();
            e.path = eo.value(QStringLiteral("path")).toString();
            e.date = QDateTime::fromString(eo.value(QStringLiteral("date")).toString(), Qt::ISODate);
            e.durationSec = eo.value(QStringLiteral("duration")).toInt();
            e.size = qint64(eo.value(QStringLiteral("size")).toDouble());
            e.played = eo.value(QStringLiteral("played")).toBool();
            // Downloads from before this rule existed count as yours and are kept.
            e.kept = eo.value(QStringLiteral("kept")).toBool(true);
            e.removed = eo.value(QStringLiteral("removed")).toBool(false);
            e.description = eo.value(QStringLiteral("description")).toString();
            e.image = eo.value(QStringLiteral("image")).toString();
            e.chaptersUrl = eo.value(QStringLiteral("chapters")).toString();
            e.transcriptUrl = eo.value(QStringLiteral("transcript")).toString();
            e.transcriptType = eo.value(QStringLiteral("transcriptType")).toString();
            e.season = eo.value(QStringLiteral("season")).toInt();
            e.number = eo.value(QStringLiteral("number")).toInt();
            e.persons = eo.value(QStringLiteral("persons")).toArray();
            e.value = eo.value(QStringLiteral("value")).toArray();
            s.episodes.push_back(e);
        }
        if (!s.feedUrl.isEmpty())
            m_shows.push_back(s);
    }
}

void Podcasts::save() const
{
    QJsonArray arr;
    for (const Show &s : m_shows) {
        QJsonArray eps;
        for (const Episode &e : s.episodes) {
            QJsonObject eo;
            eo.insert(QStringLiteral("guid"), e.guid);
            eo.insert(QStringLiteral("title"), e.title);
            eo.insert(QStringLiteral("url"), e.url);
            eo.insert(QStringLiteral("type"), e.type);
            eo.insert(QStringLiteral("path"), e.path);
            eo.insert(QStringLiteral("date"), e.date.toString(Qt::ISODate));
            eo.insert(QStringLiteral("duration"), e.durationSec);
            eo.insert(QStringLiteral("size"), double(e.size));
            eo.insert(QStringLiteral("played"), e.played);
            eo.insert(QStringLiteral("kept"), e.kept);
            if (e.removed)
                eo.insert(QStringLiteral("removed"), true);
            eo.insert(QStringLiteral("description"), e.description);
            eo.insert(QStringLiteral("image"), e.image);
            eo.insert(QStringLiteral("chapters"), e.chaptersUrl);
            eo.insert(QStringLiteral("transcript"), e.transcriptUrl);
            eo.insert(QStringLiteral("transcriptType"), e.transcriptType);
            eo.insert(QStringLiteral("season"), e.season);
            eo.insert(QStringLiteral("number"), e.number);
            eo.insert(QStringLiteral("persons"), e.persons);
            eo.insert(QStringLiteral("value"), e.value);
            eps.append(eo);
        }
        QJsonObject o;
        o.insert(QStringLiteral("feedUrl"), s.feedUrl);
        o.insert(QStringLiteral("title"), s.title);
        o.insert(QStringLiteral("author"), s.author);
        o.insert(QStringLiteral("image"), s.image);
        o.insert(QStringLiteral("subscribed"), s.subscribed.toString(Qt::ISODate));
        o.insert(QStringLiteral("lastRefresh"), s.lastRefresh.toString(Qt::ISODate));
        o.insert(QStringLiteral("autoDownload"), s.autoDownload);
        o.insert(QStringLiteral("funding"), s.funding);
        o.insert(QStringLiteral("persons"), s.persons);
        o.insert(QStringLiteral("value"), s.value);
        o.insert(QStringLiteral("podcastGuid"), s.podcastGuid);
        o.insert(QStringLiteral("episodes"), eps);
        arr.append(o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), 1);
    root.insert(QStringLiteral("shows"), arr);
    QSaveFile f(dataFile());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    f.commit();
}

// ---------------------------------------------------------------------------
// Podcasting 2.0 extras: chapters (JSON chapters format) and transcripts
// (Podcasting 2.0 JSON, WebVTT, SRT, HTML or plain text).

namespace {

// "00:01:02.500" / "01:02,5" / "62.5" -> ms
qint64 cueTime(QString t)
{
    t = t.trimmed().replace(QLatin1Char(','), QLatin1Char('.'));
    const QStringList parts = t.split(QLatin1Char(':'));
    double secs = 0;
    for (const QString &p : parts)
        secs = secs * 60 + p.toDouble();
    return qint64(secs * 1000);
}

QVariantList parseChapters(const QByteArray &data)
{
    QVariantList out;
    const QJsonArray arr = QJsonDocument::fromJson(data).object().value(QStringLiteral("chapters")).toArray();
    for (const QJsonValue &v : arr) {
        const QJsonObject c = v.toObject();
        if (c.contains(QStringLiteral("toc")) && !c.value(QStringLiteral("toc")).toBool(true))
            continue;   // "silent" chapter: art/link only, not in the list
        QVariantMap m;
        m.insert(QStringLiteral("start"), qint64(c.value(QStringLiteral("startTime")).toDouble() * 1000));
        m.insert(QStringLiteral("title"), c.value(QStringLiteral("title")).toString());
        m.insert(QStringLiteral("img"), c.value(QStringLiteral("img")).toString());
        m.insert(QStringLiteral("url"), c.value(QStringLiteral("url")).toString());
        out.append(m);
    }
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("start")).toLongLong() < b.toMap().value(QStringLiteral("start")).toLongLong();
    });
    return out;
}

struct Cue { qint64 start = 0, end = 0; QString text, speaker; };

// Word-by-word transcripts are joined into readable lines: a line ends at a
// sentence end, a new speaker, a pause, or about 200 characters.
QVariantList joinCues(const QVector<Cue> &cues)
{
    static const QRegularExpression sentenceEnd(QStringLiteral("[.?!…\"”]$"));
    QVariantList out;
    Cue line;
    bool open = false;
    auto flush = [&] {
        if (!open || line.text.trimmed().isEmpty()) { open = false; return; }
        QVariantMap m;
        m.insert(QStringLiteral("start"), line.start);
        m.insert(QStringLiteral("end"), line.end);
        m.insert(QStringLiteral("text"), line.text.simplified());
        m.insert(QStringLiteral("speaker"), line.speaker);
        out.append(m);
        open = false;
    };
    for (const Cue &c : cues) {
        const QString t = c.text.simplified();
        if (t.isEmpty())
            continue;
        if (open && ((!c.speaker.isEmpty() && c.speaker != line.speaker)
                     || c.start - line.end > 1500 || line.text.size() > 200))
            flush();
        if (!open) {
            line = c;
            line.text = t;
            open = true;
        } else {
            line.text += QLatin1Char(' ') + t;
            line.end = c.end;
        }
        if (sentenceEnd.match(line.text).hasMatch() && line.text.size() > 40)
            flush();
    }
    flush();
    return out;
}

QVariantList parseTranscript(const QByteArray &data, const QString &type)
{
    QVector<Cue> cues;
    const QString t = type.toLower();
    if (t.contains(QLatin1String("json"))) {
        const QJsonArray segs = QJsonDocument::fromJson(data).object().value(QStringLiteral("segments")).toArray();
        for (const QJsonValue &v : segs) {
            const QJsonObject s = v.toObject();
            Cue c;
            c.start = qint64(s.value(QStringLiteral("startTime")).toDouble() * 1000);
            c.end = qint64(s.value(QStringLiteral("endTime")).toDouble() * 1000);
            c.text = s.value(QStringLiteral("body")).toString();
            c.speaker = s.value(QStringLiteral("speaker")).toString();
            cues.push_back(c);
        }
        return joinCues(cues);
    }
    QString text = QString::fromUtf8(data);
    if (t.contains(QLatin1String("vtt")) || t.contains(QLatin1String("srt")) || t.contains(QLatin1String("subrip"))
        || text.contains(QLatin1String("-->"))) {
        static const QRegularExpression timing(QStringLiteral("^\\s*([\\d:.,]+)\\s*-->\\s*([\\d:.,]+)"));
        static const QRegularExpression voice(QStringLiteral("^<v\\s+([^>]+)>"));
        static const QRegularExpression tags(QStringLiteral("<[^>]+>"));
        const QStringList lines = text.replace(QStringLiteral("\r\n"), QStringLiteral("\n")).split(QLatin1Char('\n'));
        Cue cur;
        bool inCue = false;
        for (const QString &raw : lines) {
            const QString l = raw.trimmed();
            const QRegularExpressionMatch m = timing.match(l);
            if (m.hasMatch()) {
                if (inCue) cues.push_back(cur);
                cur = Cue();
                cur.start = cueTime(m.captured(1));
                cur.end = cueTime(m.captured(2));
                inCue = true;
            } else if (l.isEmpty()) {
                if (inCue) cues.push_back(cur);
                inCue = false;
            } else if (inCue) {
                QString body = l;
                const QRegularExpressionMatch vm = voice.match(body);
                if (vm.hasMatch())
                    cur.speaker = vm.captured(1).trimmed();
                body.remove(tags);
                // "Sam: hello" style speakers
                const int colon = body.indexOf(QLatin1Char(':'));
                const QString who = colon > 0 ? body.left(colon).trimmed() : QString();
                if (cur.speaker.isEmpty() && cur.text.isEmpty() && !who.isEmpty() && who.size() < 30
                    && who.split(QLatin1Char(' ')).size() <= 3 && who.at(0).isUpper()) {
                    cur.speaker = body.left(colon).trimmed();
                    body = body.mid(colon + 1);
                }
                cur.text += (cur.text.isEmpty() ? QString() : QStringLiteral(" ")) + body;
            }
        }
        if (inCue) cues.push_back(cur);
        return joinCues(cues);
    }
    // HTML or plain text: no times, just the words, one paragraph per line.
    if (t.contains(QLatin1String("html"))) {
        static const QRegularExpression br(QStringLiteral("<\\s*(br|/p|/div)[^>]*>"), QRegularExpression::CaseInsensitiveOption);
        static const QRegularExpression tags(QStringLiteral("<[^>]+>"));
        text.replace(br, QStringLiteral("\n")).remove(tags);
    }
    QVariantList out;
    for (const QString &para : text.split(QLatin1Char('\n'))) {
        const QString p = para.simplified();
        if (p.isEmpty())
            continue;
        QVariantMap m;
        m.insert(QStringLiteral("start"), qint64(-1));   // -1: not timed
        m.insert(QStringLiteral("end"), qint64(-1));
        m.insert(QStringLiteral("text"), p);
        m.insert(QStringLiteral("speaker"), QString());
        out.append(m);
    }
    return out;
}

} // namespace

void Podcasts::loadExtras(const QString &guid, const QString &chaptersUrl,
                          const QString &transcriptUrl, const QString &transcriptType)
{
    auto fetch = [this, guid](const QString &url, const QString &kind, std::function<QVariantList(const QByteArray &)> parse) {
        if (url.isEmpty())
            return;
        const auto hit = m_extrasCache.constFind(url);
        if (hit != m_extrasCache.constEnd()) {
            emit extrasLoaded(guid, kind, *hit);
            return;
        }
        QNetworkRequest req{QUrl(url)};
        req.setHeader(QNetworkRequest::UserAgentHeader, kUserAgent);
        req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
        req.setTransferTimeout(20000);
        QNetworkReply *reply = m_net.get(req);
        connect(reply, &QNetworkReply::finished, this, [this, reply, url, kind, guid, parse] {
            reply->deleteLater();
            if (reply->error() != QNetworkReply::NoError) {
                emit extrasLoaded(guid, kind, QVariantList());
                return;
            }
            const QVariantList items = parse(reply->readAll());
            m_extrasCache.insert(url, items);
            emit extrasLoaded(guid, kind, items);
        });
    };
    fetch(chaptersUrl, QStringLiteral("chapters"), [](const QByteArray &d) { return parseChapters(d); });
    fetch(transcriptUrl, QStringLiteral("transcript"),
          [transcriptType](const QByteArray &d) { return parseTranscript(d, transcriptType); });
}

// ---- where you stopped, shared with your phone ----

namespace {
QString positionsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/podcast-positions.json");
}
}

void Podcasts::loadPositions()
{
    QFile f(positionsPath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it) {
        const QJsonArray a = it.value().toArray();
        m_positions.insert(it.key(), {a.at(0).toDouble(), qint64(a.at(1).toDouble())});
    }
}

void Podcasts::savePositions() const
{
    QJsonObject o;
    for (auto it = m_positions.cbegin(); it != m_positions.cend(); ++it)
        o.insert(it.key(), QJsonArray{it->first, double(it->second)});
    QSaveFile f(positionsPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

double Podcasts::positionFor(const QString &guid) const
{
    if (m_positions.isEmpty())
        const_cast<Podcasts *>(this)->loadPositions();
    return m_positions.value(guid).first;
}

void Podcasts::savePosition(const QString &feedUrl, const QString &guid, double positionMs, double durationMs)
{
    if (guid.isEmpty())
        return;
    if (m_positions.isEmpty())
        loadPositions();
    // The first few seconds aren't worth keeping; the last 30 count as finished.
    double ms = positionMs;
    if (ms < 5000 || (durationMs > 0 && ms > durationMs - 30000))
        ms = 0;
    const auto old = m_positions.value(guid);
    if (qAbs(old.first - ms) < 2000 && !(ms == 0 && old.first != 0))
        return;
    const qint64 at = QDateTime::currentMSecsSinceEpoch();
    m_positions.insert(guid, {ms, at});
    savePositions();
    emit positionSaved(feedUrl, guid, ms, at);
}

void Podcasts::setPositionFrom(const QString &guid, double positionMs, qint64 at)
{
    if (guid.isEmpty())
        return;
    if (m_positions.isEmpty())
        loadPositions();
    if (m_positions.value(guid).second >= at)
        return;   // ours is newer
    m_positions.insert(guid, {positionMs, at});
    savePositions();
}

QHash<QString, QStringList> Podcasts::playedGuids(int maxPerFeed) const
{
    QHash<QString, QStringList> out;
    for (const Show &s : m_shows) {
        QStringList &l = out[s.feedUrl];
        for (const Episode &e : s.episodes)
            if (e.played && l.size() < maxPerFeed)
                l << e.guid;
    }
    return out;
}
