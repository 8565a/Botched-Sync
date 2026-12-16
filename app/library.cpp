// zunesync — local media library.
// License: GPL-3.0-or-later
#include "library.h"

#include "zune.h"

#include <QCoreApplication>
#include <QCryptographicHash>
#include <QDateTime>
#include <QImage>
#include <QDir>
#include <QDirIterator>
#include <QProcess>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QSaveFile>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QStorageInfo>
#include <QtConcurrent/QtConcurrent>

#include <QLocale>
#include <QMap>
#include <QRandomGenerator>
#include <QRegularExpression>
#include <QTextStream>
#include <QUrl>

#include <algorithm>
#include <functional>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <utility>

#include <taglib/fileref.h>
#include <taglib/id3v2.h>
#include <taglib/mpegfile.h>
#include <taglib/tpropertymap.h>
#include <taglib/taglib.h>
#if TAGLIB_MAJOR_VERSION >= 2
#include <taglib/tvariant.h>
#else
#include <taglib/attachedpictureframe.h>
#include <taglib/id3v2tag.h>
#endif

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
}

namespace {

const QStringList kMusicExt = {
    QStringLiteral("mp3"), QStringLiteral("wma"), QStringLiteral("m4a"), QStringLiteral("aac"),
    QStringLiteral("flac"), QStringLiteral("ogg"), QStringLiteral("opus"), QStringLiteral("wav")};
const QStringList kVideoExt = {
    QStringLiteral("mp4"), QStringLiteral("m4v"), QStringLiteral("mov"), QStringLiteral("wmv"),
    QStringLiteral("avi"), QStringLiteral("mkv"), QStringLiteral("webm")};
const QStringList kSpokenExt = {
    QStringLiteral("mp3"), QStringLiteral("m4a"), QStringLiteral("m4b"), QStringLiteral("wma"),
    QStringLiteral("aac"), QStringLiteral("ogg"), QStringLiteral("opus")};

const int kCacheVersion = 1;

QString urlFor(const QString &path)
{
    return QUrl::fromLocalFile(path).toString(QUrl::FullyEncoded);
}

QString mmss(int ms)
{
    if (ms <= 0)
        return QString();
    const int s = ms / 1000;
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

// Zune-style sorting: case-insensitive, ignoring a leading "the ".
QString sortKey(const QString &s)
{
    QString k = s.trimmed().toLower();
    if (k.startsWith(QLatin1String("the ")))
        k = k.mid(4);
    return k;
}

// Names that are the same artist or album written differently: "AC/DC" and
// "ACDC", "Guns N' Roses" and "Guns N Roses", "The Beatles" and "Beatles",
// "Beyoncé" and "Beyonce", "Simon & Garfunkel" and "Simon and Garfunkel",
// different capitals or spaces. Used to merge duplicates and to match songs.
QString normName(const QString &s)
{
    QString d = s.normalized(QString::NormalizationForm_KD).toLower();
    d.replace(QLatin1Char('&'), QStringLiteral(" and "));
    QString out;
    out.reserve(d.size());
    for (const QChar c : std::as_const(d)) {
        if (c.isLetterOrNumber())
            out += c;
        else if (c.isSpace() || c == QLatin1Char('-') || c == QLatin1Char('_'))
            out += QLatin1Char(' ');
        // accents (combining marks) and other punctuation are dropped
    }
    out = out.simplified();
    if (out.startsWith(QLatin1String("the ")))
        out = out.mid(4);
    out.remove(QLatin1Char(' '));
    return out;
}

// Artists, albums and songs marked for "picked" Zune sync.
QString picksFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/zune-sync-picks.json");
}

// Track numbers that ended up in a title ("08 - 08 - Song", "08 - Song (2)"): a file
// with no title tag gets its name as the title, and copying it back and forth used
// to stack them up. Only "NN - " (with the dash) and a trailing " (2)" go.
QString strippedTitle(const QString &title)
{
    static const QRegularExpression prefix(QStringLiteral("^(?:\\d{1,3}\\s*[-\u2013]\\s*)+"));
    // " (2)", " (2) (2) (2)", and cut-off ones like " (2) (2" or " ("
    static const QRegularExpression copyNo(QStringLiteral("(?:\\s*\\(\\s*\\d{0,2}\\s*\\)?)+$"));
    QString t = title;
    t.remove(copyNo);
    const QString rest = QString(t).remove(prefix);
    return rest.trimmed().isEmpty() ? t.trimmed() : rest.trimmed();
}

// A title that got mangled: numbers stuck on the front, "(2)"s on the end, a cut-off "(".
bool junkTitle(const QString &title)
{
    return strippedTitle(title) != title.trimmed() || title.count(QLatin1Char('(')) != title.count(QLatin1Char(')'));
}

// A title from a file name (no title tag): "08 Song", "08. Song", "08 - Song" -> "Song".
QString titleFromFileName(const QString &baseName)
{
    static const QRegularExpression lead(QStringLiteral("^\\d{1,3}\\s*[.]\\s+|^\\d{2}\\s+(?=\\D)"));
    QString t = strippedTitle(baseName);
    const QString rest = QString(t).remove(lead).trimmed();
    return rest.isEmpty() ? t : rest;
}

// One song, whatever the spelling: matches songs on the Zune and deleted songs.
QString songIdentity(const QString &title, const QString &artist)
{
    return normName(strippedTitle(title)) + QChar(0x1F) + normName(artist);
}

bool keyLess(const QString &a, const QString &b)
{
    return QString::localeAwareCompare(a, b) < 0;
}

QString displayArtist(const Track &t)
{
    return t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
}

QString genreOf(const Track &t)
{
    return t.genre.isEmpty() ? QStringLiteral("Unknown") : t.genre;
}

// Jellyfin keeps its own helper files next to the media: trickplay preview
// sheets (Movie.trickplay/320 - 10x10/0.jpg), .bif files, actor photos and
// metadata folders. They are not part of the collection, so the scan, the
// album art lookup and syncing never see them.
bool isJellyfinExtra(const QString &relPath)
{
    const QStringList parts = relPath.split(QLatin1Char('/'), Qt::SkipEmptyParts);
    for (int i = 0; i + 1 < parts.size(); ++i) {   // folders only, not the file name
        const QString d = parts.at(i).toLower();
        if (d.endsWith(QLatin1String(".trickplay")) || d == QLatin1String("trickplay")
            || d == QLatin1String(".actors") || d == QLatin1String("metadata")
            || d == QLatin1String("extrafanart") || d == QLatin1String(".deletedbyjellyfin"))
            return true;
    }
    return relPath.endsWith(QLatin1String(".bif"), Qt::CaseInsensitive);
}

QStringList listFiles(const QString &root, const QStringList &exts)
{
    QStringList out;
    if (root.isEmpty() || !QFileInfo(root).isDir())
        return out;
    QDirIterator it(root, QDir::Files | QDir::Readable | QDir::NoDotAndDotDot,
                    QDirIterator::Subdirectories);
    while (it.hasNext()) {
        const QString path = it.next();
        if (isJellyfinExtra(path.mid(root.size())))
            continue;
        if (exts.contains(QFileInfo(path).suffix().toLower()))
            out << path;
    }
    return out;
}

// Album art from image files next to the songs (cover.jpg, folder.jpg...).
QString findArt(const QString &dir, QHash<QString, QString> &byDir)
{
    const auto hit = byDir.constFind(dir);
    if (hit != byDir.constEnd())
        return *hit;

    static const QStringList preferred = {
        QStringLiteral("cover"), QStringLiteral("folder"), QStringLiteral("front"),
        QStringLiteral("albumart"), QStringLiteral("album")};
    const QStringList images = QDir(dir).entryList(
        {QStringLiteral("*.jpg"), QStringLiteral("*.jpeg"), QStringLiteral("*.png")}, QDir::Files);

    QString chosen;
    for (const QString &want : preferred) {
        for (const QString &name : images) {
            if (QFileInfo(name).completeBaseName().toLower().startsWith(want)) {
                chosen = name;
                break;
            }
        }
        if (!chosen.isEmpty())
            break;
    }
    if (chosen.isEmpty() && images.size() == 1)
        chosen = images.first();

    const QString url = chosen.isEmpty() ? QString() : urlFor(QDir(dir).filePath(chosen));
    byDir.insert(dir, url);
    return url;
}

QString fromC(const char *c)
{
    return c ? QString::fromUtf8(c).trimmed() : QString();
}

bool probeFile(const QString &path, Track &t)
{
    ZuneMetadata m;
    std::memset(&m, 0, sizeof m);
    const QByteArray native = QFile::encodeName(path);
    if (zune_probe(native.constData(), &m) != 0)
        return false;
    t.title = fromC(m.title);
    t.artist = fromC(m.artist);
    t.albumArtist = fromC(m.albumartist);
    t.album = fromC(m.album);
    t.genre = fromC(m.genre);
    t.trackNo = m.tracknumber;
    t.disc = m.discnumber;
    t.year = m.year;
    t.durationMs = int(m.duration_ms);
    zune_free_metadata(&m);
    return true;
}

// Pull the cover picture stored inside a song file (MP3 APIC, M4A covr,
// FLAC picture, WMA WM/Picture) and save it as an image file.
bool extractEmbeddedArt(const QString &path, const QString &outBase, QString &outFile)
{
    AVFormatContext *ctx = nullptr;
    const QByteArray native = QFile::encodeName(path);
    if (avformat_open_input(&ctx, native.constData(), nullptr, nullptr) < 0)
        return false;
    bool ok = false;
    for (unsigned i = 0; i < ctx->nb_streams && !ok; ++i) {
        const AVStream *st = ctx->streams[i];
        if (!(st->disposition & AV_DISPOSITION_ATTACHED_PIC))
            continue;
        const AVPacket &pkt = st->attached_pic;
        if (!pkt.data || pkt.size <= 0)
            continue;
        const QString file = outBase + (st->codecpar->codec_id == AV_CODEC_ID_PNG
                                            ? QStringLiteral(".png") : QStringLiteral(".jpg"));
        QSaveFile f(file);
        if (f.open(QIODevice::WriteOnly)
            && f.write(reinterpret_cast<const char *>(pkt.data), pkt.size) == pkt.size
            && f.commit()) {
            outFile = file;
            ok = true;
        }
    }
    avformat_close_input(&ctx);
    return ok;
}

// Embedded art, extracted once per album into the cache folder. Albums
// with no art inside get at most three tries per scan so big libraries
// stay fast.
QString embeddedArt(const Track &t, const QString &artDir,
                    QHash<QString, QString> &found, QHash<QString, int> &tries)
{
    const bool unknownAlbum = t.album.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) == 0;
    const QString artist = t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
    const QString key = unknownAlbum ? t.path : artist.toLower() + QChar(0x1F) + t.album.toLower();

    const auto hit = found.constFind(key);
    if (hit != found.constEnd())
        return *hit;

    const QString base = artDir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex());
    for (const QString &ext : {QStringLiteral(".jpg"), QStringLiteral(".png")}) {
        if (QFileInfo::exists(base + ext)) {
            const QString url = urlFor(base + ext);
            found.insert(key, url);
            return url;
        }
    }

    int &count = tries[key];
    if (count >= 3)
        return QString();
    ++count;

    QString file;
    if (!extractEmbeddedArt(t.path, base, file))
        return QString();
    const QString url = urlFor(file);
    found.insert(key, url);
    return url;
}

// "Show.Name.2019" -> "Show Name 2019"
QString cleanShowName(QString s)
{
    s.replace(QLatin1Char('.'), QLatin1Char(' '));
    s.replace(QLatin1Char('_'), QLatin1Char(' '));
    s = s.simplified();
    while (s.endsWith(QLatin1Char('-')) || s.endsWith(QLatin1Char(' ')))
        s.chop(1);
    return s.trimmed();
}

// Sorts a video into TV / movie / other:
//  TV:    a name like S01E05 or 1x05, or a folder layout like Show/Season 1/file
//  movie: inside a Movies or Films folder, or 40 minutes or longer
//  other: everything else
void classifyVideo(const QString &root, MediaItem &m)
{
    static const QRegularExpression seasonDir(QStringLiteral("^(season|series|s)[ ._-]*(\\d{1,2})$"),
                                              QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression tvDir(QStringLiteral("^(tv|tv shows|tv series|shows|series)$"),
                                          QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression movieDir(QStringLiteral("^(movies|films|movie|film)$"),
                                             QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression epCode(QStringLiteral("[ ._-]*(s\\d{1,2}[ ._-]*e\\d{1,3}|\\d{1,2}x\\d{2,3})[ ._-]*"),
                                           QRegularExpression::CaseInsensitiveOption);

    const QStringList parts = QDir(root).relativeFilePath(m.path).split(QLatin1Char('/'));
    bool inMovies = false, inTv = false;
    for (int i = 0; i + 1 < parts.size(); ++i) {
        const QRegularExpressionMatch sm = seasonDir.match(parts[i]);
        if (sm.hasMatch()) {
            m.season = sm.captured(2).toInt();
            if (i > 0)
                m.show = parts[i - 1];
        }
        if (movieDir.match(parts[i]).hasMatch())
            inMovies = true;
        if (tvDir.match(parts[i]).hasMatch()) {
            inTv = true;
            if (m.show.isEmpty() && i + 2 < parts.size())
                m.show = parts[i + 1];   // TV Shows/<Show>/...
        }
    }

    char *series = nullptr;
    int season = 0, episode = 0;
    const QByteArray native = QFile::encodeName(m.path);
    if (zune_decode_filename(native.constData(), &series, &season, &episode)) {
        if (m.show.isEmpty() && series)
            m.show = QString::fromUtf8(series);
        if (m.season == 0)
            m.season = season;
        m.episode = episode;
    }
    std::free(series);
    m.show = cleanShowName(m.show);

    if (!m.show.isEmpty() && (m.season > 0 || m.episode > 0 || inTv)) {
        m.kind = QStringLiteral("tv");
        // Episode title: the file name without the show name and S01E05 code.
        QString t = QFileInfo(m.path).completeBaseName();
        const QRegularExpressionMatch em = epCode.match(t);
        if (em.hasMatch())
            t = t.mid(em.capturedEnd());
        t = cleanShowName(t);
        if (m.title == QFileInfo(m.path).completeBaseName())   // no title tag
            m.title = t.isEmpty() ? QStringLiteral("Episode %1").arg(m.episode) : t;
    } else if (inMovies || m.durationMs >= 40 * 60 * 1000) {
        m.kind = QStringLiteral("movie");
        m.title = cleanShowName(m.title);
    } else {
        m.kind = QStringLiteral("other");
    }
}

// "Book 3 - Title", "03 Title", "Vol. 2", "#4" -> 3, 3, 2, 4 (0 = no number)
double leadingNumber(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^\\s*(?:book|vol(?:ume)?\\.?|part|#)?\\s*(\\d{1,3}(?:\\.\\d)?)(?:\\s|[-._)]|$)"),
                                       QRegularExpression::CaseInsensitiveOption);
    const QRegularExpressionMatch m = re.match(name);
    return m.hasMatch() ? m.captured(1).toDouble() : 0;
}

// The series a book's file is tagged with: SERIES / SERIES-PART (what Audiobookshelf and
// Mp3tag use), else the movement tags Apple Books uses.
bool taggedSeries(const QString &path, QString &series, double &index)
{
    const QByteArray native = QFile::encodeName(path);
    TagLib::FileRef ref(native.constData(), false);
    if (ref.isNull() || !ref.file())
        return false;
    const TagLib::PropertyMap p = ref.file()->properties();
    auto get = [&p](const char *k) {
        const auto it = p.find(TagLib::String(k));
        return it == p.end() || it->second.isEmpty() ? QString() : QString::fromStdString(it->second.front().to8Bit(true)).trimmed();
    };
    series = get("SERIES");
    QString n = get("SERIES-PART");
    if (series.isEmpty()) {
        series = get("MOVEMENTNAME");
        n = get("MOVEMENTNUMBER");
    }
    if (series.isEmpty())
        return false;
    static const QRegularExpression num(QStringLiteral("\\d+(?:\\.\\d+)?"));
    const QRegularExpressionMatch m = num.match(n);
    index = m.hasMatch() ? m.captured(0).toDouble() : 0;
    return true;
}

// "Book 3 - The Title" -> "The Title"
QString withoutNumber(const QString &name)
{
    static const QRegularExpression re(QStringLiteral("^\\s*(?:book|vol(?:ume)?\\.?|part|#)?\\s*\\d{1,3}(?:\\.\\d)?\\s*[-._)]*\\s*"),
                                       QRegularExpression::CaseInsensitiveOption);
    QString out = name;
    out.remove(re);
    return out.trimmed().isEmpty() ? name : out.trimmed();
}

QString bookInfoKey(const QString &author, const QString &title)
{
    return author.toLower().trimmed() + QChar(0x1F) + title.toLower().trimmed();
}

// Work out each audiobook's book folder, title, author and folder-based series.
//   Author/Book/part.mp3            Author/Series/Book 2 - Title/part.mp3
//   Author/Book/CD1/part.mp3        Book/part.m4b
//   Author/Book/chapter 01.m4b ...   a folder is one book, whatever its files are
//   Book.m4b, Author/Book.m4b        a file lying loose (next to other books) is a book of its own
//   Author/*.m4b of different books   split by album tag when they're tagged as different books
void sortOutBooks(const QString &root, QVector<MediaItem> &items, const QString &artDir)
{
    static const QRegularExpression disc(QStringLiteral("^(cd|disc|disk|part)\\s*\\d+$"), QRegularExpression::CaseInsensitiveOption);
    const QString rootClean = QDir::cleanPath(root);
    // First by folder (CD1/Disc 2 folders count as the folder above them).
    QHash<QString, QVector<int>> folders;
    for (int i = 0; i < items.size(); ++i) {
        QString dir = QFileInfo(items[i].path).absolutePath();
        if (disc.match(QFileInfo(dir).fileName()).hasMatch() && QDir::cleanPath(dir) != rootClean)
            dir = QFileInfo(dir).absolutePath();
        folders[dir].append(i);
    }
    // Then into books. Each key is the book's folder, or the file itself for a one-file book;
    // a folder holding several books (by album tag) gets a key per book: folder + 0x1F + album.
    QHash<QString, QVector<int>> byDir;
    QSet<QString> virtualBooks;   // keys that aren't a real folder or file
    QSet<QString> ownTitle;       // loose files whose album tag others share too: titled by the file
    // Folders with books in folders below them (the audiobooks folder, an author's folder):
    // files lying loose in those are books of their own, not parts of one.
    QSet<QString> holdsBooks{rootClean};
    for (auto f = folders.constBegin(); f != folders.constEnd(); ++f) {
        QString up = QDir::cleanPath(f.key());
        while (up.size() > rootClean.size() && up.startsWith(rootClean)) {
            up = QFileInfo(up).absolutePath();
            holdsBooks.insert(QDir::cleanPath(up));
        }
    }
    for (auto f = folders.constBegin(); f != folders.constEnd(); ++f) {
        const QString &dir = f.key();
        const QVector<int> &idx = f.value();
        const bool atRoot = holdsBooks.contains(QDir::cleanPath(dir));
        // How many different albums the parts in this folder carry (untagged ones aside).
        QSet<QString> albums;
        bool allTagged = true;
        for (int i : idx) {
            const QString al = items[i].album.trimmed();
            if (al.isEmpty() || al.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) == 0) allTagged = false;
            else albums.insert(al.toLower());
        }
        const bool severalBooks = albums.size() > 1 && allTagged;
        for (int i : idx) {
            QString key = dir;
            const QString al = items[i].album.trimmed();
            if (atRoot) {
                key = items[i].path;   // a loose file is a book of its own (chapters go in a folder)
                if (idx.size() > 1 && albums.contains(al.toLower())) {
                    int same = 0;
                    for (int j : idx)
                        if (items[j].album.trimmed().compare(al, Qt::CaseInsensitive) == 0) ++same;
                    if (same > 1) ownTitle.insert(key);   // the tag names a series or the like, not this book
                }
            } else if (severalBooks) {
                key = dir + QChar(0x1F) + al;   // separate books in one folder, told apart by their tags
                virtualBooks.insert(key);
            }
            // otherwise: a folder is one book, however many files (or .m4b chapters) it holds
            items[i].bookDir = key;
            byDir[key].append(i);
        }
    }
    QHash<QString, QString> artByDir, embeddedFound;
    QHash<QString, int> embeddedTries;
    for (auto it = byDir.constBegin(); it != byDir.constEnd(); ++it) {
        const QString dir = it.key();
        const QVector<int> &idx = it.value();
        const MediaItem &first = items[idx.first()];
        const bool isVirtual = virtualBooks.contains(dir);
        const QString realDir = isVirtual ? dir.section(QChar(0x1F), 0, 0) : dir;
        QStringList rel = QDir(rootClean).relativeFilePath(realDir).split(QLatin1Char('/'), Qt::SkipEmptyParts);
        if (isVirtual)
            rel << dir.section(QChar(0x1F), 1);   // as if the book had a folder of its own
        const QString folderName = isVirtual ? dir.section(QChar(0x1F), 1)
                                 : QFileInfo(dir).isFile() ? QFileInfo(dir).completeBaseName() : QFileInfo(dir).fileName();

        // Title: the album tag most parts share, else the folder name.
        QHash<QString, int> albums, authors;
        for (int i : idx) {
            if (!items[i].album.isEmpty()) ++albums[items[i].album];
            if (!items[i].author.isEmpty()) ++authors[items[i].author];
        }
        auto best = [](const QHash<QString, int> &h) {
            QString b; int n = 0;
            for (auto x = h.constBegin(); x != h.constEnd(); ++x)
                if (x.value() > n) { n = x.value(); b = x.key(); }
            return b;
        };
        QString title = ownTitle.contains(dir) ? QString() : best(albums);
        if (ownTitle.contains(dir) && first.title != QFileInfo(dir).completeBaseName()
            && first.title.compare(first.album, Qt::CaseInsensitive) != 0)
            title = first.title;   // the file's own title tag
        if (title.isEmpty() || title.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) == 0)
            title = withoutNumber(folderName);
        QString author = best(authors);
        if (author.isEmpty() || author.compare(QLatin1String("Unknown Artist"), Qt::CaseInsensitive) == 0)
            author = rel.size() >= 2 ? rel.first() : QStringLiteral("Unknown Author");

        // Author/Series/Book: the middle folder is the series.
        QString series;
        double index = 0;
        if (rel.size() >= 3) {
            series = rel.at(rel.size() - 2);
            index = leadingNumber(rel.last());
        }

        // Series tags in the file win over the folders.
        bool seriesTagged = false;
        {
            QString ts;
            double ti = 0;
            if (taggedSeries(first.path, ts, ti)) {
                series = ts;
                index = ti;
                seriesTagged = true;
            }
        }

        // Cover: an image in the book's folder, else one inside the first file.
        QString art;
        if (!isVirtual && !QFileInfo(dir).isFile())
            art = findArt(dir, artByDir);
        if (art.isEmpty()) {
            Track t;
            t.path = first.path;
            t.album = title;
            t.artist = author;
            art = embeddedArt(t, artDir, embeddedFound, embeddedTries);
        }
        for (int i : idx) {
            items[i].bookTitle = title;
            items[i].bookAuthor = author;
            items[i].folderSeries = series;
            items[i].folderSeriesIndex = index;
            items[i].seriesTagged = seriesTagged;
            items[i].thumb = art;
        }
    }
}

QString groupFor(const QString &root, const QString &path)
{
    const QString rel = QDir(root).relativeFilePath(path);
    const int slash = rel.indexOf(QLatin1Char('/'));
    return slash > 0 ? rel.left(slash) : QStringLiteral("other");
}

// The same artist or album spelled differently in different files shows as one
// (the most common spelling wins), and an album split up because some songs
// have a featured artist and no album artist is put back together. Only what
// the app shows changes: the files' tags are left alone.
void mergeDuplicates(QVector<Track> &tracks)
{
    auto pickBest = [](const QHash<QString, QHash<QString, int>> &spellings) {
        QHash<QString, QString> best;
        for (auto it = spellings.constBegin(); it != spellings.constEnd(); ++it) {
            QString pick;
            int most = -1;
            for (auto s = it->constBegin(); s != it->constEnd(); ++s)
                if (s.value() > most || (s.value() == most && s.key() < pick)) {
                    most = s.value();
                    pick = s.key();
                }
            best.insert(it.key(), pick);
        }
        return best;
    };

    // 1. artist spellings, across the artist and album-artist fields
    QHash<QString, QHash<QString, int>> artistSpell;
    for (const Track &t : tracks) {
        for (const QString &a : {t.artist, t.albumArtist}) {
            const QString k = normName(a);
            if (!k.isEmpty())
                ++artistSpell[k][a.trimmed()];
        }
    }
    const QHash<QString, QString> artistBest = pickBest(artistSpell);
    for (Track &t : tracks) {
        const QString ka = normName(t.artist), kb = normName(t.albumArtist);
        if (!ka.isEmpty()) t.artist = artistBest.value(ka, t.artist);
        if (!kb.isEmpty()) t.albumArtist = artistBest.value(kb, t.albumArtist);
    }

    // 2. one album in one folder, split by different song artists
    QHash<QString, QVector<int>> groups;
    for (int i = 0; i < tracks.size(); ++i) {
        const Track &t = tracks.at(i);
        const QString ka = normName(t.album);
        if (!ka.isEmpty())
            groups[QFileInfo(t.path).absolutePath() + QChar(0x1F) + ka].append(i);
    }
    for (const QVector<int> &g : std::as_const(groups)) {
        if (g.size() < 2)
            continue;
        QHash<QString, int> artistCount;
        QString albumArtist;
        bool missing = false;
        for (int i : g) {
            const Track &t = tracks.at(i);
            ++artistCount[t.artist];
            if (!t.albumArtist.isEmpty() && albumArtist.isEmpty())
                albumArtist = t.albumArtist;
            if (t.albumArtist.isEmpty())
                missing = true;
        }
        QSet<QString> distinct;
        for (int i : g)
            distinct.insert(normName(displayArtist(tracks.at(i))));
        if (!missing || distinct.size() < 2)
            continue;
        if (albumArtist.isEmpty()) {
            QString top;
            int most = 0;
            for (auto it = artistCount.constBegin(); it != artistCount.constEnd(); ++it)
                if (it.value() > most) { most = it.value(); top = it.key(); }
            albumArtist = most * 2 >= int(g.size()) ? top : QStringLiteral("Various Artists");
        }
        for (int i : g)
            if (tracks[i].albumArtist.isEmpty())
                tracks[i].albumArtist = albumArtist;
    }

    // 3. album spellings, per album artist
    QHash<QString, QHash<QString, int>> albumSpell;
    for (const Track &t : tracks) {
        const QString k = normName(displayArtist(t)) + QChar(0x1F) + normName(t.album);
        if (!normName(t.album).isEmpty())
            ++albumSpell[k][t.album.trimmed()];
    }
    const QHash<QString, QString> albumBest = pickBest(albumSpell);
    for (Track &t : tracks) {
        if (normName(t.album).isEmpty())
            continue;
        t.album = albumBest.value(normName(displayArtist(t)) + QChar(0x1F) + normName(t.album), t.album);
    }
}

QVariantMap songMap(const Track &t)
{
    QVariantMap m;
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("album"), t.album);
    m.insert(QStringLiteral("length"), mmss(t.durationMs));
    m.insert(QStringLiteral("ms"), t.durationMs);
    m.insert(QStringLiteral("trackNo"), t.trackNo);
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("url"), urlFor(t.path));
    m.insert(QStringLiteral("art"), t.art);
    return m;
}

struct AlbumAgg {
    QString title, artist, art;
    int year = 0, count = 0;
    qint64 newest = 0;
};

QList<AlbumAgg> aggregateAlbums(const QVector<Track> &tracks, const QString &artist)
{
    QHash<QString, AlbumAgg> by;
    const QString want = artist.toLower();
    for (const Track &t : tracks) {
        const QString da = displayArtist(t);
        if (!artist.isEmpty() && da.toLower() != want)
            continue;
        const QString key = da.toLower() + QChar(0x1F) + t.album.toLower();
        AlbumAgg &a = by[key];
        if (a.count == 0) {
            a.title = t.album;
            a.artist = da;
        }
        if (a.art.isEmpty())
            a.art = t.art;
        a.year = std::max(a.year, t.year);
        a.newest = std::max(a.newest, t.mtime);
        ++a.count;
    }
    return by.values();
}

QVariantMap albumMap(const AlbumAgg &a)
{
    QVariantMap m;
    m.insert(QStringLiteral("title"), a.title);
    m.insert(QStringLiteral("artist"), a.artist);
    m.insert(QStringLiteral("art"), a.art);
    m.insert(QStringLiteral("year"), a.year);
    m.insert(QStringLiteral("count"), a.count);
    return m;
}

QJsonObject toJson(const Track &t)
{
    QJsonObject o;
    o.insert(QStringLiteral("p"), t.path);
    o.insert(QStringLiteral("t"), t.title);
    o.insert(QStringLiteral("a"), t.artist);
    o.insert(QStringLiteral("aa"), t.albumArtist);
    o.insert(QStringLiteral("al"), t.album);
    o.insert(QStringLiteral("g"), t.genre);
    o.insert(QStringLiteral("n"), t.trackNo);
    o.insert(QStringLiteral("d"), t.disc);
    o.insert(QStringLiteral("y"), t.year);
    o.insert(QStringLiteral("ms"), t.durationMs);
    o.insert(QStringLiteral("s"), double(t.size));
    o.insert(QStringLiteral("m"), double(t.mtime));
    o.insert(QStringLiteral("art"), t.art);
    return o;
}

Track fromJson(const QJsonObject &o)
{
    Track t;
    t.path = o.value(QStringLiteral("p")).toString();
    t.title = o.value(QStringLiteral("t")).toString();
    t.artist = o.value(QStringLiteral("a")).toString();
    t.albumArtist = o.value(QStringLiteral("aa")).toString();
    t.album = o.value(QStringLiteral("al")).toString();
    t.genre = o.value(QStringLiteral("g")).toString();
    t.trackNo = o.value(QStringLiteral("n")).toInt();
    t.disc = o.value(QStringLiteral("d")).toInt();
    t.year = o.value(QStringLiteral("y")).toInt();
    t.durationMs = o.value(QStringLiteral("ms")).toInt();
    t.size = qint64(o.value(QStringLiteral("s")).toDouble());
    t.mtime = qint64(o.value(QStringLiteral("m")).toDouble());
    t.art = o.value(QStringLiteral("art")).toString();
    return t;
}

} // namespace

Library::Library(QObject *parent)
    : QObject(parent)
    , m_done(std::make_shared<std::atomic<int>>(0))
    , m_total(std::make_shared<std::atomic<int>>(0))
{
    QSettings s;
    const QString home = QDir::homePath();
    m_folders.music = s.value(QStringLiteral("folders/music"),
        QStandardPaths::writableLocation(QStandardPaths::MusicLocation)).toString();
    m_folders.videos = s.value(QStringLiteral("folders/videos"),
        QStandardPaths::writableLocation(QStandardPaths::MoviesLocation)).toString();
    m_folders.podcasts = s.value(QStringLiteral("folders/podcasts"),
        home + QStringLiteral("/Podcasts")).toString();
    m_folders.audiobooks = s.value(QStringLiteral("folders/audiobooks"),
        home + QStringLiteral("/Audiobooks")).toString();
    m_dark = s.value(QStringLiteral("ui/dark"), false).toBool();
    m_autoImport = s.value(QStringLiteral("sync/autoImport"), true).toBool();
    m_musicSync = s.value(QStringLiteral("sync/music"), QStringLiteral("off")).toString();
    {
        QFile pf(picksFile());
        if (pf.open(QIODevice::ReadOnly))
            for (const QJsonValue &v : QJsonDocument::fromJson(pf.readAll()).array())
                m_picks.insert(v.toString());
    }
    m_shuffle = s.value(QStringLiteral("playback/shuffle"), false).toBool();
    m_tmdbKey = s.value(QStringLiteral("keys/tmdb")).toString();
    m_tvdbKey = s.value(QStringLiteral("keys/tvdb")).toString();
    m_repeat = s.value(QStringLiteral("playback/repeat"), false).toBool();
    loadVideoNames();
    loadBookInfo();
    loadZuneRemovals();

    connect(&m_watcher, &QFutureWatcher<ScanResult>::finished, this, &Library::scanFinished);
    m_embedPool.setMaxThreadCount(1);
    m_progressTimer.setInterval(250);
    connect(&m_progressTimer, &QTimer::timeout, this, &Library::progressChanged);
}

void Library::start()
{
    loadCache();
    loadRatings();
    rebuildIndex();
    if (!m_tracks.isEmpty()) {
        ++m_revision;
        emit changed();
    }
    rescan();
}

void Library::saveFolder(const char *key, QString &field, const QString &path)
{
    const QString clean = QDir::cleanPath(path.trimmed());
    if (clean == field)
        return;
    field = clean;
    QSettings().setValue(QLatin1String(key), clean);
    emit foldersChanged();
}

void Library::setMusicFolder(const QString &path) { saveFolder("folders/music", m_folders.music, path); }
void Library::setVideoFolder(const QString &path) { saveFolder("folders/videos", m_folders.videos, path); }
void Library::setPodcastFolder(const QString &path) { saveFolder("folders/podcasts", m_folders.podcasts, path); }
void Library::setAudiobookFolder(const QString &path) { saveFolder("folders/audiobooks", m_folders.audiobooks, path); }

void Library::setDarkTheme(bool dark)
{
    if (dark == m_dark)
        return;
    m_dark = dark;
    QSettings().setValue(QStringLiteral("ui/dark"), dark);
    emit darkThemeChanged();
}

void Library::setAutoImport(bool on)
{
    if (on == m_autoImport)
        return;
    m_autoImport = on;
    QSettings().setValue(QStringLiteral("sync/autoImport"), on);
    emit autoImportChanged();
}

void Library::setMusicSync(const QString &mode)
{
    const QString m = (mode == QLatin1String("all") || mode == QLatin1String("picked")) ? mode : QStringLiteral("off");
    if (m == m_musicSync)
        return;
    m_musicSync = m;
    QSettings().setValue(QStringLiteral("sync/music"), m);
    ++m_syncRevision;
    emit syncChanged();
}

QString Library::pickKey(const QString &kind, const QString &artist, const QString &album, const QString &path) const
{
    if (kind == QLatin1String("artist"))
        return QStringLiteral("artist") + QChar(0x1F) + normName(artist);
    if (kind == QLatin1String("album"))
        return QStringLiteral("album") + QChar(0x1F) + normName(artist) + QChar(0x1F) + normName(album);
    return QStringLiteral("song") + QChar(0x1F) + path;
}

bool Library::isPicked(const QString &kind, const QString &artist, const QString &album, const QString &path) const
{
    return m_picks.contains(pickKey(kind, artist, album, path));
}

void Library::setPicked(const QString &kind, const QString &artist, const QString &album, const QString &path, bool on)
{
    const QString k = pickKey(kind, artist, album, path);
    if (on == m_picks.contains(k))
        return;
    if (on) m_picks.insert(k); else m_picks.remove(k);
    savePicks();
    ++m_syncRevision;
    emit syncChanged();
}

void Library::savePicks() const
{
    QJsonArray a;
    for (const QString &k : m_picks)
        a.append(k);
    QSaveFile f(picksFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(a).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QVariantList Library::syncSongs() const
{
    QVariantList out;
    if (m_musicSync == QLatin1String("off"))
        return out;
    const bool all = m_musicSync == QLatin1String("all");
    for (const Track &t : m_tracks) {
        if (!all) {
            const QString a = displayArtist(t);
            if (!m_picks.contains(pickKey(QStringLiteral("artist"), a, QString(), QString()))
                && !m_picks.contains(pickKey(QStringLiteral("artist"), t.artist, QString(), QString()))
                && !m_picks.contains(pickKey(QStringLiteral("album"), a, t.album, QString()))
                && !m_picks.contains(pickKey(QStringLiteral("song"), QString(), QString(), t.path)))
                continue;
        }
        out.append(trackMap(t));
    }
    return out;
}

void Library::setShuffle(bool on)
{
    if (on == m_shuffle)
        return;
    m_shuffle = on;
    QSettings().setValue(QStringLiteral("playback/shuffle"), on);
    emit playModeChanged();
}

void Library::setRepeat(bool on)
{
    if (on == m_repeat)
        return;
    m_repeat = on;
    QSettings().setValue(QStringLiteral("playback/repeat"), on);
    emit playModeChanged();
}

void Library::rescan()
{
    if (m_scanning) {
        m_rescanPending = true;
        return;
    }
    QHash<QString, Track> cache;
    cache.reserve(m_tracks.size());
    for (const Track &t : std::as_const(m_tracks))
        cache.insert(t.path, t);

    m_done->store(0);
    m_total->store(0);
    m_scanning = true;
    emit scanningChanged();
    emit progressChanged();
    m_progressTimer.start();
    m_watcher.setFuture(QtConcurrent::run(&Library::runScan, m_folders, cache, m_done, m_total));
}

ScanResult Library::runScan(LibraryFolders folders, QHash<QString, Track> cache,
                            std::shared_ptr<std::atomic<int>> done,
                            std::shared_ptr<std::atomic<int>> total)
{
    ScanResult r;
    const QStringList music = listFiles(folders.music, kMusicExt);
    const QStringList videos = listFiles(folders.videos, kVideoExt);
    const QStringList podcasts = listFiles(folders.podcasts, kSpokenExt);
    const QStringList books = listFiles(folders.audiobooks, kSpokenExt);
    total->store(int(music.size() + videos.size() + podcasts.size() + books.size()));

    av_log_set_level(AV_LOG_ERROR); // keep libav quiet about odd tags
    const QString artDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                           + QStringLiteral("/art");
    QDir().mkpath(artDir);
    QHash<QString, QString> embeddedFound;
    QHash<QString, int> embeddedTries;

    QHash<QString, QString> artByDir;
    r.tracks.reserve(music.size());
    for (const QString &path : music) {
        const QFileInfo fi(path);
        const qint64 mtime = fi.lastModified().toSecsSinceEpoch();
        const auto hit = cache.constFind(path);
        Track t;
        if (hit != cache.constEnd() && hit->size == fi.size() && hit->mtime == mtime) {
            t = *hit;
        } else {
            t.path = path;
            t.size = fi.size();
            t.mtime = mtime;
            probeFile(path, t);
            if (t.title.isEmpty())
                t.title = titleFromFileName(fi.completeBaseName());
            if (t.artist.isEmpty())
                t.artist = QStringLiteral("Unknown Artist");
            if (t.album.isEmpty())
                t.album = QStringLiteral("Unknown Album");
        }
        t.art = findArt(fi.absolutePath(), artByDir); // cover.jpg etc. wins, picks up new ones
        if (t.art.isEmpty())
            t.art = embeddedArt(t, artDir, embeddedFound, embeddedTries);
        r.tracks.push_back(t);
        done->fetch_add(1);
    }

    auto collect = [&](const QString &root, const QStringList &files,
                       QVector<MediaItem> &out, bool readTags) {
        out.reserve(files.size());
        for (const QString &path : files) {
            const QFileInfo fi(path);
            MediaItem m;
            m.path = path;
            m.size = fi.size();
            m.mtime = fi.lastModified().toSecsSinceEpoch();
            m.group = groupFor(root, path);
            m.title = fi.completeBaseName();
            if (readTags) {
                Track t;
                if (probeFile(path, t)) {
                    if (!t.title.isEmpty())
                        m.title = t.title;
                    m.durationMs = t.durationMs;
                    m.album = t.album;
                    m.author = t.albumArtist.isEmpty() ? t.artist : t.albumArtist;
                }
            }
            out.push_back(m);
            done->fetch_add(1);
        }
    };
    collect(folders.videos, videos, r.videos, true);
    const QString thumbDir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation)
                             + QStringLiteral("/video-thumbs");
    QDir().mkpath(thumbDir);
    for (MediaItem &m : r.videos) {
        classifyVideo(folders.videos, m);
        m.showKey = m.show;
        m.fileTitle = m.title;
        const QString thumb = thumbDir + QLatin1Char('/')
            + QString::fromLatin1(QCryptographicHash::hash(m.path.toUtf8(), QCryptographicHash::Sha1).toHex())
            + QStringLiteral(".jpg");
        if (QFileInfo::exists(thumb)
            || zune_snap_thumb(QFile::encodeName(m.path).constData(), QFile::encodeName(thumb).constData()) == 0)
            m.thumb = urlFor(thumb);
    }
    collect(folders.podcasts, podcasts, r.podcasts, true);
    collect(folders.audiobooks, books, r.audiobooks, true);
    sortOutBooks(folders.audiobooks, r.audiobooks, artDir);
    return r;
}

void Library::scanFinished()
{
    ScanResult r = m_watcher.result();
    m_tracks = std::move(r.tracks);
    mergeDuplicates(m_tracks);
    if (!m_deleted.isEmpty()) {
        bool back = false;
        for (const Track &t : std::as_const(m_tracks))
            back |= m_deleted.remove(songIdentity(t.title, t.artist));
        if (back)
            saveDeleted();
    }
    m_videos = std::move(r.videos);
    applyVideoNames();
    m_podcasts = std::move(r.podcasts);
    m_audiobooks = std::move(r.audiobooks);
    rebuildIndex();

    m_progressTimer.stop();
    m_scanning = false;
    ++m_revision;
    saveCache();
    emit changed();
    emit scanningChanged();
    emit progressChanged();

    if (m_rescanPending) {
        m_rescanPending = false;
        rescan();
    }
}

QString Library::cachePath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/library.json");
}

void Library::loadCache()
{
    QFile f(cachePath());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    if (root.value(QStringLiteral("version")).toInt() != kCacheVersion)
        return;
    const QJsonArray arr = root.value(QStringLiteral("tracks")).toArray();
    m_tracks.reserve(arr.size());
    for (const QJsonValue &v : arr)
        m_tracks.push_back(fromJson(v.toObject()));
    mergeDuplicates(m_tracks);
}

void Library::saveCache() const
{
    QJsonArray arr;
    for (const Track &t : m_tracks)
        arr.append(toJson(t));
    QJsonObject root;
    root.insert(QStringLiteral("version"), kCacheVersion);
    root.insert(QStringLiteral("tracks"), arr);

    QSaveFile f(cachePath());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    f.commit();
}

QStringList Library::artists() const
{
    QHash<QString, QString> seen;
    for (const Track &t : m_tracks) {
        const QString a = displayArtist(t);
        const QString k = a.toLower();
        if (!seen.contains(k))
            seen.insert(k, a);
    }
    QStringList out = seen.values();
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return keyLess(sortKey(a), sortKey(b));
    });
    return out;
}

QStringList Library::genres() const
{
    QHash<QString, QString> seen;
    for (const Track &t : m_tracks) {
        const QString g = genreOf(t);
        if (!seen.contains(g.toLower()))
            seen.insert(g.toLower(), g);
    }
    QStringList out = seen.values();
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return keyLess(a.toLower(), b.toLower());
    });
    return out;
}

QVariantList Library::albums(const QString &artist) const
{
    QList<AlbumAgg> list = aggregateAlbums(m_tracks, artist);
    if (artist.isEmpty()) {
        std::sort(list.begin(), list.end(), [](const AlbumAgg &a, const AlbumAgg &b) {
            return keyLess(sortKey(a.title), sortKey(b.title));
        });
    } else {
        std::sort(list.begin(), list.end(), [](const AlbumAgg &a, const AlbumAgg &b) {
            if (a.year != b.year)
                return a.year < b.year;
            return keyLess(sortKey(a.title), sortKey(b.title));
        });
    }
    QVariantList out;
    out.reserve(list.size());
    for (const AlbumAgg &a : list)
        out.append(albumMap(a));
    return out;
}

QVariantList Library::recentAlbums(int count) const
{
    QList<AlbumAgg> list = aggregateAlbums(m_tracks, QString());
    std::sort(list.begin(), list.end(), [](const AlbumAgg &a, const AlbumAgg &b) {
        return a.newest > b.newest;
    });
    QVariantList out;
    for (int i = 0; i < list.size() && i < count; ++i)
        out.append(albumMap(list.at(i)));
    return out;
}

QVariantList Library::songs(const QString &artist, const QString &album) const
{
    struct Row { QString key; const Track *t; };
    QVector<Row> rows;
    const QString wantArtist = artist.toLower();
    const QString wantAlbum = album.toLower();
    for (const Track &t : m_tracks) {
        if (!artist.isEmpty() && displayArtist(t).toLower() != wantArtist)
            continue;
        if (!album.isEmpty() && t.album.toLower() != wantAlbum)
            continue;
        rows.push_back({album.isEmpty() && artist.isEmpty() ? sortKey(t.title) : sortKey(t.album), &t});
    }

    std::sort(rows.begin(), rows.end(), [&](const Row &a, const Row &b) {
        if (album.isEmpty() && artist.isEmpty())
            return keyLess(a.key, b.key);                   // every song: by title
        if (a.key != b.key)
            return keyLess(a.key, b.key);                   // by album
        if (a.t->disc != b.t->disc)
            return a.t->disc < b.t->disc;
        if (a.t->trackNo != b.t->trackNo)
            return a.t->trackNo < b.t->trackNo;
        return keyLess(sortKey(a.t->title), sortKey(b.t->title));
    });

    QVariantList out;
    out.reserve(rows.size());
    for (const Row &r : rows)
        out.append(trackMap(*r.t));
    return out;
}

QVariantList Library::songsInGenre(const QString &genre) const
{
    QVector<const Track *> rows;
    const QString want = genre.toLower();
    for (const Track &t : m_tracks)
        if (genreOf(t).toLower() == want)
            rows.push_back(&t);
    std::sort(rows.begin(), rows.end(), [](const Track *a, const Track *b) {
        const QString aa = sortKey(displayArtist(*a)), ba = sortKey(displayArtist(*b));
        if (aa != ba)
            return keyLess(aa, ba);
        const QString al = sortKey(a->album), bl = sortKey(b->album);
        if (al != bl)
            return keyLess(al, bl);
        if (a->disc != b->disc)
            return a->disc < b->disc;
        return a->trackNo < b->trackNo;
    });
    QVariantList out;
    out.reserve(rows.size());
    for (const Track *t : rows)
        out.append(trackMap(*t));
    return out;
}

const QVector<MediaItem> &Library::mediaFor(const QString &kind) const
{
    if (kind == QLatin1String("podcasts"))
        return m_podcasts;
    if (kind == QLatin1String("audiobooks"))
        return m_audiobooks;
    return m_videos;
}

QVariantList Library::mediaItems(const QString &kind) const
{
    QVector<const MediaItem *> rows;
    for (const MediaItem &m : mediaFor(kind))
        rows.push_back(&m);
    std::sort(rows.begin(), rows.end(), [](const MediaItem *a, const MediaItem *b) {
        const QString ag = a->group.toLower(), bg = b->group.toLower();
        if (ag != bg)
            return keyLess(ag, bg);
        return keyLess(a->path.toLower(), b->path.toLower()); // file order = part/episode order
    });
    QVariantList out;
    out.reserve(rows.size());
    for (const MediaItem *m : rows) {
        QVariantMap v;
        v.insert(QStringLiteral("title"), m->title);
        v.insert(QStringLiteral("artist"), m->group);
        v.insert(QStringLiteral("album"), QString());
        v.insert(QStringLiteral("group"), m->group);
        v.insert(QStringLiteral("length"), mmss(m->durationMs));
        v.insert(QStringLiteral("path"), m->path);
        v.insert(QStringLiteral("url"), urlFor(m->path));
        v.insert(QStringLiteral("art"), m->thumb);
        v.insert(QStringLiteral("kind"), m->kind);
        out.append(v);
    }
    return out;
}

QStringList Library::mediaGroups(const QString &kind) const
{
    QSet<QString> seen;
    for (const MediaItem &m : mediaFor(kind))
        seen.insert(m.group);
    QStringList out(seen.begin(), seen.end());
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return keyLess(a.toLower(), b.toLower());
    });
    return out;
}

QString Library::formatSize(double bytes) const
{
    if (bytes >= 1e9)
        return QString::number(bytes / 1e9, 'f', 1) + QStringLiteral(" GB");
    if (bytes >= 1e6)
        return QString::number(bytes / 1e6, 'f', 0) + QStringLiteral(" MB");
    if (bytes >= 1e3)
        return QString::number(bytes / 1e3, 'f', 0) + QStringLiteral(" KB");
    return QString::number(bytes, 'f', 0) + QStringLiteral(" bytes");
}

QString Library::pathFromUrl(const QUrl &url) const
{
    return url.isLocalFile() ? url.toLocalFile() : url.toString();
}

QUrl Library::urlFromPath(const QString &path) const
{
    return QUrl::fromLocalFile(path.isEmpty() ? QDir::homePath() : path);
}

bool Library::folderExists(const QString &path) const
{
    return !path.trimmed().isEmpty() && QFileInfo(path.trimmed()).isDir();
}

// ---------------------------------------------------------------------------
// Right-click actions
// ---------------------------------------------------------------------------

namespace {

QString appDataFile(const QString &name)
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QLatin1Char('/') + name;
}

TagLib::String toTag(const QString &s)
{
    return TagLib::String(s.toUtf8().constData(), TagLib::String::UTF8);
}

// Writes the changed fields with TagLib. MP3s are saved as ID3v2.3,
// because the Zune ignores ID3v2.4 tags.
// Save a TagLib file. MP3s are written as ID3v2.3, because the Zune
// ignores ID3v2.4 tags.
bool saveForZune(TagLib::FileRef &ref)
{
    if (auto *mp3 = dynamic_cast<TagLib::MPEG::File *>(ref.file())) {
        int tags = TagLib::MPEG::File::ID3v2;
        if (mp3->hasID3v1Tag())
            tags |= TagLib::MPEG::File::ID3v1;
        return mp3->save(tags, TagLib::File::StripNone, TagLib::ID3v2::v3);
    }
    return ref.save();
}

bool writeTags(const QString &path, const QVariantMap &changes)
{
    static const QList<QPair<QString, QString>> keys = {
        {QStringLiteral("title"), QStringLiteral("TITLE")},
        {QStringLiteral("artist"), QStringLiteral("ARTIST")},
        {QStringLiteral("albumArtist"), QStringLiteral("ALBUMARTIST")},
        {QStringLiteral("album"), QStringLiteral("ALBUM")},
        {QStringLiteral("genre"), QStringLiteral("GENRE")},
        {QStringLiteral("year"), QStringLiteral("DATE")},
        {QStringLiteral("trackNo"), QStringLiteral("TRACKNUMBER")},
        {QStringLiteral("disc"), QStringLiteral("DISCNUMBER")},
        {QStringLiteral("composer"), QStringLiteral("COMPOSER")},   // audiobooks: the narrator
        {QStringLiteral("series"), QStringLiteral("SERIES")},
        {QStringLiteral("seriesPart"), QStringLiteral("SERIES-PART")},
        {QStringLiteral("movementName"), QStringLiteral("MOVEMENTNAME")},     // series, the Apple Books way
        {QStringLiteral("movementNumber"), QStringLiteral("MOVEMENTNUMBER")},
    };

    const QByteArray native = QFile::encodeName(path);
    TagLib::FileRef ref(native.constData());
    if (ref.isNull() || !ref.file())
        return false;

    TagLib::PropertyMap props = ref.file()->properties();
    for (const auto &k : keys) {
        if (!changes.contains(k.first))
            continue;
        const QString value = changes.value(k.first).toString().trimmed();
        const TagLib::String key = toTag(k.second);
        if (value.isEmpty())
            props.erase(key);
        else
            props.replace(key, TagLib::StringList(toTag(value)));
    }
    ref.file()->setProperties(props);
    return saveForZune(ref);
}

// Puts a JPEG in the file as its front cover (MP3 APIC, M4A covr, FLAC/Ogg
// picture, WMA WM/Picture), replacing any cover already there.
bool embedPicture(const QString &path, const QByteArray &jpeg)
{
    const QByteArray native = QFile::encodeName(path);
    TagLib::FileRef ref(native.constData());
    if (ref.isNull() || !ref.file())
        return false;
    const TagLib::ByteVector data(jpeg.constData(), static_cast<unsigned int>(jpeg.size()));
#if TAGLIB_MAJOR_VERSION >= 2
    TagLib::VariantMap picture;
    picture.insert("data", TagLib::Variant(data));
    picture.insert("pictureType", TagLib::Variant(TagLib::String("Front Cover")));
    picture.insert("mimeType", TagLib::Variant(TagLib::String("image/jpeg")));
    picture.insert("description", TagLib::Variant(TagLib::String("")));
    TagLib::List<TagLib::VariantMap> pictures;
    pictures.append(picture);
    if (!ref.file()->setComplexProperties("PICTURE", pictures))
        return false;
#else
    // Older TagLib: MP3 only.
    auto *mp3 = dynamic_cast<TagLib::MPEG::File *>(ref.file());
    if (!mp3)
        return false;
    TagLib::ID3v2::Tag *tag = mp3->ID3v2Tag(true);
    tag->removeFrames("APIC");
    auto *frame = new TagLib::ID3v2::AttachedPictureFrame;
    frame->setMimeType("image/jpeg");
    frame->setType(TagLib::ID3v2::AttachedPictureFrame::FrontCover);
    frame->setPicture(data);
    tag->addFrame(frame);
#endif
    return saveForZune(ref);
}

QString ratingText(int rating)
{
    if (rating == 8)
        return QStringLiteral("I like it");
    if (rating == 3)
        return QStringLiteral("I don't like it");
    return QStringLiteral("unrated");
}

QString cleanName(const QString &name)
{
    QString out = name.trimmed();
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : out)
        if (bad.contains(c))
            c = QLatin1Char('_');
    return out;
}

} // namespace

void Library::rebuildIndex()
{
    m_indexByPath.clear();
    m_indexByPath.reserve(m_tracks.size());
    for (int i = 0; i < m_tracks.size(); ++i)
        m_indexByPath.insert(m_tracks.at(i).path, i);
}

QVariantMap Library::trackMap(const Track &t) const
{
    QVariantMap m = songMap(t);
    m.insert(QStringLiteral("rating"), m_ratings.value(t.path, 0));
    m.insert(QStringLiteral("albumArtist"), displayArtist(t));
    m.insert(QStringLiteral("genre"), t.genre);
    return m;
}

QString Library::folderOf(const QString &path) const
{
    return QFileInfo(path).absolutePath();
}

void Library::loadRatings()
{
    QFile f(appDataFile(QStringLiteral("ratings.json")));
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject o = QJsonDocument::fromJson(f.readAll()).object();
    for (auto it = o.begin(); it != o.end(); ++it)
        m_ratings.insert(it.key(), it.value().toInt());
}

void Library::saveRatings() const
{
    QJsonObject o;
    for (auto it = m_ratings.cbegin(); it != m_ratings.cend(); ++it)
        o.insert(it.key(), it.value());
    QSaveFile f(appDataFile(QStringLiteral("ratings.json")));
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(o).toJson(QJsonDocument::Compact));
    f.commit();
}

void Library::setRating(const QStringList &paths, int rating)
{
    for (const QString &p : paths) {
        if (rating == 8 || rating == 3)
            m_ratings.insert(p, rating);
        else
            m_ratings.remove(p);
    }
    saveRatings();
    ++m_revision;
    emit changed();
}

QVariantMap Library::deleteFiles(const QStringList &paths)
{
    QSet<QString> gone;
    QStringList failed;
    for (const QString &p : paths) {
        if (QFile::moveToTrash(p) || !QFileInfo::exists(p))
            gone.insert(p);
        else
            failed << QFileInfo(p).fileName();
    }

    auto drop = [&gone](auto &items) {
        items.erase(std::remove_if(items.begin(), items.end(),
                                   [&gone](const auto &x) { return gone.contains(x.path); }),
                    items.end());
    };
    // Songs deleted here come off the Zune next time it's connected.
    bool removals = false;
    for (const Track &t : std::as_const(m_tracks)) {
        if (!gone.contains(t.path))
            continue;
        m_zuneRemovals.insert(songIdentity(t.title, t.artist));
        m_deleted.insert(songIdentity(t.title, t.artist));
        if (!t.albumArtist.isEmpty()) {
            m_zuneRemovals.insert(songIdentity(t.title, t.albumArtist));
            m_deleted.insert(songIdentity(t.title, t.albumArtist));
        }
        removals = true;
    }
    if (removals) {
        saveZuneRemovals();
        saveDeleted();
    }
    drop(m_tracks);
    drop(m_videos);
    drop(m_podcasts);
    drop(m_audiobooks);
    for (const QString &p : std::as_const(gone))
        m_ratings.remove(p);

    rebuildIndex();
    saveCache();
    saveRatings();
    ++m_revision;
    emit changed();

    QVariantMap result;
    result.insert(QStringLiteral("deleted"), int(gone.size()));
    result.insert(QStringLiteral("failed"), failed);
    return result;
}

QVariantMap Library::tagsFor(const QStringList &paths) const
{
    QVariantMap out;
    QVariantMap mixed;
    bool first = true;
    auto field = [&](const QString &key, const QString &value) {
        if (first)
            out.insert(key, value);
        else if (out.value(key).toString() != value || mixed.contains(key)) {
            out.insert(key, QString());
            mixed.insert(key, true);
        }
    };
    int count = 0;
    for (const QString &p : paths) {
        const int idx = m_indexByPath.value(p, -1);
        if (idx < 0)
            continue;
        const Track &t = m_tracks.at(idx);
        field(QStringLiteral("title"), t.title);
        field(QStringLiteral("artist"), t.artist);
        field(QStringLiteral("albumArtist"), t.albumArtist);
        field(QStringLiteral("album"), t.album);
        field(QStringLiteral("genre"), t.genre);
        field(QStringLiteral("year"), t.year > 0 ? QString::number(t.year) : QString());
        field(QStringLiteral("trackNo"), t.trackNo > 0 ? QString::number(t.trackNo) : QString());
        field(QStringLiteral("disc"), t.disc > 0 ? QString::number(t.disc) : QString());
        first = false;
        ++count;
    }
    out.insert(QStringLiteral("mixed"), mixed);
    out.insert(QStringLiteral("count"), count);
    return out;
}

QString Library::editTags(const QStringList &paths, const QVariantMap &changes)
{
    if (changes.isEmpty())
        return QString();
    QStringList failed;
    for (const QString &path : paths) {
        if (!writeTags(path, changes)) {
            failed << QFileInfo(path).fileName();
            continue;
        }
        const int idx = m_indexByPath.value(path, -1);
        if (idx < 0)
            continue;
        Track &t = m_tracks[idx];
        const QFileInfo fi(path);
        Track fresh;
        fresh.path = path;
        fresh.size = fi.size();
        fresh.mtime = fi.lastModified().toSecsSinceEpoch();
        probeFile(path, fresh);
        if (fresh.title.isEmpty())
            fresh.title = titleFromFileName(fi.completeBaseName());
        if (fresh.artist.isEmpty())
            fresh.artist = QStringLiteral("Unknown Artist");
        if (fresh.album.isEmpty())
            fresh.album = QStringLiteral("Unknown Album");
        fresh.art = t.art;
        t = fresh;
    }
    saveCache();
    ++m_revision;
    emit changed();
    if (failed.isEmpty())
        return QString();
    return QStringLiteral("couldn't save changes to: ") + failed.join(QStringLiteral(", "));
}

QVariantMap Library::fileInfo(const QString &path) const
{
    QVariantList rows;
    auto add = [&rows](const QString &label, const QString &value) {
        if (value.isEmpty())
            return;
        QVariantMap r;
        r.insert(QStringLiteral("label"), label);
        r.insert(QStringLiteral("value"), value);
        rows.append(r);
    };

    const QFileInfo fi(path);
    QString title = fi.completeBaseName();
    const int idx = m_indexByPath.value(path, -1);
    if (idx >= 0) {
        const Track &t = m_tracks.at(idx);
        title = t.title;
        add(QStringLiteral("artist"), t.artist);
        add(QStringLiteral("album artist"), t.albumArtist);
        add(QStringLiteral("album"), t.album);
        add(QStringLiteral("genre"), t.genre);
        add(QStringLiteral("year"), t.year > 0 ? QString::number(t.year) : QString());
        add(QStringLiteral("track"), t.trackNo > 0 ? QString::number(t.trackNo) : QString());
        add(QStringLiteral("disc"), t.disc > 0 ? QString::number(t.disc) : QString());
        add(QStringLiteral("length"), mmss(t.durationMs));
        if (t.durationMs > 0)
            add(QStringLiteral("bit rate"),
                QString::number(qRound(double(fi.size()) * 8.0 / t.durationMs)) + QStringLiteral(" kbps (average)"));
        add(QStringLiteral("rating"), ratingText(m_ratings.value(path, 0)));
    }
    add(QStringLiteral("format"), fi.suffix().toUpper());
    add(QStringLiteral("size"), formatSize(double(fi.size())));
    add(QStringLiteral("modified"), QLocale().toString(fi.lastModified(), QLocale::ShortFormat));
    add(QStringLiteral("file"), fi.fileName());
    add(QStringLiteral("folder"), fi.absolutePath());

    QVariantMap out;
    out.insert(QStringLiteral("title"), title);
    out.insert(QStringLiteral("rows"), rows);
    return out;
}

QVariantList Library::smartDj(const QString &path) const
{
    const int idx = m_indexByPath.value(path, -1);
    if (idx < 0)
        return {};
    const Track &seed = m_tracks.at(idx);
    const QString artist = displayArtist(seed).toLower();
    const QString genre = genreOf(seed).toLower();

    QVector<const Track *> pool;
    for (const Track &t : m_tracks) {
        if (&t == &seed)
            continue;
        const bool sameArtist = displayArtist(t).toLower() == artist;
        const bool sameGenre = genre != QLatin1String("unknown") && genreOf(t).toLower() == genre;
        if (sameArtist || sameGenre)
            pool.push_back(&t);
    }
    std::shuffle(pool.begin(), pool.end(), *QRandomGenerator::global());

    QVariantList out;
    out.append(trackMap(seed));
    for (int i = 0; i < pool.size() && i < 49; ++i)
        out.append(trackMap(*pool.at(i)));
    return out;
}

// ---- playlists ----

namespace {
bool numberedTitle(const Track &t)
{
    static const QRegularExpression twice(QStringLiteral("^\\d{1,3}\\s*-\\s*\\d{1,3}\\s*-\\s*"));
    static const QRegularExpression once(QStringLiteral("^(\\d{1,3})\\s*-\\s*\\S"));
    if (strippedTitle(t.title) == t.title)
        return false;
    if (twice.match(t.title).hasMatch())
        return true;
    const QRegularExpressionMatch m = once.match(t.title);
    return m.hasMatch() && t.trackNo > 0 && m.captured(1).toInt() == t.trackNo;
}
} // namespace

int Library::numberedTitles() const
{
    int n = 0;
    for (const Track &t : m_tracks)
        if (numberedTitle(t))
            ++n;
    return n;
}

int Library::fixNumberedTitles()
{
    QMap<QString, QStringList> byTitle;   // clean title -> files (copies of one song go together)
    int count = 0;
    for (const Track &t : std::as_const(m_tracks))
        if (numberedTitle(t)) {
            byTitle[strippedTitle(t.title)].append(t.path);
            ++count;
        }
    int failed = 0;
    for (auto it = byTitle.constBegin(); it != byTitle.constEnd(); ++it) {
        QVariantMap change;
        change.insert(QStringLiteral("title"), it.key());
        const QString err = editTags(it.value(), change);
        if (!err.isEmpty())
            failed += int(err.count(QLatin1Char(','))) + 1;
    }
    return count - failed;
}

QString Library::playlistDir() const
{
    return m_folders.music + QStringLiteral("/Playlists");
}

QString Library::playlistFile(const QString &name) const
{
    const QString m3u8 = playlistDir() + QLatin1Char('/') + name + QStringLiteral(".m3u8");
    const QString m3u = playlistDir() + QLatin1Char('/') + name + QStringLiteral(".m3u");
    if (!QFileInfo::exists(m3u8) && QFileInfo::exists(m3u))
        return m3u;
    return m3u8;
}

QStringList Library::playlists() const
{
    QStringList out;
    const QStringList files = QDir(playlistDir()).entryList(
        {QStringLiteral("*.m3u8"), QStringLiteral("*.m3u")}, QDir::Files);
    for (const QString &f : files) {
        const QString name = QFileInfo(f).completeBaseName();
        if (!out.contains(name))
            out << name;
    }
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return keyLess(a.toLower(), b.toLower());
    });
    return out;
}

QStringList Library::readPlaylist(const QString &name) const
{
    QStringList out;
    QFile f(playlistFile(name));
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return out;
    QTextStream in(&f);
    const QDir base(playlistDir());
    while (!in.atEnd()) {
        const QString line = in.readLine().trimmed();
        if (line.isEmpty() || line.startsWith(QLatin1Char('#')))
            continue;
        out << QDir::cleanPath(base.absoluteFilePath(line));
    }
    return out;
}

bool Library::writePlaylist(const QString &name, const QStringList &paths)
{
    QDir().mkpath(playlistDir());
    QSaveFile f(playlistDir() + QLatin1Char('/') + name + QStringLiteral(".m3u8"));
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text))
        return false;
    QByteArray data("#EXTM3U\n");
    for (const QString &p : paths)
        data += p.toUtf8() + '\n';
    f.write(data);
    return f.commit();
}

QVariantList Library::playlistSongs(const QString &name) const
{
    QVariantList out;
    const QStringList paths = readPlaylist(name);
    for (int row = 0; row < paths.size(); ++row) {
        const int idx = m_indexByPath.value(paths.at(row), -1);
        if (idx < 0)
            continue;
        QVariantMap m = trackMap(m_tracks.at(idx));
        m.insert(QStringLiteral("row"), row);
        out.append(m);
    }
    return out;
}

QString Library::createPlaylist(const QString &name)
{
    const QString base = cleanName(name);
    if (base.isEmpty())
        return QString();
    QString unique = base;
    for (int n = 2; QFileInfo::exists(playlistFile(unique)); ++n)
        unique = base + QLatin1Char(' ') + QString::number(n);
    if (!writePlaylist(unique, {}))
        return QString();
    ++m_playlistRevision;
    emit playlistsChanged();
    return unique;
}

bool Library::addToPlaylist(const QString &name, const QStringList &paths)
{
    const bool ok = writePlaylist(name, readPlaylist(name) + paths);
    ++m_playlistRevision;
    emit playlistsChanged();
    return ok;
}

bool Library::removeFromPlaylist(const QString &name, const QVariantList &rows)
{
    QSet<int> drop;
    for (const QVariant &r : rows)
        drop.insert(r.toInt());
    const QStringList paths = readPlaylist(name);
    QStringList keep;
    for (int i = 0; i < paths.size(); ++i)
        if (!drop.contains(i))
            keep << paths.at(i);
    const bool ok = writePlaylist(name, keep);
    ++m_playlistRevision;
    emit playlistsChanged();
    return ok;
}

bool Library::deletePlaylist(const QString &name)
{
    const bool ok = QFile::moveToTrash(playlistFile(name));
    ++m_playlistRevision;
    emit playlistsChanged();
    return ok;
}

// ---- importing from the Zune ----

QVariantList Library::missingFrom(const QVariantList &deviceSongs) const
{
    auto key = [](const QString &title, const QString &artist) {
        return songIdentity(title, artist);
    };
    QSet<QString> have;
    have.reserve(m_tracks.size() * 2);
    for (const Track &t : m_tracks) {
        have.insert(key(t.title, t.artist));
        if (!t.albumArtist.isEmpty())
            have.insert(key(t.title, t.albumArtist));
    }
    QVariantList out;
    for (const QVariant &v : deviceSongs) {
        const QVariantMap s = v.toMap();
        const QString k = key(s.value(QStringLiteral("title")).toString(), s.value(QStringLiteral("artist")).toString());
        if (!have.contains(k) && !m_zuneRemovals.contains(k))   // never copy back what you deleted
            out.append(s);
    }
    return out;
}

QVariantList Library::findDuplicates(bool acrossAlbums) const
{
    // Copies are found two ways, then joined: the same song by name (title + artist),
    // and the same audio in one folder (same track number and length to the second),
    // which catches copies whose titles got mangled or cut off ("47361 Im Still", "(2) (2)").
    const int n = int(m_tracks.size());
    QVector<int> parent(n);
    for (int i = 0; i < n; ++i)
        parent[i] = i;
    std::function<int(int)> root = [&](int i) { return parent[i] == i ? i : (parent[i] = root(parent[i])); };
    auto join = [&](int a, int b) { parent[root(a)] = root(b); };
    QHash<QString, int> firstByName, firstByAudio;
    for (int i = 0; i < n; ++i) {
        const Track &t = m_tracks.at(i);
        if (!normName(t.title).isEmpty()) {
            QString k = songIdentity(t.title, t.artist);
            if (!acrossAlbums)
                k += QChar(0x1F) + normName(t.album);
            auto it = firstByName.constFind(k);
            if (it == firstByName.constEnd()) firstByName.insert(k, i); else join(i, it.value());
        }
        if (t.durationMs > 0) {
            const QString a = QFileInfo(t.path).absolutePath() + QChar(0x1F) + QString::number(t.trackNo)
                              + QChar(0x1F) + QString::number((t.durationMs + 500) / 1000);
            auto it = firstByAudio.constFind(a);
            if (it == firstByAudio.constEnd()) firstByAudio.insert(a, i); else join(i, it.value());
        }
    }
    QHash<int, QVector<int>> byId;
    for (int i = 0; i < n; ++i)
        byId[root(i)].append(i);
    // Enough about each copy to tell them apart.
    auto copy = [this](const Track &t) {
        QVariantMap m = trackMap(t);
        const QFileInfo fi(t.path);
        m.insert(QStringLiteral("file"), fi.fileName());
        m.insert(QStringLiteral("folder"), fi.absolutePath());
        m.insert(QStringLiteral("format"), fi.suffix().toUpper());
        m.insert(QStringLiteral("size"), double(t.size));
        m.insert(QStringLiteral("kbps"), t.durationMs > 0 ? int(double(t.size) * 8.0 / t.durationMs + 0.5) : 0);
        return m;
    };
    auto worse = [](const QString &p) {
        return p.contains(QLatin1String("/From Friends/")) || p.contains(QLatin1String("/From Zune/"));
    };
    // The original studio album beats a greatest-hits, live album or soundtrack.
    static const QRegularExpression compilation(QStringLiteral(
        "\\b(greatest hits|best of|the best|hits|collection|essential|essentials|anthology|gold|"
        "number ones|#1s|singles|retrospective|definitive|ultimate|platinum|b-sides|rarities|"
        "live|unplugged|in concert|acoustic|soundtrack|o\\.?s\\.?t\\.?|music from|now that's what|"
        "karaoke|tribute|remix|remixes|remixed)\\b"), QRegularExpression::CaseInsensitiveOption);
    auto lesserAlbum = [](const Track &t) {
        return compilation.match(t.album).hasMatch()
               || displayArtist(t).compare(QLatin1String("Various Artists"), Qt::CaseInsensitive) == 0;
    };
    QVariantList out;
    for (const QVector<int> &all : std::as_const(byId)) {
        if (all.size() < 2)
            continue;
        // Split by length: a live version or a remix of a different length isn't a duplicate.
        QVector<int> left = all;
        while (left.size() > 1) {
            const Track &first = m_tracks.at(left.first());
            QVector<int> same, rest;
            for (int i : std::as_const(left)) {
                const Track &t = m_tracks.at(i);
                const bool close = first.durationMs <= 0 || t.durationMs <= 0
                                   || std::abs(first.durationMs - t.durationMs) <= 3000;
                (close ? same : rest).append(i);
            }
            left = rest;
            if (same.size() < 2)
                continue;
            std::sort(same.begin(), same.end(), [&](int a, int b) {
                const Track &x = m_tracks.at(a), &y = m_tracks.at(b);
                if (junkTitle(x.title) != junkTitle(y.title))
                    return !junkTitle(x.title);                   // a clean title over "08 - 08 - …" / "(2) (2)"
                if (x.title != y.title && (x.title.startsWith(y.title) || y.title.startsWith(x.title)))
                    return x.title.size() > y.title.size();       // the whole title over a cut-off one
                if (lesserAlbum(x) != lesserAlbum(y))
                    return !lesserAlbum(x);                       // studio album first
                if (x.year > 0 && y.year > 0 && x.year != y.year)
                    return x.year < y.year;                       // then the original (earlier) release
                if (strippedTitle(x.title).size() != x.title.size() || strippedTitle(y.title).size() != y.title.size()) {
                    const bool xc = strippedTitle(x.title) == x.title, yc = strippedTitle(y.title) == y.title;
                    if (xc != yc)
                        return xc;                                // a clean title over "08 - 08 - …"
                    if (x.title.size() != y.title.size())
                        return x.title.size() < y.title.size();
                }
                if (x.size != y.size)
                    return x.size > y.size;                       // then the better-quality file
                if (worse(x.path) != worse(y.path))
                    return !worse(x.path);
                return x.path < y.path;
            });
            QVariantList extra;
            for (int k = 1; k < same.size(); ++k)
                extra.append(copy(m_tracks.at(same.at(k))));
            QVariantMap g;
            g.insert(QStringLiteral("title"), m_tracks.at(same.first()).title);
            g.insert(QStringLiteral("artist"), m_tracks.at(same.first()).artist);
            g.insert(QStringLiteral("keep"), copy(m_tracks.at(same.first())));
            g.insert(QStringLiteral("extra"), extra);
            out.append(g);
        }
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        const int c = QString::localeAwareCompare(x.value(QStringLiteral("artist")).toString(), y.value(QStringLiteral("artist")).toString());
        return c != 0 ? c < 0 : x.value(QStringLiteral("title")).toString() < y.value(QStringLiteral("title")).toString();
    });
    return out;
}

QVariantList Library::findLive() const
{
    static const QRegularExpression liveTitle(QStringLiteral(
        "[\\(\\[]\\s*live\\b[^\\)\\]]*[\\)\\]]|\\s-\\s*live\\b|\\blive (at|from|in|on)\\b|\\bunplugged\\b|\\bin concert\\b"),
        QRegularExpression::CaseInsensitiveOption);
    static const QRegularExpression liveAlbum(QStringLiteral(
        "^live!?$|^live\\s*[:\\-\\x{2013}(\\[]|^live\\s+\\d|\\blive!?$|[\\(\\[]\\s*live\\b|\\blive (at|from|in|on)\\b|\\bunplugged\\b|\\bin concert\\b|\\bthe concert\\b"),
        QRegularExpression::CaseInsensitiveOption);
    QVariantList out;
    for (const Track &t : m_tracks) {
        QString why;
        const QRegularExpressionMatch mt = liveTitle.match(t.title);
        if (mt.hasMatch()) {
            why = QStringLiteral("title says \"%1\"").arg(mt.captured(0).trimmed());
        } else {
            const QRegularExpressionMatch ma = liveAlbum.match(t.album);
            if (ma.hasMatch())
                why = QStringLiteral("on the album \"%1\"").arg(t.album);
        }
        if (why.isEmpty())
            continue;
        QVariantMap m = trackMap(t);
        m.insert(QStringLiteral("why"), why);
        out.append(m);
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        const int c = QString::localeAwareCompare(x.value(QStringLiteral("albumArtist")).toString(), y.value(QStringLiteral("albumArtist")).toString());
        if (c != 0) return c < 0;
        const int d = QString::localeAwareCompare(x.value(QStringLiteral("album")).toString(), y.value(QStringLiteral("album")).toString());
        if (d != 0) return d < 0;
        return x.value(QStringLiteral("trackNo")).toInt() < y.value(QStringLiteral("trackNo")).toInt();
    });
    return out;
}

QVariantList Library::duplicatesIn(const QVariantList &songs) const
{
    // Copies on the Zune: the same song by name (title + artist, numbers and "(2)"s
    // stuck on ignored), or on the same album with the same length where one title is
    // mangled ("08 - 08 - …", "(2) (2") or cut off ("47361 Im Still" next to
    // "47361 Im Still Fine"). The clean, complete title is the one kept.
    const int n = int(songs.size());
    QVector<QVariantMap> s(n);
    QVector<QString> name(n), title(n);
    QVector<bool> junk(n);
    QVector<int> parent(n);
    std::function<int(int)> root = [&](int i) { return parent[i] == i ? i : (parent[i] = root(parent[i])); };
    QHash<QString, int> byName;
    QHash<QString, QVector<int>> byAudio;   // album | length
    for (int i = 0; i < n; ++i) {
        s[i] = songs.at(i).toMap();
        parent[i] = i;
        title[i] = s[i].value(QStringLiteral("title")).toString();
        name[i] = normName(strippedTitle(title[i]));
        junk[i] = junkTitle(title[i]);
        const QString id = songIdentity(title[i], s[i].value(QStringLiteral("artist")).toString());
        auto it = byName.constFind(id);
        if (it == byName.constEnd()) byName.insert(id, i); else parent[root(i)] = root(it.value());
        const QString len = s[i].value(QStringLiteral("length")).toString();
        if (!len.isEmpty())
            byAudio[normName(s[i].value(QStringLiteral("album")).toString()) + QChar(0x1F) + len].append(i);
    }
    for (const QVector<int> &b : std::as_const(byAudio))
        for (int x = 0; x < b.size(); ++x)
            for (int y = x + 1; y < b.size(); ++y) {
                const int a = b[x], c = b[y];
                const bool related = name[a] == name[c] || junk[a] || junk[c]
                                     || (!name[a].isEmpty() && !name[c].isEmpty()
                                         && (name[a].startsWith(name[c]) || name[c].startsWith(name[a])));
                if (related)
                    parent[root(a)] = root(c);
            }
    QHash<int, QVector<int>> groups;
    QVector<int> order;
    for (int i = 0; i < n; ++i) {
        const int r = root(i);
        if (!groups.contains(r))
            order.append(r);
        groups[r].append(i);
    }
    // Keep the copy whose title is exactly the one in your collection, so a sync
    // doesn't see it as missing and send it again.
    QSet<QString> exact;
    for (const Track &t : m_tracks)
        exact.insert(normName(t.title));
    QVector<bool> mine(n);
    for (int i = 0; i < n; ++i)
        mine[i] = exact.contains(normName(title[i]));
    QVariantList out;
    for (int r : std::as_const(order)) {
        QVector<int> g = groups.value(r);
        if (g.size() < 2)
            continue;
        std::sort(g.begin(), g.end(), [&](int a, int b) {
            if (mine[a] != mine[b])
                return bool(mine[a]);
            if (junk[a] != junk[b])
                return !junk[a];                       // a clean title
            if (title[a].size() != title[b].size())
                return title[a].size() > title[b].size();   // the whole title, not a cut-off one
            return a < b;
        });
        QVariantList extra;
        for (int k = 1; k < g.size(); ++k)
            extra.append(s[g[k]]);
        QVariantMap m;
        m.insert(QStringLiteral("title"), s[g[0]].value(QStringLiteral("title")));
        m.insert(QStringLiteral("artist"), s[g[0]].value(QStringLiteral("artist")));
        m.insert(QStringLiteral("keep"), s[g[0]]);
        m.insert(QStringLiteral("extra"), extra);
        out.append(m);
    }
    return out;
}

// ---- Zune mirror ----

namespace {
QString zuneSeenKey(const QString &name)
{
    return QStringLiteral("zune/seen/") + QString::fromLatin1(
        QCryptographicHash::hash(name.trimmed().toLower().toUtf8(), QCryptographicHash::Sha1).toHex().left(16));
}
QString zuneRemovalsFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/zune-removals.json");
}
} // namespace

QVariant Library::setting(const QString &key, const QVariant &fallback) const
{
    return QSettings().value(QStringLiteral("ui/") + key, fallback);
}

void Library::setSetting(const QString &key, const QVariant &value)
{
    QSettings().setValue(QStringLiteral("ui/") + key, value);
}

namespace {
QString launcherFile()
{
    return QDir::homePath() + QStringLiteral("/.local/share/applications/botched-sync.desktop");
}
QString launcherExec()
{
    QFile f(launcherFile());
    if (!f.open(QIODevice::ReadOnly | QIODevice::Text))
        return QString();
    for (const QByteArray &line : f.readAll().split('\n'))
        if (line.startsWith("Exec="))
            return QString::fromUtf8(line.mid(5)).trimmed().remove(QLatin1Char('"'));
    return QString();
}
void refreshLaunchers()
{
    QProcess::startDetached(QStringLiteral("update-desktop-database"),
                            {QDir::homePath() + QStringLiteral("/.local/share/applications")});
}
} // namespace

QString Library::runningAppImage() const
{
    return qEnvironmentVariable("APPIMAGE");
}

QString Library::launcherState() const
{
    if (!QFile::exists(launcherFile()))
        return QStringLiteral("none");
    const QString exec = launcherExec();
    const QString image = runningAppImage();
    if (exec == QCoreApplication::applicationFilePath() || (!image.isEmpty() && exec == image))
        return QStringLiteral("this");
    if (!image.isEmpty() && exec == QDir::homePath() + QStringLiteral("/Applications/BotchedSync.AppImage")
        && QFileInfo(exec).size() == QFileInfo(image).size())
        return QStringLiteral("this");   // the copy of this AppImage
    return QStringLiteral("other");
}

QString Library::addToLauncher()
{
    QString exec = QCoreApplication::applicationFilePath();
    const QString image = runningAppImage();
    if (!image.isEmpty()) {
        const QString apps = QDir::homePath() + QStringLiteral("/Applications");
        const QString dest = apps + QStringLiteral("/BotchedSync.AppImage");
        if (QFileInfo(image).absolutePath() == apps) {
            exec = image;                  // already kept there
        } else {
            QDir().mkpath(apps);
            if (QFile::exists(dest) && !QFile::remove(dest))
                return QStringLiteral("Couldn't replace %1.").arg(dest);
            if (!QFile::copy(image, dest))
                return QStringLiteral("Couldn't copy the app to %1.").arg(apps);
            QFile(dest).setPermissions(QFile(dest).permissions() | QFileDevice::ExeOwner | QFileDevice::ExeGroup
                                       | QFileDevice::ExeOther);
            exec = dest;
        }
    }
    const QString iconDir = QDir::homePath() + QStringLiteral("/.local/share/icons/hicolor/256x256/apps");
    const QString icon = iconDir + QStringLiteral("/botched-sync.png");
    QDir().mkpath(iconDir);
    QFile::remove(icon);
    QFile::copy(QStringLiteral(":/assets/botched-icon-256.png"), icon);
    QFile(icon).setPermissions(QFileDevice::ReadOwner | QFileDevice::WriteOwner | QFileDevice::ReadGroup | QFileDevice::ReadOther);

    QDir().mkpath(QFileInfo(launcherFile()).absolutePath());
    QFile f(launcherFile());
    if (!f.open(QIODevice::WriteOnly | QIODevice::Text | QIODevice::Truncate))
        return QStringLiteral("Couldn't write %1.").arg(launcherFile());
    f.write(QStringLiteral("[Desktop Entry]\n"
                           "Type=Application\n"
                           "Name=Botched Sync\n"
                           "Comment=Sync music, videos, podcasts and audiobooks to your Zune\n"
                           "Exec=\"%1\"\n"
                           "Icon=%2\n"
                           "Terminal=false\n"
                           "Categories=AudioVideo;Audio;Player;\n"
                           "StartupWMClass=zunesync\n").arg(exec, icon).toUtf8());
    f.close();
    refreshLaunchers();
    return QString();
}

void Library::removeFromLauncher()
{
    QFile::remove(launcherFile());
    refreshLaunchers();
}

void Library::notify(const QString &title, const QString &body) const
{
    if (!QStandardPaths::findExecutable(QStringLiteral("notify-send")).isEmpty())
        QProcess::startDetached(QStringLiteral("notify-send"),
                                {QStringLiteral("--app-name=Botched Sync"), QStringLiteral("--icon=botched-sync"), title, body});
}

QStringList Library::audiobookFiles() const
{
    QStringList out;
    out.reserve(m_audiobooks.size());
    for (const MediaItem &m : m_audiobooks)
        out.append(m.path);
    return out;
}

QString Library::bundledTool(const QString &fileName) const
{
    const QString path = QCoreApplication::applicationDirPath() + QLatin1Char('/') + fileName;
    return QFile::exists(path) ? QUrl::fromLocalFile(path).toString() : QString();
}

bool Library::zuneAccessReady() const
{
#ifdef Q_OS_LINUX
    for (const char *dir : {"/etc/udev/rules.d", "/usr/lib/udev/rules.d", "/lib/udev/rules.d"})
        if (!QDir(QString::fromLatin1(dir)).entryList({QStringLiteral("*zuuned*"), QStringLiteral("*zune*")}, QDir::Files).isEmpty())
            return true;
    return false;
#else
    return true;
#endif
}

void Library::setUpZuneAccess()
{
#ifdef Q_OS_LINUX
    // libzune's rule (packaging/68-zuuned.rules), installed twice as it asks.
    static const char rule[] =
        "# Zuuned: exclusive media-manager access for the active desktop user (from Botched Sync).\n"
        "ACTION==\"remove\", GOTO=\"zuuned_end\"\n"
        "SUBSYSTEM!=\"usb\", GOTO=\"zuuned_end\"\n"
        "ENV{DEVTYPE}!=\"usb_device\", GOTO=\"zuuned_end\"\n"
        "ATTR{idVendor}==\"045e\", ATTR{idProduct}==\"0710|063e\", TAG+=\"uaccess\", ENV{MTP_NO_PROBE}=\"1\", "
        "ENV{ID_MTP_DEVICE}=\"\", ENV{ID_GPHOTO2}=\"\", ENV{ID_GPHOTO}=\"\"\n"
        "LABEL=\"zuuned_end\"\n";
    const QString tmp = QDir::tempPath() + QStringLiteral("/botched-sync-zuuned.rules");
    QFile f(tmp);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        emit zuneAccessResult(false, QStringLiteral("Couldn't write a temporary file."));
        return;
    }
    f.write(rule);
    f.close();
    const QString script = QStringLiteral(
        "install -m 644 '%1' /etc/udev/rules.d/68-zuuned.rules && "
        "install -m 644 '%1' /etc/udev/rules.d/72-zuuned.rules && "
        "udevadm control --reload-rules && "
        "udevadm trigger --subsystem-match=usb --attr-match=idVendor=045e").arg(tmp);
    auto *p = new QProcess(this);
    connect(p, &QProcess::finished, this, [this, p, tmp](int code, QProcess::ExitStatus st) {
        p->deleteLater();
        QFile::remove(tmp);
        const bool ok = st == QProcess::NormalExit && code == 0 && zuneAccessReady();
        emit zuneAccessResult(ok, ok ? QStringLiteral("Done. Unplug the Zune and plug it back in.")
                                     : code == 126 || code == 127
                                         ? QStringLiteral("The password prompt was closed, so nothing changed.")
                                         : QStringLiteral("That didn't work (%1). You can run setup.sh instead.")
                                               .arg(QString::fromLocal8Bit(p->readAllStandardError()).trimmed()));
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart) {
            emit zuneAccessResult(false, QStringLiteral("pkexec isn't available here. Run setup.sh instead, "
                                                        "or install libzune's USB rule by hand."));
            p->deleteLater();
        }
    });
    p->start(QStringLiteral("pkexec"), {QStringLiteral("sh"), QStringLiteral("-c"), script});
#else
    emit zuneAccessResult(true, QString());
#endif
}

bool Library::setupDone() const
{
    QSettings s;
    if (s.contains(QStringLiteral("setup/done")))
        return s.value(QStringLiteral("setup/done")).toBool();
    return s.contains(QStringLiteral("folders/music")) || s.contains(QStringLiteral("ui/dark"));
}

void Library::markSetupDone(bool done)
{
    QSettings().setValue(QStringLiteral("setup/done"), done);
}

bool Library::zuneSeen(const QString &zuneName) const
{
    return QSettings().value(zuneSeenKey(zuneName), false).toBool();
}

void Library::markZuneSeen(const QString &zuneName)
{
    QSettings().setValue(zuneSeenKey(zuneName), true);
}

QVariantList Library::zuneRemovalsOn(const QVariantList &deviceSongs) const
{
    if (m_zuneRemovals.isEmpty())
        return {};
    auto key = [](const QString &title, const QString &artist) {
        return songIdentity(title, artist);
    };
    // Added back since (same title and artist in the collection again): leave it on the Zune.
    QSet<QString> have;
    for (const Track &t : m_tracks) {
        have.insert(key(t.title, t.artist));
        if (!t.albumArtist.isEmpty())
            have.insert(key(t.title, t.albumArtist));
    }
    QVariantList out;
    for (const QVariant &v : deviceSongs) {
        const QVariantMap s = v.toMap();
        const QString k = key(s.value(QStringLiteral("title")).toString(), s.value(QStringLiteral("artist")).toString());
        if (m_zuneRemovals.contains(k) && !have.contains(k))
            out.append(s);
    }
    return out;
}

void Library::settleZuneRemovals(const QVariantList &deviceSongs)
{
    // Keep only deletes that are still on the Zune (a removal that failed gets tried again next time).
    QSet<QString> still;
    const QVariantList left = zuneRemovalsOn(deviceSongs);
    for (const QVariant &v : left) {
        const QVariantMap s = v.toMap();
        still.insert(songIdentity(s.value(QStringLiteral("title")).toString(), s.value(QStringLiteral("artist")).toString()));
    }
    if (still != m_zuneRemovals) {
        m_zuneRemovals = still;
        saveZuneRemovals();
    }
}

void Library::loadZuneRemovals()
{
    QFile d(QFileInfo(zuneRemovalsFile()).absolutePath() + QStringLiteral("/deleted-songs.json"));
    if (d.open(QIODevice::ReadOnly))
        for (const QJsonValue &v : QJsonDocument::fromJson(d.readAll()).array())
            m_deleted.insert(v.toString());
    QFile f(zuneRemovalsFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    for (const QJsonValue &v : QJsonDocument::fromJson(f.readAll()).array())
        m_zuneRemovals.insert(v.toString());
}

void Library::saveDeleted() const
{
    QDir().mkpath(QFileInfo(zuneRemovalsFile()).absolutePath());
    QJsonArray a;
    for (const QString &k : m_deleted)
        a.append(k);
    QSaveFile f(QFileInfo(zuneRemovalsFile()).absolutePath() + QStringLiteral("/deleted-songs.json"));
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(a).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

bool Library::hasSong(const QString &title, const QString &artist) const
{
    if (m_identitiesRev != m_revision) {
        m_identities.clear();
        m_identities.reserve(int(m_tracks.size()) * 2);
        for (const Track &t : m_tracks) {
            m_identities.insert(songIdentity(t.title, t.artist));
            if (!t.albumArtist.isEmpty())
                m_identities.insert(songIdentity(t.title, t.albumArtist));
        }
        m_identitiesRev = m_revision;
    }
    return m_identities.contains(songIdentity(title, artist));
}

QVariantList Library::notOnZune(const QVariantList &songs, const QVariantList &zuneSongs) const
{
    QSet<QString> ids, titleLen;
    QHash<QString, QVector<QString>> byAudio;   // album | length -> names on the Zune
    for (const QVariant &v : zuneSongs) {
        const QVariantMap z = v.toMap();
        const QString title = z.value(QStringLiteral("title")).toString();
        const QString name = normName(strippedTitle(title));
        const QString len = z.value(QStringLiteral("length")).toString();
        ids.insert(songIdentity(title, z.value(QStringLiteral("artist")).toString()));
        if (!len.isEmpty()) {
            titleLen.insert(name + QChar(0x1F) + len);   // songs left with "Unknown Artist"
            byAudio[normName(z.value(QStringLiteral("album")).toString()) + QChar(0x1F) + len]
                .append(junkTitle(title) ? QString() : name);
        }
    }
    QVariantList out;
    for (const QVariant &v : songs) {
        const QVariantMap s = v.toMap();
        const QString title = s.value(QStringLiteral("title")).toString();
        if (ids.contains(songIdentity(title, s.value(QStringLiteral("artist")).toString()))
            || ids.contains(songIdentity(title, s.value(QStringLiteral("albumArtist")).toString())))
            continue;
        const QString name = normName(strippedTitle(title));
        const QString len = s.value(QStringLiteral("length")).toString();
        if (!len.isEmpty()) {
            if (titleLen.contains(name + QChar(0x1F) + len))
                continue;
            bool there = false;
            for (const QString &z : byAudio.value(normName(s.value(QStringLiteral("album")).toString()) + QChar(0x1F) + len))
                if (z.isEmpty() || z == name || (!name.isEmpty() && (z.startsWith(name) || name.startsWith(z)))) {
                    there = true;   // the same song with a mangled or cut-off title
                    break;
                }
            if (there)
                continue;
        }
        out.append(v);
    }
    return out;
}

// ---- genre cleanup ----

namespace {
// "Hip-Hop", "Hip Hop", "hip hop", "HipHop" -> "hiphop"; "R&B", "RnB", "Rhythm and Blues" -> "rnb"
QString genreKey(const QString &g)
{
    QString s = g.normalized(QString::NormalizationForm_KD).toLower();
    s.replace(QLatin1Char('&'), QStringLiteral(" and "));
    s.replace(QRegularExpression(QStringLiteral("\\bn\\b")), QStringLiteral(" and "));   // "rock n roll"
    QString k;
    for (const QChar c : std::as_const(s))
        if (c.isLetterOrNumber())
            k += c;
    static const QHash<QString, QString> same = {
        {QStringLiteral("randb"), QStringLiteral("rnb")},
        {QStringLiteral("rhythmandblues"), QStringLiteral("rnb")},
        {QStringLiteral("rb"), QStringLiteral("rnb")},
        {QStringLiteral("rockandroll"), QStringLiteral("rocknroll")},
        {QStringLiteral("rocknroll"), QStringLiteral("rocknroll")},
        {QStringLiteral("hiphoprap"), QStringLiteral("hiphop")},
        {QStringLiteral("raphiphop"), QStringLiteral("hiphop")},
        {QStringLiteral("altrock"), QStringLiteral("alternativerock")},
        {QStringLiteral("alternrock"), QStringLiteral("alternativerock")},
        {QStringLiteral("alternative"), QStringLiteral("alternative")},
        {QStringLiteral("electronica"), QStringLiteral("electronica")},
        {QStringLiteral("soundtracks"), QStringLiteral("soundtrack")},
        {QStringLiteral("ost"), QStringLiteral("soundtrack")},
    };
    return same.value(k, k);
}
}

QVariantList Library::genreGroups() const
{
    QHash<QString, QHash<QString, int>> byKey;   // key -> spelling -> songs
    for (const Track &t : m_tracks) {
        const QString g = t.genre.trimmed();
        if (g.isEmpty())
            continue;
        byKey[genreKey(g)][g] += 1;
    }
    QVariantList out;
    for (auto it = byKey.constBegin(); it != byKey.constEnd(); ++it) {
        if (it.key().isEmpty() || it.value().size() < 2)
            continue;
        QList<QPair<QString, int>> v;
        int total = 0;
        for (auto s = it.value().constBegin(); s != it.value().constEnd(); ++s) {
            v.append({s.key(), s.value()});
            total += s.value();
        }
        std::sort(v.begin(), v.end(), [](const auto &a, const auto &b) {
            return a.second != b.second ? a.second > b.second : a.first < b.first;
        });
        QVariantList variants;
        for (const auto &p : v) {
            QVariantMap m;
            m.insert(QStringLiteral("name"), p.first);
            m.insert(QStringLiteral("songs"), p.second);
            variants.append(m);
        }
        QVariantMap g;
        g.insert(QStringLiteral("name"), v.first().first);
        g.insert(QStringLiteral("songs"), total);
        g.insert(QStringLiteral("variants"), variants);
        out.append(g);
    }
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return a.toMap().value(QStringLiteral("songs")).toInt() > b.toMap().value(QStringLiteral("songs")).toInt();
    });
    return out;
}

QString Library::renameGenres(const QStringList &from, const QString &to)
{
    const QString name = to.trimmed();
    if (name.isEmpty())
        return QStringLiteral("the new genre name is empty");
    QSet<QString> names;
    for (const QString &f : from)
        names.insert(f.trimmed());
    QVariantList fixes;
    for (const Track &t : std::as_const(m_tracks))
        if (names.contains(t.genre.trimmed()) && t.genre != name)
            fixes.append(QVariantMap{{QStringLiteral("path"), t.path},
                                     {QStringLiteral("changes"), QVariantMap{{QStringLiteral("genre"), name}}}});
    return applyTagFixes(fixes);
}

// ---- tag fixer ----

namespace {
QVariantMap trackForTags(const Track &t)
{
    QVariantMap m;
    m.insert(QStringLiteral("path"), t.path);
    m.insert(QStringLiteral("title"), t.title);
    m.insert(QStringLiteral("artist"), t.artist);
    m.insert(QStringLiteral("albumArtist"), t.albumArtist);
    m.insert(QStringLiteral("album"), t.album);
    m.insert(QStringLiteral("trackNo"), t.trackNo);
    m.insert(QStringLiteral("disc"), t.disc);
    m.insert(QStringLiteral("year"), t.year);
    m.insert(QStringLiteral("durationMs"), t.durationMs);
    return m;
}
}

QVariantList Library::messyAlbums() const
{
    QHash<QString, QVariantMap> by;
    QHash<QString, bool> messy;
    QStringList order;
    for (const Track &t : m_tracks) {
        if (t.album.trimmed().isEmpty() || t.album.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) == 0)
            continue;   // nothing to look the album up by
        const QString artist = displayArtist(t);
        const QString key = artist.toLower() + QChar(0x1F) + t.album.toLower();
        if (!by.contains(key)) {
            order << key;
            by.insert(key, QVariantMap{{QStringLiteral("artist"), artist}, {QStringLiteral("album"), t.album},
                                       {QStringLiteral("tracks"), QVariantList()}});
        }
        QVariantMap &a = by[key];
        QVariantList tracks = a.value(QStringLiteral("tracks")).toList();
        tracks.append(trackForTags(t));
        a.insert(QStringLiteral("tracks"), tracks);
        if (t.year <= 0 || t.trackNo <= 0 || t.albumArtist.trimmed().isEmpty() || junkTitle(t.title)
            || t.artist.compare(QLatin1String("Unknown Artist"), Qt::CaseInsensitive) == 0)
            messy[key] = true;
    }
    QVariantList out;
    for (const QString &k : std::as_const(order))
        if (messy.value(k))
            out.append(by.value(k));
    return out;
}

QVariantMap Library::albumForTags(const QString &artist, const QString &album) const
{
    QVariantList tracks;
    const QString a = artist.toLower(), b = album.toLower();
    for (const Track &t : m_tracks)
        if (t.album.toLower() == b && (a.isEmpty() || displayArtist(t).toLower() == a))
            tracks.append(trackForTags(t));
    if (tracks.isEmpty())
        return {};
    return QVariantMap{{QStringLiteral("artist"), artist}, {QStringLiteral("album"), album},
                       {QStringLiteral("tracks"), tracks}};
}

QString Library::applyTagFixes(const QVariantList &fixes)
{
    QStringList failed;
    int done = 0;
    for (const QVariant &v : fixes) {
        const QVariantMap f = v.toMap();
        const QString path = f.value(QStringLiteral("path")).toString();
        const QVariantMap changes = f.value(QStringLiteral("changes")).toMap();
        if (path.isEmpty() || changes.isEmpty())
            continue;
        if (!writeTags(path, changes)) {
            failed << QFileInfo(path).fileName();
            continue;
        }
        ++done;
        const int idx = m_indexByPath.value(path, -1);
        if (idx < 0)
            continue;
        Track &t = m_tracks[idx];
        const QFileInfo fi(path);
        Track fresh;
        fresh.path = path;
        fresh.size = fi.size();
        fresh.mtime = fi.lastModified().toSecsSinceEpoch();
        probeFile(path, fresh);
        if (fresh.title.isEmpty())
            fresh.title = titleFromFileName(fi.completeBaseName());
        if (fresh.artist.isEmpty())
            fresh.artist = QStringLiteral("Unknown Artist");
        if (fresh.album.isEmpty())
            fresh.album = QStringLiteral("Unknown Album");
        fresh.art = t.art;
        t = fresh;
    }
    if (done > 0) {
        saveCache();
        ++m_revision;
        emit changed();
    }
    if (failed.isEmpty())
        return QString();
    return QStringLiteral("couldn't save changes to: ") + failed.join(QStringLiteral(", "));
}

QVariantList Library::albumRepairs(const QVariantList &deviceSongs) const
{
    // Songs the Zune has in no album often say "Unknown Artist" too, so besides
    // title + artist they're matched by title + length.
    QHash<QString, QVector<const Track *>> byIdentity, byTitle;
    byIdentity.reserve(int(m_tracks.size()));
    byTitle.reserve(int(m_tracks.size()));
    for (const Track &t : m_tracks) {
        if (t.album.trimmed().isEmpty())
            continue;
        byIdentity[songIdentity(t.title, t.artist)].append(&t);
        if (!t.albumArtist.isEmpty() && t.albumArtist.compare(t.artist, Qt::CaseInsensitive) != 0)
            byIdentity[songIdentity(t.title, t.albumArtist)].append(&t);
        byTitle[normName(strippedTitle(t.title))].append(&t);
    }
    QVariantList out;
    for (const QVariant &v : deviceSongs) {
        const QVariantMap s = v.toMap();
        const uint id = s.value(QStringLiteral("id")).toUInt();
        if (!id)
            continue;
        const QString title = s.value(QStringLiteral("title")).toString();
        const QString zAlbum = s.value(QStringLiteral("album")).toString();
        const int zTrack = s.value(QStringLiteral("trackNo")).toInt();
        double zMs = s.value(QStringLiteral("durationMs")).toDouble();
        if (zMs <= 0) {   // device.songs has "m:ss"
            const QStringList p = s.value(QStringLiteral("length")).toString().split(QLatin1Char(':'));
            if (p.size() == 2)
                zMs = (p[0].toInt() * 60 + p[1].toInt()) * 1000.0;
        }
        QVector<const Track *> candidates = byIdentity.value(songIdentity(title, s.value(QStringLiteral("artist")).toString()));
        const bool byName = candidates.isEmpty();
        if (byName)
            candidates = byTitle.value(normName(strippedTitle(title)));
        const Track *best = nullptr;
        double bestScore = -1;
        for (const Track *t : std::as_const(candidates)) {
            const double gap = zMs > 0 && t->durationMs > 0 ? std::abs(zMs - t->durationMs) : -1;
            if (byName && (gap < 0 || gap > 3000))
                continue;   // by title alone the length has to match too
            double score = (t->album.compare(zAlbum, Qt::CaseInsensitive) == 0 ? 4 : 0)
                         + (zTrack && t->trackNo == zTrack ? 2 : 0)
                         + (gap >= 0 ? 1.0 - qMin(gap, 3000.0) / 3000.0 : 0);
            if (score > bestScore) {
                best = t;
                bestScore = score;
            }
        }
        if (!best)
            continue;
        QVariantMap r;
        r.insert(QStringLiteral("id"), id);
        r.insert(QStringLiteral("artist"), best->artist);
        r.insert(QStringLiteral("album"), best->album);
        r.insert(QStringLiteral("albumArtist"), best->albumArtist.isEmpty() ? best->artist : best->albumArtist);
        r.insert(QStringLiteral("genre"), best->genre);
        r.insert(QStringLiteral("trackNo"), best->trackNo);
        r.insert(QStringLiteral("art"), best->art);
        out.append(r);
    }
    return out;
}

bool Library::wasDeleted(const QString &title, const QString &artist) const
{
    return !m_deleted.isEmpty() && m_deleted.contains(songIdentity(title, artist));
}

void Library::forgetDeleted(const QString &title, const QString &artist)
{
    if (m_deleted.remove(songIdentity(title, artist)))
        saveDeleted();
}

void Library::saveZuneRemovals() const
{
    QDir().mkpath(QFileInfo(zuneRemovalsFile()).absolutePath());
    QJsonArray a;
    for (const QString &k : m_zuneRemovals)
        a.append(k);
    QSaveFile f(zuneRemovalsFile());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(a).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

double Library::freeSpace(const QString &folder) const
{
    QString dir = folder;
    while (!dir.isEmpty() && !QFileInfo(dir).isDir())   // folder may not exist yet
        dir = QFileInfo(dir).absolutePath() == dir ? QString() : QFileInfo(dir).absolutePath();
    if (dir.isEmpty())
        dir = QDir::homePath();
    return double(QStorageInfo(dir).bytesAvailable());
}

// ---- album art ----

QVariantList Library::albumsMissingArt() const
{
    QVariantList out;
    for (const AlbumAgg &a : aggregateAlbums(m_tracks, QString())) {
        if (a.art.isEmpty() && a.title.compare(QLatin1String("Unknown Album"), Qt::CaseInsensitive) != 0)
            out.append(albumMap(a));
    }
    return out;
}

QString Library::artCacheBase(const QString &artist, const QString &album) const
{
    // Must match embeddedArt(): same folder, same key, same hash.
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/art");
    QDir().mkpath(dir);
    const QString key = artist.toLower() + QChar(0x1F) + album.toLower();
    return dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex());
}

void Library::setAlbumArt(const QString &artist, const QString &album, const QString &file, bool notify)
{
    const QString url = urlFor(file);
    const QString a = artist.toLower();
    const QString b = album.toLower();
    for (Track &t : m_tracks)
        if (displayArtist(t).toLower() == a && t.album.toLower() == b)
            t.art = url;
    if (notify)
        commitArtChanges();
}

void Library::commitArtChanges()
{
    saveCache();
    ++m_revision;
    emit changed();
}

void Library::embedAlbumArt(const QString &artist, const QString &album, const QByteArray &jpeg)
{
    QStringList paths;
    const QString a = artist.toLower();
    const QString b = album.toLower();
    for (const Track &t : std::as_const(m_tracks))
        if (displayArtist(t).toLower() == a && t.album.toLower() == b)
            paths << t.path;
    if (paths.isEmpty() || jpeg.isEmpty())
        return;

    // Rewriting tags can take a moment per file, so it runs off the UI
    // thread, one album at a time (the pool has a single thread).
    (void)QtConcurrent::run(&m_embedPool, [this, paths, jpeg, album] {
        int written = 0, failed = 0;
        QVector<QPair<QString, QPair<qint64, qint64>>> changed;
        for (const QString &p : paths) {
            if (embedPicture(p, jpeg)) {
                ++written;
                const QFileInfo fi(p);
                changed.push_back({p, {fi.size(), fi.lastModified().toSecsSinceEpoch()}});
            } else {
                ++failed;
            }
        }
        QMetaObject::invokeMethod(this, [this, changed, written, failed, album] {
            // Keep the cache in step so the next scan doesn't re-read these files.
            for (const auto &c : changed) {
                const int idx = m_indexByPath.value(c.first, -1);
                if (idx >= 0) {
                    m_tracks[idx].size = c.second.first;
                    m_tracks[idx].mtime = c.second.second;
                }
            }
            saveCache();
            emit artEmbedded(album, written, failed);
        }, Qt::QueuedConnection);
    });
}

// ---- for Smart DJ ----

QVector<QPair<QString, qint64>> Library::trackStamps() const
{
    QVector<QPair<QString, qint64>> out;
    out.reserve(m_tracks.size());
    for (const Track &t : m_tracks)
        out.push_back({t.path, t.mtime});
    return out;
}

bool Library::trackInfo(const QString &path, QString &title, QString &artist, QString &genre) const
{
    const int idx = m_indexByPath.value(path, -1);
    if (idx < 0)
        return false;
    const Track &t = m_tracks.at(idx);
    title = t.title;
    artist = displayArtist(t);
    genre = t.genre;
    return true;
}

QVariantList Library::songsForPaths(const QStringList &paths) const
{
    QVariantList out;
    for (const QString &p : paths) {
        const int idx = m_indexByPath.value(p, -1);
        if (idx >= 0)
            out.append(trackMap(m_tracks.at(idx)));
    }
    return out;
}


// ---- videos by category ----

namespace {
QVariantMap videoMap(const MediaItem &m, const QString &art)
{
    QVariantMap v;
    v.insert(QStringLiteral("title"), m.title);
    v.insert(QStringLiteral("artist"), m.kind == QLatin1String("tv")
             ? (m.episode > 0 ? QStringLiteral("episode %1").arg(m.episode) : QString())
             : mmss(m.durationMs));
    v.insert(QStringLiteral("album"), QString());
    v.insert(QStringLiteral("length"), mmss(m.durationMs));
    v.insert(QStringLiteral("path"), m.path);
    v.insert(QStringLiteral("url"), urlFor(m.path));
    v.insert(QStringLiteral("art"), art);
    v.insert(QStringLiteral("kind"), m.kind);
    v.insert(QStringLiteral("show"), m.show);
    v.insert(QStringLiteral("season"), m.season);
    v.insert(QStringLiteral("episode"), m.episode);
    return v;
}
} // namespace

QString Library::posterPath(const QString &kind, const QString &name) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/posters");
    QDir().mkpath(dir);
    const QString key = kind + QLatin1Char(':') + name.toLower();
    return dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(key.toUtf8(), QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".jpg");
}

QString Library::posterFor(const QString &kind, const QString &name) const
{
    const QString p = posterPath(kind, name);
    if (QFileInfo::exists(p))
        return urlFor(p);
    // A cover saved before the show/movie got its official name.
    const QString old = m_posterAlias.value(kind + QLatin1Char(':') + name.toLower());
    if (!old.isEmpty()) {
        const QString o = posterPath(kind, old);
        if (QFileInfo::exists(o))
            return urlFor(o);
    }
    return QString();
}

// ---- official names (TheTVDB / TMDB) ----

QString Library::videoNamesPath() const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/video-names.json");
}

void Library::loadVideoNames()
{
    QFile f(videoNamesPath());
    if (f.open(QIODevice::ReadOnly))
        m_videoNames = QJsonDocument::fromJson(f.readAll()).object();
}

void Library::applyVideoNames()
{
    m_posterAlias.clear();
    for (MediaItem &m : m_videos) {
        if (m.kind == QLatin1String("tv")) {
            m.show = m.showKey;
            m.title = m.fileTitle;
            const QJsonObject o = m_videoNames.value(QStringLiteral("tv:") + m.showKey.toLower()).toObject();
            const QString name = o.value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) {
                m.show = name;
                if (name.compare(m.showKey, Qt::CaseInsensitive) != 0)
                    m_posterAlias.insert(QStringLiteral("tv:") + name.toLower(), m.showKey);
            }
            if (m.episode > 0) {
                const QString t = o.value(QStringLiteral("eps")).toObject()
                                      .value(QStringLiteral("%1:%2").arg(m.season).arg(m.episode)).toString();
                if (!t.isEmpty())
                    m.title = t;
            }
        } else if (m.kind == QLatin1String("movie")) {
            m.title = m.fileTitle;
            const QString name = m_videoNames.value(QStringLiteral("movie:") + m.fileTitle.toLower())
                                     .toObject().value(QStringLiteral("name")).toString();
            if (!name.isEmpty()) {
                m.title = name;
                if (name.compare(m.fileTitle, Qt::CaseInsensitive) != 0)
                    m_posterAlias.insert(QStringLiteral("movie:") + name.toLower(), m.fileTitle);
            }
        }
    }
}

QStringList Library::showsNeedingNames() const
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QStringList out;
    QSet<QString> seen;
    for (const MediaItem &m : m_videos) {
        if (m.kind != QLatin1String("tv") || m.showKey.isEmpty() || seen.contains(m.showKey.toLower()))
            continue;
        const QJsonObject o = m_videoNames.value(QStringLiteral("tv:") + m.showKey.toLower()).toObject();
        const qint64 age = now - o.value(QStringLiteral("at")).toInteger();
        bool need = o.isEmpty();
        if (!need && o.value(QStringLiteral("name")).toString().isEmpty())
            need = age > 7 * 86400;                       // no match last time: try weekly
        if (!need && age > 86400) {                       // new episodes since the last lookup?
            const QJsonObject eps = o.value(QStringLiteral("eps")).toObject();
            for (const MediaItem &e : m_videos)
                if (e.showKey == m.showKey && e.episode > 0
                    && !eps.contains(QStringLiteral("%1:%2").arg(e.season).arg(e.episode))) {
                    need = true;
                    break;
                }
        }
        seen.insert(m.showKey.toLower());
        if (need)
            out << m.showKey;
    }
    return out;
}

QStringList Library::moviesNeedingNames() const
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QStringList out;
    for (const MediaItem &m : m_videos) {
        if (m.kind != QLatin1String("movie"))
            continue;
        const QJsonObject o = m_videoNames.value(QStringLiteral("movie:") + m.fileTitle.toLower()).toObject();
        if (o.isEmpty() || (o.value(QStringLiteral("name")).toString().isEmpty()
                            && now - o.value(QStringLiteral("at")).toInteger() > 7 * 86400))
            out << m.fileTitle;
    }
    return out;
}

QList<int> Library::seasonsOfShowKey(const QString &key) const
{
    QSet<int> s;
    for (const MediaItem &m : m_videos)
        if (m.kind == QLatin1String("tv") && m.showKey.compare(key, Qt::CaseInsensitive) == 0 && m.season > 0)
            s.insert(m.season);
    QList<int> out(s.begin(), s.end());
    std::sort(out.begin(), out.end());
    return out;
}

void Library::setVideoNames(const QString &kind, const QString &key, const QString &name,
                            const QJsonObject &episodes)
{
    QJsonObject o;
    o.insert(QStringLiteral("name"), name);
    o.insert(QStringLiteral("eps"), episodes);
    o.insert(QStringLiteral("at"), QDateTime::currentSecsSinceEpoch());
    m_videoNames.insert(kind + QLatin1Char(':') + key.toLower(), o);
    QSaveFile f(videoNamesPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(m_videoNames).toJson(QJsonDocument::Compact));
        f.commit();
    }
    applyVideoNames();
    ++m_revision;
    emit changed();
}

bool Library::setPosterFromFile(const QString &kind, const QString &name, const QUrl &file)
{
    QImage img(file.isLocalFile() ? file.toLocalFile() : file.toString());
    if (img.isNull())
        return false;
    if (img.width() > 1000 || img.height() > 1000)
        img = img.scaled(1000, 1000, Qt::KeepAspectRatio, Qt::SmoothTransformation);
    const bool ok = img.convertToFormat(QImage::Format_RGB32).save(posterPath(kind, name), "JPG", 90);
    if (ok)
        posterSaved();
    return ok;
}

void Library::posterSaved()
{
    ++m_revision;
    emit changed();
}

QVariantList Library::videosOfKind(const QString &kind) const
{
    QVector<const MediaItem *> rows;
    for (const MediaItem &m : m_videos)
        if (m.kind == kind)
            rows.push_back(&m);
    std::sort(rows.begin(), rows.end(), [](const MediaItem *a, const MediaItem *b) {
        return keyLess(sortKey(a->title), sortKey(b->title));
    });
    QVariantList out;
    for (const MediaItem *m : rows) {
        const QString poster = kind == QLatin1String("movie") ? posterFor(QStringLiteral("movie"), m->title) : QString();
        out.append(videoMap(*m, poster.isEmpty() ? m->thumb : poster));
    }
    return out;
}

QStringList Library::videoShows() const
{
    QHash<QString, QString> seen;
    for (const MediaItem &m : m_videos)
        if (m.kind == QLatin1String("tv") && !seen.contains(m.show.toLower()))
            seen.insert(m.show.toLower(), m.show);
    QStringList out = seen.values();
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) {
        return keyLess(sortKey(a), sortKey(b));
    });
    return out;
}

QVariantList Library::videoSeasons(const QString &show) const
{
    QSet<int> seasons;
    for (const MediaItem &m : m_videos)
        if (m.kind == QLatin1String("tv") && m.show.compare(show, Qt::CaseInsensitive) == 0)
            seasons.insert(m.season);
    QList<int> sorted(seasons.begin(), seasons.end());
    std::sort(sorted.begin(), sorted.end());
    QVariantList out;
    for (int s : sorted) {
        QVariantMap v;
        v.insert(QStringLiteral("season"), s);
        v.insert(QStringLiteral("label"), s > 0 ? QStringLiteral("season %1").arg(s) : QStringLiteral("specials / other"));
        out.append(v);
    }
    return out;
}

QVariantList Library::videoEpisodes(const QString &show, int season) const
{
    QVector<const MediaItem *> rows;
    for (const MediaItem &m : m_videos)
        if (m.kind == QLatin1String("tv") && m.show.compare(show, Qt::CaseInsensitive) == 0
            && (season < 0 || m.season == season))
            rows.push_back(&m);
    std::sort(rows.begin(), rows.end(), [](const MediaItem *a, const MediaItem *b) {
        if (a->season != b->season) return a->season < b->season;
        if (a->episode != b->episode) return a->episode < b->episode;
        return keyLess(a->path.toLower(), b->path.toLower());
    });
    const QString poster = posterFor(QStringLiteral("tv"), show);
    QVariantList out;
    for (const MediaItem *m : rows)
        out.append(videoMap(*m, m->thumb.isEmpty() ? poster : m->thumb));
    return out;
}

QStringList Library::showsWithoutPoster() const
{
    QStringList out;
    for (const QString &s : videoShows())
        if (posterFor(QStringLiteral("tv"), s).isEmpty())
            out << s;
    return out;
}

QStringList Library::moviesWithoutPoster() const
{
    QStringList out;
    for (const MediaItem &m : m_videos)
        if (m.kind == QLatin1String("movie") && posterFor(QStringLiteral("movie"), m.title).isEmpty())
            out << m.title;
    return out;
}

void Library::setTmdbKey(const QString &k)
{
    if (k.trimmed() == m_tmdbKey) return;
    m_tmdbKey = k.trimmed();
    QSettings().setValue(QStringLiteral("keys/tmdb"), m_tmdbKey);
    emit keysChanged();
}

void Library::setTvdbKey(const QString &k)
{
    if (k.trimmed() == m_tvdbKey) return;
    m_tvdbKey = k.trimmed();
    QSettings().setValue(QStringLiteral("keys/tvdb"), m_tvdbKey);
    emit keysChanged();
}

// ---------------------------------------------------------------------------
// Audiobooks: books from the scanned parts, with series from Audible's catalog
// (or the Author/Series/Book folders) and covers from Audible / Open Library.

namespace {
QString bookInfoPath()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/book-info.json");
}
} // namespace

void Library::loadBookInfo()
{
    QFile f(bookInfoPath());
    if (f.open(QIODevice::ReadOnly))
        m_bookInfo = QJsonDocument::fromJson(f.readAll()).object();
}

QString Library::bookCoverPath(const QString &infoKey) const
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/book-covers");
    QDir().mkpath(dir);
    return dir + QLatin1Char('/')
        + QString::fromLatin1(QCryptographicHash::hash(infoKey.toUtf8(), QCryptographicHash::Sha1).toHex())
        + QStringLiteral(".jpg");
}

void Library::setBookInfo(const QString &infoKey, const QVariantMap &info)
{
    QJsonObject o = QJsonObject::fromVariantMap(info);
    o.insert(QStringLiteral("at"), QDateTime::currentSecsSinceEpoch());
    // a cover you picked stays picked when the book is looked up again
    if (m_bookInfo.value(infoKey).toObject().value(QStringLiteral("chosen")).toBool() && !o.contains(QStringLiteral("chosen")))
        o.insert(QStringLiteral("chosen"), true);
    m_bookInfo.insert(infoKey, o);
    QSaveFile f(bookInfoPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(m_bookInfo).toJson(QJsonDocument::Compact));
        f.commit();
    }
    ++m_revision;
    emit changed();
}

void Library::useChosenBookCover(const QString &infoKey)
{
    QVariantMap info = m_bookInfo.value(infoKey).toObject().toVariantMap();
    info.insert(QStringLiteral("chosen"), true);
    if (info.value(QStringLiteral("source")).toString().isEmpty())
        info.insert(QStringLiteral("source"), QStringLiteral("you"));
    setBookInfo(infoKey, info);
}

QVariantMap Library::bookMap(const MediaItem &first, int parts, qint64 ms) const
{
    const QString infoKey = bookInfoKey(first.bookAuthor, first.bookTitle);
    const QJsonObject info = m_bookInfo.value(infoKey).toObject();
    QString series = info.value(QStringLiteral("series")).toString();
    double index = info.value(QStringLiteral("seq")).toString().toDouble();
    if (series.isEmpty() || first.seriesTagged) {   // the files' own series tags, else Audible, else the folders
        series = first.folderSeries;
        index = first.folderSeriesIndex;
    }
    // A cover you picked wins; then the book's own (in the folder or the file); then a downloaded one.
    QString art = first.thumb;
    const bool chosen = info.value(QStringLiteral("chosen")).toBool() && QFileInfo::exists(bookCoverPath(infoKey));
    if (chosen)   // ?v= so a newly picked cover isn't the old picture from the image cache
        art = urlFor(bookCoverPath(infoKey)) + QStringLiteral("?v=") + QString::number(info.value(QStringLiteral("at")).toInteger());
    else if (art.isEmpty() && QFileInfo::exists(bookCoverPath(infoKey)))
        art = urlFor(bookCoverPath(infoKey));

    QVariantMap v;
    v.insert(QStringLiteral("key"), first.bookDir);
    v.insert(QStringLiteral("infoKey"), infoKey);
    v.insert(QStringLiteral("title"), first.bookTitle);
    v.insert(QStringLiteral("author"), first.bookAuthor);
    v.insert(QStringLiteral("art"), art);
    v.insert(QStringLiteral("series"), series);
    v.insert(QStringLiteral("seriesIndex"), index);
    const QString num = index > 0 ? QLocale::c().toString(index, 'g', 4) : QString();
    v.insert(QStringLiteral("seriesLabel"), series.isEmpty() ? QString()
             : num.isEmpty() ? series : QStringLiteral("%1, book %2").arg(series, num));
    v.insert(QStringLiteral("parts"), parts);
    v.insert(QStringLiteral("length"), ms >= 3600000 ? QStringLiteral("%1 h %2 min").arg(ms / 3600000).arg((ms / 60000) % 60)
                                                     : QStringLiteral("%1 min").arg(ms / 60000));
    // For AlbumGrid
    v.insert(QStringLiteral("artist"), first.bookAuthor);
    return v;
}

QVariantList Library::audiobooks() const
{
    QHash<QString, int> firstIdx, count;
    QHash<QString, qint64> ms;
    QStringList order;
    for (int i = 0; i < m_audiobooks.size(); ++i) {
        const MediaItem &m = m_audiobooks[i];
        if (!firstIdx.contains(m.bookDir)) {
            firstIdx.insert(m.bookDir, i);
            order << m.bookDir;
        }
        ++count[m.bookDir];
        ms[m.bookDir] += m.durationMs;
    }
    QVariantList out;
    for (const QString &k : std::as_const(order))
        out.append(bookMap(m_audiobooks[firstIdx.value(k)], count.value(k), ms.value(k)));
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return keyLess(sortKey(a.toMap().value(QStringLiteral("title")).toString()),
                       sortKey(b.toMap().value(QStringLiteral("title")).toString()));
    });
    return out;
}

QVariantList Library::bookParts(const QString &key) const
{
    QVector<const MediaItem *> rows;
    for (const MediaItem &m : m_audiobooks)
        if (m.bookDir == key)
            rows.push_back(&m);
    std::sort(rows.begin(), rows.end(), [](const MediaItem *a, const MediaItem *b) {
        return keyLess(a->path.toLower(), b->path.toLower());   // file order = part order
    });
    QVariantList out;
    for (const MediaItem *m : rows) {
        QVariantMap v;
        v.insert(QStringLiteral("title"), m->title);
        v.insert(QStringLiteral("artist"), m->bookAuthor);
        v.insert(QStringLiteral("album"), m->bookTitle);
        // for sending to the Zune
        v.insert(QStringLiteral("book"), m->bookTitle);
        v.insert(QStringLiteral("author"), m->bookAuthor);
        v.insert(QStringLiteral("partNo"), int(out.size()) + 1);
        v.insert(QStringLiteral("ms"), double(m->durationMs));
        v.insert(QStringLiteral("group"), m->bookTitle);
        v.insert(QStringLiteral("length"), mmss(m->durationMs));
        v.insert(QStringLiteral("path"), m->path);
        v.insert(QStringLiteral("url"), urlFor(m->path));
        v.insert(QStringLiteral("art"), m->thumb);
        v.insert(QStringLiteral("infoKey"), bookInfoKey(m->bookAuthor, m->bookTitle));
        v.insert(QStringLiteral("partKey"), partKeyFor(m->path));
        out.append(v);
    }
    return out;
}

QVariantList Library::audiobookSeries() const
{
    QHash<QString, QVariantMap> series;
    for (const QVariant &v : audiobooks()) {
        const QVariantMap b = v.toMap();
        const QString name = b.value(QStringLiteral("series")).toString();
        if (name.isEmpty())
            continue;
        QVariantMap &s = series[name.toLower()];
        if (s.isEmpty()) {
            s.insert(QStringLiteral("name"), name);
            s.insert(QStringLiteral("author"), b.value(QStringLiteral("author")));
            s.insert(QStringLiteral("count"), 0);
            s.insert(QStringLiteral("firstIndex"), 1e9);
        }
        s.insert(QStringLiteral("count"), s.value(QStringLiteral("count")).toInt() + 1);
        const double idx = b.value(QStringLiteral("seriesIndex")).toDouble();
        if ((idx > 0 ? idx : 1e8) < s.value(QStringLiteral("firstIndex")).toDouble()) {   // cover of book 1
            s.insert(QStringLiteral("firstIndex"), idx > 0 ? idx : 1e8);
            s.insert(QStringLiteral("art"), b.value(QStringLiteral("art")));
        }
    }
    QVariantList out;
    for (const QVariantMap &s : std::as_const(series))
        out.append(s);
    std::sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        return keyLess(sortKey(a.toMap().value(QStringLiteral("name")).toString()),
                       sortKey(b.toMap().value(QStringLiteral("name")).toString()));
    });
    return out;
}

QVariantList Library::booksInSeries(const QString &name) const
{
    QVariantList out;
    for (const QVariant &v : audiobooks())
        if (v.toMap().value(QStringLiteral("series")).toString().compare(name, Qt::CaseInsensitive) == 0)
            out.append(v);
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        double x = a.toMap().value(QStringLiteral("seriesIndex")).toDouble();
        double y = b.toMap().value(QStringLiteral("seriesIndex")).toDouble();
        if (x <= 0) x = 1e9;   // unnumbered books go last
        if (y <= 0) y = 1e9;
        return x < y;
    });
    return out;
}

QStringList Library::audiobookAuthors() const
{
    QHash<QString, QString> seen;
    for (const MediaItem &m : m_audiobooks)
        seen.insert(m.bookAuthor.toLower(), m.bookAuthor);
    QStringList out = seen.values();
    std::sort(out.begin(), out.end(), [](const QString &a, const QString &b) { return keyLess(sortKey(a), sortKey(b)); });
    return out;
}

QVariantList Library::booksByAuthor(const QString &author) const
{
    QVariantList out;
    for (const QVariant &v : audiobooks())
        if (v.toMap().value(QStringLiteral("author")).toString().compare(author, Qt::CaseInsensitive) == 0)
            out.append(v);
    // series together and in order, then the rest by title
    std::stable_sort(out.begin(), out.end(), [](const QVariant &a, const QVariant &b) {
        const QVariantMap x = a.toMap(), y = b.toMap();
        const QString sx = x.value(QStringLiteral("series")).toString().toLower();
        const QString sy = y.value(QStringLiteral("series")).toString().toLower();
        if (sx != sy) return sx.isEmpty() ? false : sy.isEmpty() ? true : sx < sy;
        return x.value(QStringLiteral("seriesIndex")).toDouble() < y.value(QStringLiteral("seriesIndex")).toDouble();
    });
    return out;
}

QVariantList Library::booksNeedingInfo(bool all) const
{
    const qint64 now = QDateTime::currentSecsSinceEpoch();
    QVariantList out;
    QSet<QString> seen;
    for (const MediaItem &m : m_audiobooks) {
        const QString key = bookInfoKey(m.bookAuthor, m.bookTitle);
        if (seen.contains(key))
            continue;
        seen.insert(key);
        const QJsonObject o = m_bookInfo.value(key).toObject();
        const bool found = !o.value(QStringLiteral("source")).toString().isEmpty();
        if (!all && !o.isEmpty() && (found || now - o.value(QStringLiteral("at")).toInteger() < 30 * 86400))
            continue;   // looked up already (no match: try again after a month)
        QVariantMap v;
        v.insert(QStringLiteral("infoKey"), key);
        v.insert(QStringLiteral("title"), m.bookTitle);
        v.insert(QStringLiteral("author"), m.bookAuthor);
        v.insert(QStringLiteral("hasCover"), !m.thumb.isEmpty() || o.value(QStringLiteral("chosen")).toBool());
        out.append(v);
    }
    return out;
}

// ---- resume points for your own videos (Jellyfin keeps its own on the server) ----

namespace {
QString resumeKey(const QString &path)
{
    return QStringLiteral("resume/") + QString::fromLatin1(
        QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(20));
}
} // namespace

double Library::resumeFor(const QString &path) const
{
    return QSettings().value(resumeKey(path), 0.0).toDouble();
}

void Library::saveResume(const QString &path, double positionMs, double durationMs)
{
    QSettings s;
    // Not worth remembering in the first 30 s; near the end it counts as finished.
    if (positionMs < 30000 || (durationMs > 0 && positionMs > durationMs * 0.92))
        s.remove(resumeKey(path));
    else
        s.setValue(resumeKey(path), positionMs);
}

// ---- cleaning up an audiobook's tags ----

QVariantMap Library::bookTags(const QString &key) const
{
    QVariantMap out;
    const QVariantList parts = bookParts(key);
    if (parts.isEmpty())
        return out;
    const QString path = parts.first().toMap().value(QStringLiteral("path")).toString();
    const QByteArray native = QFile::encodeName(path);
    TagLib::FileRef ref(native.constData());
    if (ref.isNull() || !ref.file())
        return out;
    const TagLib::PropertyMap p = ref.file()->properties();
    auto get = [&p](const char *k) {
        const auto it = p.find(TagLib::String(k));
        return it == p.end() || it->second.isEmpty() ? QString() : QString::fromStdString(it->second.front().to8Bit(true));
    };
    out.insert(QStringLiteral("title"), get("ALBUM"));
    out.insert(QStringLiteral("author"), get("ALBUMARTIST").isEmpty() ? get("ARTIST") : get("ALBUMARTIST"));
    out.insert(QStringLiteral("narrator"), get("COMPOSER"));
    out.insert(QStringLiteral("year"), get("DATE").left(4));
    out.insert(QStringLiteral("genre"), get("GENRE"));
    out.insert(QStringLiteral("series"), get("SERIES").isEmpty() ? get("MOVEMENTNAME") : get("SERIES"));
    out.insert(QStringLiteral("seriesPart"), get("SERIES").isEmpty() ? get("MOVEMENTNUMBER") : get("SERIES-PART"));
    out.insert(QStringLiteral("parts"), parts.size());
    return out;
}

QString Library::editBook(const QString &key, const QVariantMap &changes)
{
    const QVariantList parts = bookParts(key);
    if (parts.isEmpty())
        return QStringLiteral("that book isn't in the collection any more");
    QVariantMap common;
    if (changes.contains(QStringLiteral("title"))) {
        common.insert(QStringLiteral("album"), changes.value(QStringLiteral("title")));
        if (parts.size() == 1)   // a one-file book: its own title too
            common.insert(QStringLiteral("title"), changes.value(QStringLiteral("title")));
    }
    if (changes.contains(QStringLiteral("author"))) {
        common.insert(QStringLiteral("albumArtist"), changes.value(QStringLiteral("author")));
        common.insert(QStringLiteral("artist"), changes.value(QStringLiteral("author")));
    }
    if (changes.contains(QStringLiteral("narrator")))
        common.insert(QStringLiteral("composer"), changes.value(QStringLiteral("narrator")));
    if (changes.contains(QStringLiteral("year")))
        common.insert(QStringLiteral("year"), changes.value(QStringLiteral("year")));
    if (changes.contains(QStringLiteral("genre")))
        common.insert(QStringLiteral("genre"), changes.value(QStringLiteral("genre")));
    if (changes.contains(QStringLiteral("series")) || changes.contains(QStringLiteral("seriesPart"))) {
        // both are written together, in both kinds of tag, so every player sees the same thing
        const QVariantMap now = bookTags(key);
        const QString series = changes.value(QStringLiteral("series"), now.value(QStringLiteral("series"))).toString().trimmed();
        QString part = changes.value(QStringLiteral("seriesPart"), now.value(QStringLiteral("seriesPart"))).toString().trimmed();
        if (series.isEmpty())
            part.clear();
        bool whole = false;
        part.toInt(&whole);
        common.insert(QStringLiteral("series"), series);
        common.insert(QStringLiteral("seriesPart"), part);
        common.insert(QStringLiteral("movementName"), series);
        common.insert(QStringLiteral("movementNumber"), whole ? part : QString());   // whole numbers only there
    }
    const bool number = changes.value(QStringLiteral("numberParts")).toBool() && parts.size() > 1;
    if (common.isEmpty() && !number)
        return QString();
    QStringList failed;
    for (int i = 0; i < parts.size(); ++i) {
        const QString path = parts.at(i).toMap().value(QStringLiteral("path")).toString();
        QVariantMap c = common;
        if (number)
            c.insert(QStringLiteral("trackNo"), QStringLiteral("%1/%2").arg(i + 1).arg(parts.size()));
        if (!writeTags(path, c))
            failed << QFileInfo(path).fileName();
    }
    rescan();   // the book may group differently now (and shows its new name)
    if (failed.isEmpty())
        return QString();
    return QStringLiteral("couldn't save changes to: ") + failed.join(QStringLiteral(", "));
}

// ---- where you are in each book, shared with your phone ----

namespace {
QString bookPositionsPath()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/book-positions.json");
}
}

void Library::loadBookPositions() const
{
    if (m_bookPosLoaded)
        return;
    m_bookPosLoaded = true;
    QFile f(bookPositionsPath());
    if (f.open(QIODevice::ReadOnly))
        m_bookPos = QJsonDocument::fromJson(f.readAll()).object();
}

QJsonObject Library::bookPositions() const
{
    loadBookPositions();
    return m_bookPos;
}

QVariantMap Library::bookPosition(const QString &infoKey) const
{
    loadBookPositions();
    const QJsonArray a = m_bookPos.value(infoKey).toArray();
    if (a.isEmpty())
        return {};
    return {{QStringLiteral("part"), a.at(0).toInt()}, {QStringLiteral("ms"), a.at(1).toDouble()}};
}

int Library::takeZuneBookSpots(const QVariantList &onZune)
{
    QSettings settings;
    const QVariantMap seen = settings.value(QStringLiteral("books/zuneSpots")).toMap();
    QVariantMap now;
    loadBookPositions();
    // per book: the part you moved on most recently (the furthest one that changed)
    QHash<QString, QPair<int, double>> moved;
    for (const QVariant &v : onZune) {
        const QVariantMap z = v.toMap();
        if (!z.contains(QStringLiteral("spotMs")))
            continue;
        const QString book = z.value(QStringLiteral("book")).toString();
        const int part = z.value(QStringLiteral("partNo")).toInt();
        if (book.isEmpty() || part < 1)
            continue;
        const QString infoKey = bookInfoKey(z.value(QStringLiteral("author")).toString(), book);
        const QString key = infoKey + QChar(0x1F) + QString::number(part);
        const double ms = z.value(QStringLiteral("spotMs")).toDouble();
        now.insert(key, ms);
        const bool known = seen.contains(key);
        if (known && qAbs(seen.value(key).toDouble() - ms) < 2000)
            continue;
        if (!known && (ms < 5000 || m_bookPos.contains(infoKey)))
            continue;   // first look at this part: only fill in a place we don't have
        if (ms < 5000)
            continue;   // back at the start of a part: a later part says more
        if (!moved.contains(infoKey) || moved.value(infoKey).first < part)
            moved.insert(infoKey, qMakePair(part, ms));
    }
    for (auto it = moved.cbegin(); it != moved.cend(); ++it)
        saveBookPosition(it.key(), it->first, it->second);
    settings.setValue(QStringLiteral("books/zuneSpots"), now);
    return int(moved.size());
}

void Library::saveBookPosition(const QString &infoKey, int part, double ms)
{
    if (infoKey.isEmpty() || part < 1)
        return;
    loadBookPositions();
    const QJsonArray old = m_bookPos.value(infoKey).toArray();
    if (!old.isEmpty() && old.at(0).toInt() == part && qAbs(old.at(1).toDouble() - ms) < 2000)
        return;
    const qint64 at = QDateTime::currentMSecsSinceEpoch();
    m_bookPos.insert(infoKey, QJsonArray{part, ms, double(at)});
    QSaveFile f(bookPositionsPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(m_bookPos).toJson(QJsonDocument::Compact));
        f.commit();
    }
    emit bookPositionSaved(infoKey, part, ms, at);
}

void Library::setBookPositionFrom(const QString &infoKey, int part, double ms, qint64 at)
{
    if (infoKey.isEmpty() || part < 1)
        return;
    loadBookPositions();
    if (qint64(m_bookPos.value(infoKey).toArray().at(2).toDouble()) >= at)
        return;   // ours is newer
    m_bookPos.insert(infoKey, QJsonArray{part, ms, double(at)});
    QSaveFile f(bookPositionsPath());
    if (f.open(QIODevice::WriteOnly)) {
        f.write(QJsonDocument(m_bookPos).toJson(QJsonDocument::Compact));
        f.commit();
    }
}

QString Library::partKeyFor(const QString &path)
{
    return QStringLiteral("bk") + QString::fromLatin1(QCryptographicHash::hash(path.toUtf8(), QCryptographicHash::Sha1).toHex().left(18));
}

QString Library::partPath(const QString &partKey) const
{
    for (const MediaItem &m : m_audiobooks)
        if (partKeyFor(m.path) == partKey)
            return m.path;
    return QString();
}

QVariantList Library::booksForPhone() const
{
    QVariantList out;
    for (const QVariant &v : audiobooks()) {
        QVariantMap b = v.toMap();
        QVariantList parts;
        for (const QVariant &pv : bookParts(b.value(QStringLiteral("key")).toString())) {
            const QVariantMap p = pv.toMap();
            const QString path = p.value(QStringLiteral("path")).toString();
            QVariantMap o;
            o.insert(QStringLiteral("k"), p.value(QStringLiteral("partKey")));
            o.insert(QStringLiteral("title"), p.value(QStringLiteral("title")));
            o.insert(QStringLiteral("ms"), p.value(QStringLiteral("ms")));
            o.insert(QStringLiteral("size"), double(QFileInfo(path).size()));
            o.insert(QStringLiteral("ext"), QFileInfo(path).suffix().toLower());
            parts.append(o);
        }
        QVariantMap o;
        o.insert(QStringLiteral("id"), b.value(QStringLiteral("infoKey")));
        o.insert(QStringLiteral("title"), b.value(QStringLiteral("title")));
        o.insert(QStringLiteral("author"), b.value(QStringLiteral("author")));
        o.insert(QStringLiteral("series"), b.value(QStringLiteral("series")));
        o.insert(QStringLiteral("seriesIndex"), b.value(QStringLiteral("seriesIndex")));
        o.insert(QStringLiteral("parts"), parts);
        out.append(o);
    }
    return out;
}
