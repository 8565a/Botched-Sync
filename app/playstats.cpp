#include "playstats.h"

#include <QDate>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocale>
#include <QRegularExpression>
#include <QSaveFile>
#include <QSet>
#include <QStandardPaths>

#include <algorithm>

namespace {
QString statsFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/plays.json");
}
int dayOf(const QDate &d)
{
    return d.year() * 10000 + d.month() * 100 + d.day();
}
int today()
{
    return dayOf(QDate::currentDate());
}
QDate dateOf(int day)
{
    return QDate(day / 10000, (day / 100) % 100, day % 100);
}
}

PlayStats::PlayStats(QObject *parent) : QObject(parent)
{
    load();
}

QString PlayStats::identity(const QString &title, const QString &artist)
{
    static const QRegularExpression junk(QStringLiteral("[^\\p{L}\\p{N}]+"));
    return title.toLower().replace(junk, QString()) + QChar(0x1F) + artist.toLower().replace(junk, QString());
}

int PlayStats::yearOf(int day)
{
    return (day / 100) % 100 == 12 ? day / 10000 + 1 : day / 10000;
}

int PlayStats::currentYear() const
{
    return yearOf(today());
}

void PlayStats::add(const Row &row)
{
    if (row.plays <= 0 || row.title.isEmpty() || row.day <= 0)
        return;
    const QString k = QString::number(row.day) + QLatin1Char('|') + QLatin1Char(row.kind) + QLatin1Char(row.src)
                      + QLatin1Char('|') + identity(row.title, row.artist);
    auto it = m_index.constFind(k);
    if (it != m_index.constEnd() && row.kind == 'b') {   // books: time adds up, one row a day
        m_rows[it.value()].ms += row.ms;
        return;
    }
    if (it != m_index.constEnd()) {
        m_rows[it.value()].plays += row.plays;
        if (row.ms > 0) m_rows[it.value()].ms = row.ms;
        return;
    }
    m_index.insert(k, int(m_rows.size()));
    m_rows.push_back(row);
}

void PlayStats::reindex()
{
    const QVector<Row> rows = m_rows;
    m_rows.clear();
    m_index.clear();
    for (const Row &r : rows)
        add(r);
}

void PlayStats::touched()
{
    save();
    ++m_revision;
    emit changed();
}

void PlayStats::recordPlay(const QString &title, const QString &artist, const QString &album, double ms)
{
    add({today(), 's', 'c', title, artist, album, ms, 1});
    touched();
}

void PlayStats::recordBookTime(const QString &book, const QString &author, double ms)
{
    if (ms < 1000 || book.isEmpty())
        return;
    add({today(), 'b', 'c', book, author, QString(), ms, 1});
    touched();
}

void PlayStats::recordListen(const QString &kind, const QString &title, const QString &group, double ms)
{
    const char k = kind == QLatin1String("podcast") ? 'p' : kind == QLatin1String("movie") ? 'm' : 't';
    add({today(), k, 'c', title, group, QString(), ms, 1});
    touched();
}

int PlayStats::zuneCounts(const QString &zuneName, const QVariantList &songs)
{
    const bool first = !m_zuneSeen.contains(zuneName);
    QHash<QString, int> &seen = m_zuneSeen[zuneName];
    int added = 0;
    const int day = today();
    for (const QVariant &v : songs) {
        const QVariantMap s = v.toMap();
        const QString title = s.value(QStringLiteral("title")).toString();
        const QString artist = s.value(QStringLiteral("artist")).toString();
        const int count = s.value(QStringLiteral("plays")).toInt();
        const bool book = s.value(QStringLiteral("kind")).toString() == QLatin1String("audiobook");
        const QString id = (book ? QStringLiteral("b:") : QString()) + identity(title, artist);
        const auto it = seen.constFind(id);
        int fresh = 0;
        if (!first)
            fresh = it == seen.constEnd() ? count                       // new on the Zune since last time
                  : count >= it.value() ? count - it.value()
                  : count;                                              // the count started over
        seen.insert(id, count);
        if (fresh > 0 && book) {   // a part of a book: its length for each play
            add({day, 'b', 'z', artist, QString(), QString(), s.value(QStringLiteral("ms")).toDouble() * fresh, 1});
        } else if (fresh > 0) {
            add({day, 's', 'z', title, artist, s.value(QStringLiteral("album")).toString(),
                 s.value(QStringLiteral("ms")).toDouble(), fresh});
            added += fresh;
        }
    }
    touched();
    return added;
}

void PlayStats::zunePodcasts(const QVariantList &episodes)
{
    for (const QVariant &v : episodes) {
        const QVariantMap e = v.toMap();
        add({today(), 'p', 'z', e.value(QStringLiteral("title")).toString(), e.value(QStringLiteral("artist")).toString(),
             QString(), e.value(QStringLiteral("ms")).toDouble(), 1});
    }
    touched();
}

void PlayStats::setJellyfinHistory(const QVariantList &items)
{
    m_rows.erase(std::remove_if(m_rows.begin(), m_rows.end(), [](const Row &r) { return r.src == 'j'; }), m_rows.end());
    reindex();
    for (const QVariant &v : items) {
        const QVariantMap i = v.toMap();
        add({i.value(QStringLiteral("day")).toInt(), i.value(QStringLiteral("kind")).toString() == QLatin1String("movie") ? 'm' : 't', 'j',
             i.value(QStringLiteral("title")).toString(), i.value(QStringLiteral("show")).toString(), QString(),
             i.value(QStringLiteral("ms")).toDouble(), qMax(1, i.value(QStringLiteral("plays")).toInt())});
    }
    touched();
}

QVariantList PlayStats::years() const
{
    QList<int> ys;
    for (const Row &r : m_rows)
        if (!ys.contains(yearOf(r.day)))
            ys << yearOf(r.day);
    if (!ys.contains(currentYear()))
        ys << currentYear();
    std::sort(ys.begin(), ys.end(), std::greater<int>());
    QVariantList out;
    for (int y : ys)
        out << y;
    return out;
}

// { year, ready (it's November 30 or later), from, to (dates as text), tracking (first day with anything),
//   music: plays, minutes, songs, artists, zunePlays, computerPlays, topSongs [{ title, artist, album, plays, minutes }],
//          topArtists [{ name, plays, minutes }], topAlbums [{ album, artist, plays }], months [12, Dec first], topMonth,
//          busiestDay, busiestDayPlays
//   podcasts: podcastEpisodes, podcastMinutes, topPodcasts [{ name, episodes, minutes }]
//   watching: watchMinutes, episodes, movies, topShows [{ name, episodes, minutes }], topMovies [{ title, plays, minutes }] }
QVariantMap PlayStats::wrapped(int year) const
{
    struct Tally { QString name, extra; int plays = 0; double ms = 0; QSet<QString> things; };
    QHash<QString, Tally> songs, artists, albums, podcasts, shows, movies, books;
    double bookMs = 0;
    QHash<int, int> days;
    int months[12] = {0};
    int plays = 0, zune = 0, computer = 0, first = 0, podEpisodes = 0, episodes = 0, movieCount = 0;
    double ms = 0, podMs = 0, watchMs = 0;
    for (const Row &r : m_rows) {
        if (yearOf(r.day) != year)
            continue;
        if (first == 0 || r.day < first)
            first = r.day;
        const double rowMs = r.ms * r.plays;
        if (r.kind == 'p') {
            Tally &p = podcasts[r.artist.toLower()];
            if (p.name.isEmpty()) p.name = r.artist.isEmpty() ? QStringLiteral("podcast") : r.artist;
            p.plays += r.plays;
            p.ms += rowMs;
            p.things.insert(identity(r.title, QString()));
            podEpisodes += r.plays;
            podMs += rowMs;
            continue;
        }
        if (r.kind == 'b') {
            Tally &b = books[r.title.toLower()];
            if (b.name.isEmpty()) b.name = r.title;
            if (b.extra.isEmpty()) b.extra = r.artist;
            b.ms += r.ms;
            b.plays = 1;
            bookMs += r.ms;
            continue;
        }
        if (r.kind == 't' || r.kind == 'm') {
            watchMs += rowMs;
            if (r.kind == 't') {
                Tally &s = shows[r.artist.toLower()];
                if (s.name.isEmpty()) s.name = r.artist.isEmpty() ? QStringLiteral("tv") : r.artist;
                s.plays += r.plays;
                s.ms += rowMs;
                episodes += r.plays;
            } else {
                Tally &m = movies[r.title.toLower()];
                if (m.name.isEmpty()) m.name = r.title;
                m.plays += r.plays;
                m.ms += rowMs;
                movieCount += r.plays;
            }
            continue;
        }
        // a song
        plays += r.plays;
        ms += rowMs;
        (r.src == 'z' ? zune : computer) += r.plays;
        const int month = (r.day / 100) % 100;            // December is the first month of the year here
        months[month == 12 ? 0 : month] += r.plays;
        days[r.day] += r.plays;
        Tally &s = songs[identity(r.title, r.artist)];
        if (s.name.isEmpty()) { s.name = r.title; s.extra = r.artist + QChar(0x1F) + r.album; }
        s.plays += r.plays;
        s.ms += rowMs;
        if (!r.artist.isEmpty()) {
            Tally &a = artists[r.artist.toLower()];
            if (a.name.isEmpty()) a.name = r.artist;
            a.plays += r.plays;
            a.ms += rowMs;
        }
        if (!r.album.isEmpty()) {
            Tally &al = albums[r.album.toLower() + QChar(0x1F) + r.artist.toLower()];
            if (al.name.isEmpty()) { al.name = r.album; al.extra = r.artist; }
            al.plays += r.plays;
        }
    }
    auto minutes = [](double m) { return qRound(m / 60000.0); };
    auto top = [](const QHash<QString, Tally> &h, int n, bool byTime) {
        QList<Tally> l = h.values();
        std::sort(l.begin(), l.end(), [byTime](const Tally &a, const Tally &b) {
            if (byTime && a.ms != b.ms) return a.ms > b.ms;
            return a.plays != b.plays ? a.plays > b.plays : a.ms > b.ms;
        });
        return l.mid(0, n);
    };

    QVariantMap out;
    out.insert(QStringLiteral("year"), year);
    const QDate end(year, 11, 30);
    out.insert(QStringLiteral("ready"), QDate::currentDate() >= end);
    out.insert(QStringLiteral("from"), QLocale().toString(QDate(year - 1, 12, 1), QStringLiteral("MMMM d, yyyy")).toLower());
    out.insert(QStringLiteral("to"), QLocale().toString(end, QStringLiteral("MMMM d, yyyy")).toLower());
    out.insert(QStringLiteral("tracking"), first ? QLocale().toString(dateOf(first), QStringLiteral("MMMM d")).toLower() : QString());

    out.insert(QStringLiteral("plays"), plays);
    out.insert(QStringLiteral("minutes"), minutes(ms));
    out.insert(QStringLiteral("songs"), int(songs.size()));
    out.insert(QStringLiteral("artists"), int(artists.size()));
    out.insert(QStringLiteral("zunePlays"), zune);
    out.insert(QStringLiteral("computerPlays"), computer);
    QVariantList list;
    for (const Tally &t : top(songs, 10, false)) {
        QVariantMap m;
        m.insert(QStringLiteral("title"), t.name);
        m.insert(QStringLiteral("artist"), t.extra.section(QChar(0x1F), 0, 0));
        m.insert(QStringLiteral("album"), t.extra.section(QChar(0x1F), 1));
        m.insert(QStringLiteral("plays"), t.plays);
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topSongs"), list);
    list.clear();
    for (const Tally &t : top(artists, 5, true)) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), t.name);
        m.insert(QStringLiteral("plays"), t.plays);
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topArtists"), list);
    list.clear();
    for (const Tally &t : top(albums, 5, false)) {
        QVariantMap m;
        m.insert(QStringLiteral("album"), t.name);
        m.insert(QStringLiteral("artist"), t.extra);
        m.insert(QStringLiteral("plays"), t.plays);
        list << m;
    }
    out.insert(QStringLiteral("topAlbums"), list);
    QVariantList ms12;
    int topMonth = -1;
    for (int i = 0; i < 12; ++i) {
        ms12 << months[i];
        if (months[i] > 0 && (topMonth < 0 || months[i] > months[topMonth]))
            topMonth = i;
    }
    out.insert(QStringLiteral("months"), ms12);
    out.insert(QStringLiteral("topMonth"), topMonth >= 0 ? QLocale().standaloneMonthName(topMonth == 0 ? 12 : topMonth).toLower() : QString());
    int busiest = 0;
    for (auto it = days.constBegin(); it != days.constEnd(); ++it)
        if (busiest == 0 || it.value() > days.value(busiest))
            busiest = it.key();
    out.insert(QStringLiteral("busiestDay"), busiest ? QLocale().toString(dateOf(busiest), QStringLiteral("MMMM d")).toLower() : QString());
    out.insert(QStringLiteral("busiestDayPlays"), busiest ? days.value(busiest) : 0);

    out.insert(QStringLiteral("podcastEpisodes"), podEpisodes);
    out.insert(QStringLiteral("podcastMinutes"), minutes(podMs));
    list.clear();
    for (const Tally &t : top(podcasts, 5, true)) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), t.name);
        m.insert(QStringLiteral("episodes"), int(t.things.size()));
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topPodcasts"), list);

    out.insert(QStringLiteral("audiobookMinutes"), minutes(bookMs));
    out.insert(QStringLiteral("audiobooks"), int(books.size()));
    list.clear();
    for (const Tally &t : top(books, 5, true)) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), t.name);
        m.insert(QStringLiteral("author"), t.extra);
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topBooks"), list);

    out.insert(QStringLiteral("watchMinutes"), minutes(watchMs));
    out.insert(QStringLiteral("episodes"), episodes);
    out.insert(QStringLiteral("movies"), movieCount);
    list.clear();
    for (const Tally &t : top(shows, 5, true)) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), t.name);
        m.insert(QStringLiteral("episodes"), t.plays);
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topShows"), list);
    list.clear();
    for (const Tally &t : top(movies, 5, false)) {
        QVariantMap m;
        m.insert(QStringLiteral("title"), t.name);
        m.insert(QStringLiteral("plays"), t.plays);
        m.insert(QStringLiteral("minutes"), minutes(t.ms));
        list << m;
    }
    out.insert(QStringLiteral("topMovies"), list);
    return out;
}

void PlayStats::load()
{
    QFile f(statsFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    for (const QJsonValue &v : root.value(QStringLiteral("plays")).toArray()) {
        const QJsonArray a = v.toArray();   // [day, kind+src ("sz"), title, artist, album, ms, plays]
        const QString ks = a.at(1).toString();
        if (ks.size() < 2)
            continue;
        add({a.at(0).toInt(), ks.at(0).toLatin1(), ks.at(1).toLatin1(), a.at(2).toString(), a.at(3).toString(),
             a.at(4).toString(), a.at(5).toDouble(), a.at(6).toInt()});
    }
    const QJsonObject zunes = root.value(QStringLiteral("zunes")).toObject();
    for (auto it = zunes.constBegin(); it != zunes.constEnd(); ++it) {
        QHash<QString, int> &seen = m_zuneSeen[it.key()];
        const QJsonObject counts = it.value().toObject();
        for (auto c = counts.constBegin(); c != counts.constEnd(); ++c)
            seen.insert(c.key(), c.value().toInt());
    }
}

void PlayStats::save() const
{
    QJsonArray plays;
    for (const Row &r : m_rows)
        plays.append(QJsonArray{r.day, QString(QLatin1Char(r.kind)) + QLatin1Char(r.src), r.title, r.artist, r.album, r.ms, r.plays});
    QJsonObject zunes;
    for (auto it = m_zuneSeen.constBegin(); it != m_zuneSeen.constEnd(); ++it) {
        QJsonObject counts;
        for (auto c = it.value().constBegin(); c != it.value().constEnd(); ++c)
            counts.insert(c.key(), c.value());
        zunes.insert(it.key(), counts);
    }
    QJsonObject root;
    root.insert(QStringLiteral("plays"), plays);
    root.insert(QStringLiteral("zunes"), zunes);
    QDir().mkpath(QFileInfo(statsFile()).absolutePath());
    QSaveFile f(statsFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
        f.commit();
    }
}
