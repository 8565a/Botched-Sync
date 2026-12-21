// zunesync — Zune connection.
// License: GPL-3.0-or-later
#include "device.h"

#include "zune.h"
#include "zunerestore.h"
#include "zunespots.h"
#include "zunereset.h"
#include "firmwareplan.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QPair>
#include <QRegularExpression>
#include <QSharedPointer>
#include <taglib/fileref.h>
#include <taglib/tag.h>
#include <taglib/tstring.h>
#include <taglib/audioproperties.h>
#include <taglib/mp4file.h>
#include <taglib/mp4properties.h>
#include <QDir>
#include <QImage>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QUrl>
#include <QFile>
#include <QFileInfo>
#include <QHash>
#include <QElapsedTimer>
#include <QSet>
#include <QThread>
#include <QTimer>
#include <QSettings>
#include <QDataStream>
#include <QStandardPaths>
#include <QProcess>
#include <QDateTime>

#include <cstdio>
#include <cstdlib>

namespace {

const int kPollMs = 4000;

// libzune log sink: quiet unless ZUNESYNC_DEBUG is set, so the app doesn't
// print a line every time it looks for a Zune that isn't plugged in.
void logTap(ZuneChatter, const char *tag, const char *message, void *)
{
    static const bool debug = qEnvironmentVariableIsSet("ZUNESYNC_DEBUG");
    if (debug)
        std::fprintf(stderr, "[%s] %s\n", tag ? tag : "libzune", message ? message : "");
}

QString fromC(const char *c)
{
    return c ? QString::fromUtf8(c) : QString();
}

QString familyName(ZuneDeviceFamily family)
{
    switch (family) {
    case ZUNE_FAMILY_KEEL:     return QStringLiteral("Zune 30 (1st gen)");
    case ZUNE_FAMILY_SCORPIUS: return QStringLiteral("Zune 4/8/16");
    case ZUNE_FAMILY_DRACO:    return QStringLiteral("Zune 80/120");
    case ZUNE_FAMILY_PAVO:     return QStringLiteral("Zune HD");
    default:                   return QStringLiteral("Zune");
    }
}

QString mmss(uint32_t ms)
{
    if (ms == 0)
        return QString();
    const uint32_t s = ms / 1000;
    return QStringLiteral("%1:%2").arg(s / 60).arg(s % 60, 2, 10, QLatin1Char('0'));
}

QString safeName(const QString &name, const QString &fallback)
{
    QString out = name.trimmed();
    static const QString bad = QStringLiteral("/\\:*?\"<>|");
    for (QChar &c : out)
        if (bad.contains(c))
            c = QLatin1Char('_');
    while (out.startsWith(QLatin1Char('.')))
        out.remove(0, 1);
    return out.isEmpty() ? fallback : out.left(120);
}

// MTP object format -> file extension.
QString extensionFor(uint16_t format)
{
    switch (format) {
    case 0x3009: return QStringLiteral(".mp3");
    case 0xB901: return QStringLiteral(".wma");
    case 0x3008: return QStringLiteral(".wav");
    case 0xB903: return QStringLiteral(".aac");
    case 0xB982: return QStringLiteral(".m4a");
    default:     return QStringLiteral(".mp3");
    }
}

// A JPEG of a picture sized for this item on the Zune (240x240 on the Zune 30)
// and under its byte limit.
QByteArray zuneJpeg(ZuneDevice *dev, uint32_t id, const QImage &source)
{
    if (source.isNull())
        return QByteArray();
    uint32_t mw = 0, mh = 0, mb = 0;
    zune_get_brand_limits(dev, id, &mw, &mh, &mb);
    const int side = int(mw && mh ? qMin(mw, mh) : 240);
    const QImage img = source.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation)
                           .convertToFormat(QImage::Format_RGB32);
    QByteArray jpeg;
    for (int q = 90; q >= 50; q -= 10) {
        jpeg.clear();
        QBuffer buf(&jpeg);
        buf.open(QIODevice::WriteOnly);
        img.save(&buf, "JPG", q);
        if (!mb || uint32_t(jpeg.size()) <= mb)
            break;
    }
    return jpeg;
}
// A picture file here (path or file: url); web pictures are fetched before the worker runs.
QImage imageAt(const QString &where)
{
    if (where.isEmpty() || where.startsWith(QLatin1String("http")))
        return QImage();
    return QImage(where.startsWith(QLatin1String("file:")) ? QUrl(where).toLocalFile() : where);
}

// An MP3 the Zune takes, for podcasts and audiobooks: MP3s get their tags
// rewritten as ID3v2.3 (the original is used if that fails), anything else is
// converted. temp: a file to delete afterwards. Empty result = couldn't convert.
QString zuneMp3(const QString &path, QString *temp, QString *error)
{
    const bool isMp3 = QFileInfo(path).suffix().compare(QLatin1String("mp3"), Qt::CaseInsensitive) == 0;
    const QByteArray in = QFile::encodeName(path);
    char *out = isMp3 ? zune_retag(in.constData()) : zune_arm_audio(in.constData());
    if (!out) {
        if (isMp3)
            return path;
        *error = fromC(zune_get_error());
        return QString();
    }
    *temp = QFile::decodeName(out);
    free(out);
    return *temp;
}

uint32_t lengthMs(const QString &path)
{
    TagLib::FileRef f(QFile::encodeName(path).constData());
    if (f.isNull() || !f.audioProperties())
        return 0;
    return uint32_t(qMax(0, f.audioProperties()->lengthInMilliseconds()));
}

} // namespace

// Real song sizes on the Zune, by item id. The Zune 30's own database doesn't
// always hold a usable size for songs (a whole library can add up to a few KB,
// so the storage bar called it all "other"); those get measured over USB once
// and remembered here.
namespace {
QString sizeCacheFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/zune-song-sizes.bin");
}
QHash<quint32, quint64> loadSizeCache()
{
    QHash<quint32, quint64> h;
    QFile f(sizeCacheFile());
    if (f.open(QIODevice::ReadOnly)) {
        QDataStream in(&f);
        in >> h;
        if (in.status() != QDataStream::Ok)
            h.clear();
    }
    return h;
}
void saveSizeCache(const QHash<quint32, quint64> &h)
{
    QDir().mkpath(QFileInfo(sizeCacheFile()).absolutePath());
    QFile f(sizeCacheFile());
    if (f.open(QIODevice::WriteOnly)) {
        QDataStream out(&f);
        out << h;
    }
}
// A size that can't be a real song file: under 16 KB, or under 16 kbps for its length.
bool implausibleSize(quint64 size, quint32 durationMs)
{
    return size < qMax<quint64>(16 * 1024, quint64(durationMs) * 2);
}
} // namespace

// Can the Zune play this file as it is? (see sendSongs) alwaysConvert: WMA and
// AAC/M4A get converted too, except AAC when that's what you convert to.
static bool playsAsIs(const QString &path, const QString &ext, bool alwaysConvert, bool toAac)
{
    const bool mp3 = ext == QLatin1String("mp3");
    const bool m4a = ext == QLatin1String("m4a") || ext == QLatin1String("aac") || ext == QLatin1String("mp4");
    const bool wma = ext == QLatin1String("wma");
    const bool keep = mp3 || (alwaysConvert ? (m4a && toAac) : (m4a || wma));
    if (!keep)
        return false;
    TagLib::FileRef f(QFile::encodeName(path).constData());
    if (f.isNull() || !f.audioProperties())
        return mp3;   // can't tell: an MP3 still goes as it is
    const TagLib::AudioProperties *p = f.audioProperties();
    if (p->sampleRate() > 48000 || p->channels() > 2)
        return false;
    if (mp3 && p->bitrate() > 320)
        return false;
    if (m4a && p->bitrate() > 320)
        return false;   // above what the Zune plays
    if (m4a) {
        if (auto *mp4 = dynamic_cast<TagLib::MP4::File *>(f.file()))
            if (mp4->audioProperties() && mp4->audioProperties()->codec() == TagLib::MP4::Properties::ALAC)
                return false;   // Apple Lossless: the Zune can't play it
    }
    return true;
}

// A 256 kbps AAC (.m4a) the Zune plays, for the "convert to AAC" setting: ffmpeg's AAC
// encoder, 44.1 or 48 kHz stereo, tags left off (they're set when it's sent). Returns a
// temporary file (malloc'd path, like zune_arm_audio) or nullptr.
static char *zuneAac(const QString &path, QString *error)
{
    QString ffmpeg = qEnvironmentVariable("ZUNE_FFMPEG");
    if (ffmpeg.isEmpty())
        ffmpeg = QStringLiteral("ffmpeg");
    int rate = 44100;
    {
        TagLib::FileRef f(QFile::encodeName(path).constData());
        if (!f.isNull() && f.audioProperties() && f.audioProperties()->sampleRate() == 48000)
            rate = 48000;
    }
    const QString out = QDir::tempPath() + QStringLiteral("/botched-%1.m4a")
        .arg(QString::fromLatin1(QCryptographicHash::hash(path.toUtf8() + QByteArray::number(QDateTime::currentMSecsSinceEpoch()),
                                                          QCryptographicHash::Md5).toHex().left(12)));
    QProcess p;
    p.start(ffmpeg, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-y"), QStringLiteral("-i"), path,
                     QStringLiteral("-vn"), QStringLiteral("-map_metadata"), QStringLiteral("-1"),
                     QStringLiteral("-c:a"), QStringLiteral("aac"), QStringLiteral("-b:a"), QStringLiteral("256k"),
                     QStringLiteral("-ar"), QString::number(rate), QStringLiteral("-ac"), QStringLiteral("2"),
                     QStringLiteral("-movflags"), QStringLiteral("+faststart"), out});
    if (!p.waitForFinished(10 * 60 * 1000) || p.exitCode() != 0 || QFileInfo(out).size() == 0) {
        *error = QString::fromUtf8(p.readAllStandardError()).trimmed().section(QLatin1Char('\n'), -1);
        if (error->isEmpty())
            *error = p.errorString();
        QFile::remove(out);
        return nullptr;
    }
    return strdup(QFile::encodeName(out).constData());
}

// Puts sent songs into albums (adding to the Zune's own album when it has one) and
// links them to their artists, with album art. Used after each batch of songs, and
// to fix songs that ended up with no album ("Unknown Album" on the Zune).
struct SentAlbum { QString name, artist, genre, art; QVector<uint32_t> ids; };
static void linkAlbums(ZuneDevice *m_dev, const QHash<QString, SentAlbum> &albums,
                       const QHash<QString, QVector<uint32_t>> &byArtist, bool skipArt)
{
    // Artists: reuse the Zune's own artist entry when it has one.
    QHash<QString, uint32_t> artistIds;
    auto artistId = [&](const QString &name) -> uint32_t {
        if (name.trimmed().isEmpty())
            return 0;
        const QString k = name.toLower();
        if (!artistIds.contains(k))
            artistIds.insert(k, zune_forge_artist(m_dev, name.toUtf8().constData()));
        return artistIds.value(k);
    };
    for (auto it = byArtist.constBegin(); it != byArtist.constEnd(); ++it)
        if (const uint32_t aid = artistId(it.key()))
            for (uint32_t id : it.value())
                zune_link_artist(m_dev, id, aid);

    // Albums: add to the Zune's album if it already has it, otherwise make one.
    ZuneAlbumObject *existing = nullptr;
    int existingCount = 0;
    const bool haveList = zune_get_albums_checked(m_dev, &existing, &existingCount) == 0;
    for (const SentAlbum &a : albums) {
        uint32_t albumId = 0;
        for (int j = 0; haveList && j < existingCount; ++j) {
            if (fromC(existing[j].name).compare(a.name, Qt::CaseInsensitive) == 0
                && fromC(existing[j].artist).compare(a.artist, Qt::CaseInsensitive) == 0) {
                QVector<uint32_t> all(existing[j].track_ids, existing[j].track_ids + existing[j].track_count);
                for (uint32_t id : std::as_const(a.ids))
                    if (!all.contains(id))
                        all.append(id);
                if (zune_rewire_album(m_dev, existing[j].album_id, a.name.toUtf8().constData(),
                                      a.artist.toUtf8().constData(), all.data(), int(all.size())) == 0)
                    albumId = existing[j].album_id;
                break;
            }
        }
        if (!albumId) {
            QVector<uint32_t> ids = a.ids;
            albumId = zune_forge_album(m_dev, a.name.toUtf8().constData(), a.artist.toUtf8().constData(),
                                       a.genre.toUtf8().constData(), ids.data(), int(ids.size()));
        }
        if (!albumId) {
            // Making it didn't work (often: the Zune has it already, under the same name).
            // Look again, by name alone, and add the songs to that one.
            qWarning("zune: couldn't make album \"%s\" by %s: %s", qPrintable(a.name), qPrintable(a.artist),
                     zune_get_error());
            ZuneAlbumObject *again = nullptr;
            int againCount = 0;
            if (zune_get_albums_checked(m_dev, &again, &againCount) == 0) {
                for (int j = 0; j < againCount && !albumId; ++j) {
                    if (fromC(again[j].name).compare(a.name, Qt::CaseInsensitive) != 0)
                        continue;
                    QVector<uint32_t> all(again[j].track_ids, again[j].track_ids + again[j].track_count);
                    for (uint32_t id : std::as_const(a.ids))
                        if (!all.contains(id))
                            all.append(id);
                    if (zune_rewire_album(m_dev, again[j].album_id, fromC(again[j].name).toUtf8().constData(),
                                          fromC(again[j].artist).toUtf8().constData(), all.data(), int(all.size())) == 0)
                        albumId = again[j].album_id;
                }
                zune_free_albums(again, againCount);
            }
            if (!albumId) {
                qWarning("zune: %d songs of \"%s\" are left with no album; they'll be fixed next time",
                         int(a.ids.size()), qPrintable(a.name));
                continue;
            }
        }
        if (const uint32_t aid = artistId(a.artist))
            zune_link_artist(m_dev, albumId, aid);
        // Album art, sized for this Zune (240x240 on the Zune 30).
        if (skipArt)
            continue;   // stopping: albums still get put together, pictures can come next time
        const QString artPath = a.art.startsWith(QLatin1String("file:")) ? QUrl(a.art).toLocalFile() : a.art;
        QImage img(artPath);
        if (!artPath.isEmpty() && !img.isNull()) {
            uint32_t mw = 0, mh = 0, mb = 0;
            zune_get_brand_limits(m_dev, albumId, &mw, &mh, &mb);
            const int side = int(mw && mh ? qMin(mw, mh) : 240);
            img = img.scaled(side, side, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
            QByteArray jpeg;
            for (int q = 90; q >= 50; q -= 10) {
                jpeg.clear();
                QBuffer buf(&jpeg);
                buf.open(QIODevice::WriteOnly);
                img.save(&buf, "JPG", q);
                if (!mb || uint32_t(jpeg.size()) <= mb)
                    break;
            }
            zune_brand(m_dev, albumId, reinterpret_cast<const uint8_t *>(jpeg.constData()), size_t(jpeg.size()));
        }
    }
    if (existing)
        zune_free_albums(existing, existingCount);
}

// ---- worker (device thread) ----

void DeviceWorker::deleteTracks(const QVariantList &ids)
{
    QVariantList deleted;
    int failed = 0;
    if (!m_dev) {
        emit tracksDeleted(deleted, int(ids.size()));
        return;
    }
    for (int i = 0; i < ids.size(); ++i) {
        const uint32_t id = ids.at(i).toUInt();
        emit statusChanged(QStringLiteral("deleting %1 of %2 from your zune").arg(i + 1).arg(ids.size()));
        if (id != 0 && zune_purge_track(m_dev, id) == 0)
            deleted.append(ids.at(i));
        else
            ++failed;
    }
    if (!deleted.isEmpty())
        { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); } // ask the Zune to re-index after the deletes
    emit statusChanged(QStringLiteral("connected"));
    emit tracksDeleted(deleted, failed);
}

void DeviceWorker::deleteMedia(const QVariantList &ids, const QString &kind)
{
    int deleted = 0, failed = 0;
    if (!m_dev) {
        emit mediaDeleted(kind, 0, int(ids.size()));
        return;
    }
    // Podcast shows that had episodes deleted: an emptied show is removed too.
    QSet<uint32_t> touchedSeries;
    QHash<uint32_t, uint32_t> seriesOf;
    if (kind == QLatin1String("podcasts")) {
        ZunePodcastEpisode *eps = nullptr;
        int n = 0;
        if (zune_get_podcast_episodes(m_dev, &eps, &n) == 0) {
            for (int i = 0; i < n; ++i)
                seriesOf.insert(eps[i].item_id, eps[i].series_id);
            zune_free_podcast_episodes(eps, n);
        }
    }
    for (int i = 0; i < ids.size(); ++i) {
        const uint32_t id = ids.at(i).toUInt();
        emit statusChanged(QStringLiteral("deleting %1 of %2 from your zune").arg(i + 1).arg(ids.size()));
        int r = -1;
        if (id != 0) {
            if (kind == QLatin1String("videos"))
                r = zune_purge_video(m_dev, id);
            else if (kind == QLatin1String("photos"))
                r = zune_purge_photo(m_dev, id);
            else   // podcast episodes and audiobook parts are plain objects on the Zune
                r = zune_purge_track(m_dev, id);
        }
        if (r == 0) {
            ++deleted;
            if (seriesOf.contains(id))
                touchedSeries.insert(seriesOf.value(id));
        } else {
            ++failed;
        }
    }
    if (!touchedSeries.isEmpty()) {
        ZunePodcastEpisode *eps = nullptr;
        int n = 0;
        if (zune_get_podcast_episodes(m_dev, &eps, &n) == 0) {
            for (int i = 0; i < n; ++i)
                touchedSeries.remove(eps[i].series_id);   // still has episodes: keep it
            zune_free_podcast_episodes(eps, n);
            for (uint32_t s : std::as_const(touchedSeries))
                if (s != 0)
                    zune_purge_track(m_dev, s);
        }
    }
    if (deleted > 0)
        { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); }   // the Zune re-indexes
    emit mediaDeleted(kind, deleted, failed);
    emit statusChanged(QStringLiteral("reading your zune..."));
    readDevice();               // fresh lists and storage numbers
}

void DeviceWorker::sendVideo(const QString &path, const QVariantMap &item, const QByteArray &poster, bool removeAfter)
{
    const QString title = item.value(QStringLiteral("title")).toString();
    auto done = [&](bool ok, const QString &message) {
        if (removeAfter)
            QFile::remove(path);
        emit statusChanged(QStringLiteral("connected"));
        emit videoSent(title, ok, message);
    };
    if (!m_dev) {
        done(false, QStringLiteral("The Zune was unplugged."));
        return;
    }
    const bool tv = item.value(QStringLiteral("kind")).toString() == QLatin1String("tv");
    const QString show = item.value(QStringLiteral("show")).toString();
    const int season = item.value(QStringLiteral("season")).toInt();
    const int episode = item.value(QStringLiteral("episode")).toInt();
    const QString shown = tv && !show.isEmpty()
        ? QStringLiteral("%1 s%2e%3").arg(show).arg(season).arg(episode, 2, 10, QLatin1Char('0')) : title;

    // 1. Convert (the Zune 30 plays WMV only; the later Zunes take H.264).
    ZuneModel model = ZUNE_MODEL_80;
    switch (zune_get_family(m_dev)) {
    case ZUNE_FAMILY_KEEL: model = ZUNE_MODEL_30; break;
    case ZUNE_FAMILY_PAVO: model = ZUNE_MODEL_HD; break;
    default: break;
    }
    emit statusChanged(QStringLiteral("converting \"%1\" for your zune (this takes a few minutes)").arg(shown));
    const QByteArray in = QFile::encodeName(path);
    char *armed = tv && !show.isEmpty()
        ? zune_arm_episode(in.constData(), model, show.toUtf8().constData(), season, episode)
        : zune_arm_video(in.constData(), model);
    if (!armed) {
        done(false, QStringLiteral("Converting it didn't work: %1").arg(fromC(zune_get_error())));
        return;
    }
    const QString armedPath = QFile::decodeName(armed);

    // 2. Send it with its name, show/season/episode and poster.
    emit statusChanged(QStringLiteral("sending \"%1\" to your zune").arg(shown));
    const QString ext = QFileInfo(armedPath).suffix().isEmpty() ? QStringLiteral("wmv") : QFileInfo(armedPath).suffix();
    const QString objectName = safeName(shown, QStringLiteral("Video")) + QLatin1Char('.') + ext;
    const uint16_t genre = tv ? ZUNE_METAGENRE_TV_SHOW
                              : item.value(QStringLiteral("kind")).toString() == QLatin1String("movie") ? ZUNE_METAGENRE_MOVIE
                                                                                                    : ZUNE_METAGENRE_OTHER;
    const QByteArray description = item.value(QStringLiteral("overview")).toString().left(1000).toUtf8();
    uint32_t id = 0;
    const int r = zune_smuggle_video_named(m_dev, armed, objectName.toUtf8().constData(),
                                           (title.isEmpty() ? shown : title).toUtf8().constData(), genre,
                                           tv ? show.toUtf8().constData() : nullptr, tv ? season : 0, tv ? episode : 0,
                                           description.isEmpty() ? nullptr : description.constData(),
                                           poster.isEmpty() ? nullptr : reinterpret_cast<const uint8_t *>(poster.constData()),
                                           size_t(poster.size()), &id);
    const QString err = fromC(zune_get_error());
    QFile::remove(armedPath);
    free(armed);
    if (r != 0 && r != ZUNE_VIDEO_METADATA_INCOMPLETE) {
        done(false, QStringLiteral("Sending it didn't work: %1").arg(err));
        return;
    }
    { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); }
    readDevice();   // new lists and storage numbers
    done(true, r == ZUNE_VIDEO_METADATA_INCOMPLETE
                   ? QStringLiteral("Sent, but some details (name, poster) didn't stick: %1").arg(err) : QString());
}

void DeviceWorker::sendSongs(const QVariantList &songs)
{
    // settings > zune: convert only when needed / always; to a 320 kbps MP3 or a 256 kbps AAC
    const bool alwaysConvert = QSettings().value(QStringLiteral("ui/zuneConvert"), QStringLiteral("needed")).toString()
                               == QLatin1String("mp3");
    const bool toAac = QSettings().value(QStringLiteral("ui/zuneConvertTo"), QStringLiteral("mp3")).toString()
                       == QLatin1String("aac");
    int sent = 0, failed = 0;
    QString problem;
    if (!m_dev) {
        emit songsSent(0, int(songs.size()), QStringLiteral("The Zune was unplugged."));
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);

    QHash<QString, SentAlbum> albums;       // by album artist + album (this batch)
    QHash<QString, QVector<uint32_t>> byArtist;   // song artist -> its songs

    for (int i = 0; i < songs.size(); ++i) {
        if (m_cancel) {
            failed += int(songs.size()) - i;
            problem = QStringLiteral("Stopped.");
            break;
        }
        const QVariantMap s = songs.at(i).toMap();
        const QString path = s.value(QStringLiteral("path")).toString();
        const QString title = s.value(QStringLiteral("title")).toString();
        const QString artist = s.value(QStringLiteral("artist")).toString();
        QString albumArtist = s.value(QStringLiteral("albumArtist")).toString();
        if (albumArtist.isEmpty()) albumArtist = artist;
        const QString album = s.value(QStringLiteral("album")).toString();
        const QString genre = s.value(QStringLiteral("genre")).toString();

        // Room for it?
        zune_refresh_storage(m_dev);
        const qint64 size = QFileInfo(path).size();
        if (size + 8 * 1024 * 1024 > qint64(zune_get_headroom(m_dev))) {
            failed += int(songs.size()) - i;
            problem = QStringLiteral("Your Zune is full.");
            break;
        }
        emit statusChanged(QStringLiteral("sending %1 of %2 to your zune: %3").arg(i + 1).arg(songs.size()).arg(title));

        // Goes as it is when the Zune plays it: an MP3 up to 320 kbps and 48 kHz (its tags
        // rewritten as ID3v2.3, which the Zune reads), and with "only when needed", WMA and
        // AAC/M4A (not Apple Lossless). Everything else is converted to what settings say,
        // a 320 kbps MP3 or a 256 kbps AAC: FLAC, Ogg, Opus, WAV, ALAC, high sample rates,
        // and with "always convert", WMA and M4A too.
        const QString ext = QFileInfo(path).suffix().toLower();
        const QByteArray in = QFile::encodeName(path);
        char *temp = nullptr;
        if (playsAsIs(path, ext, alwaysConvert, toAac))
            temp = ext == QLatin1String("mp3") ? zune_retag(in.constData()) : nullptr;   // optional: the original goes if this fails
        else {
            emit statusChanged(QStringLiteral("converting %1 of %2 for your zune: %3").arg(i + 1).arg(songs.size()).arg(title));
            QString why;
            temp = toAac ? zuneAac(path, &why) : zune_arm_audio(in.constData());
            if (!temp) {
                ++failed;
                problem = QStringLiteral("Couldn't convert \"%1\": %2").arg(title, toAac ? why : fromC(zune_get_error()));
                continue;
            }
        }
        const QByteArray sendPath = temp ? QByteArray(temp) : in;
        uint32_t id = 0;
        const int r = zune_smuggle_track_ex(m_dev, sendPath.constData(), title.toUtf8().constData(),
                                            artist.toUtf8().constData(), album.toUtf8().constData(),
                                            genre.toUtf8().constData(),
                                            uint16_t(qMax(0, s.value(QStringLiteral("trackNo")).toInt())),
                                            uint32_t(qMax(0, s.value(QStringLiteral("ms")).toInt())),
                                            nullptr, nullptr, &id);
        const QString err = fromC(zune_get_error());
        if (temp) {
            QFile::remove(QFile::decodeName(temp));
            free(temp);
        }
        if (r != 0 || id == 0) {
            ++failed;
            problem = QStringLiteral("Couldn't send \"%1\": %2").arg(title, err);
            continue;
        }
        ++sent;
        byArtist[artist].append(id);
        if (!album.trimmed().isEmpty()) {
            SentAlbum &a = albums[albumArtist.toLower() + QChar(0x1F) + album.toLower()];
            if (a.ids.isEmpty()) {
                a.name = album;
                a.artist = albumArtist;
                a.genre = genre;
            }
            if (a.art.isEmpty())
                a.art = s.value(QStringLiteral("art")).toString();
            a.ids.append(id);
        }
        // Every 100 songs, put them into their albums and save, so a long sync that
        // gets unplugged or stopped never leaves songs with no album.
        if (sent % 100 == 0) {
            emit statusChanged(QStringLiteral("putting the songs sent so far into albums..."));
            linkAlbums(m_dev, albums, byArtist, false);
            zune_finalize(m_dev);
            albums.clear();
            byArtist.clear();
        }
    }

    if (sent > 0 && (!albums.isEmpty() || !byArtist.isEmpty())) {
        if (m_cancel)
            zune_clear_abort(m_dev);   // the songs already sent still get their albums
        emit statusChanged(m_cancel ? QStringLiteral("stopping: putting the %1 songs already sent into albums...").arg(sent)
                                    : QStringLiteral("putting albums and artists together on your zune"));
        linkAlbums(m_dev, albums, byArtist, m_cancel);
        { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); }
    }
    if (m_cancel)
        problem = QStringLiteral("Stopped.");
    emit songsSent(sent, failed, problem);
    emit statusChanged(QStringLiteral("reading your zune..."));
    readDevice();
}

void DeviceWorker::findOrphans()
{
    QVariantList out;
    if (!m_dev) {
        emit orphansFound(out);
        return;
    }
    emit statusChanged(QStringLiteral("checking for songs with no album..."));
    ZuneTrack *tracks = nullptr;
    int count = 0;
    if (zune_get_orphan_tracks(m_dev, &tracks, &count) != 0) {
        qWarning("zune: couldn't list songs with no album: %s", zune_get_error());
        emit orphansFound(out);   // try again next time it connects
        return;
    }
    for (int i = 0; i < count; ++i) {
        QVariantMap s;
        s.insert(QStringLiteral("id"), uint(tracks[i].item_id));
        s.insert(QStringLiteral("title"), fromC(tracks[i].title));
        s.insert(QStringLiteral("artist"), fromC(tracks[i].artist));
        s.insert(QStringLiteral("album"), fromC(tracks[i].album));
        s.insert(QStringLiteral("durationMs"), double(tracks[i].duration_ms));
        s.insert(QStringLiteral("trackNo"), int(tracks[i].tracknumber));
        out.append(s);
    }
    if (tracks)
        zune_free_tracks(tracks, count);
    qInfo("zune: %d songs aren't in any album", int(out.size()));
    emit orphansFound(out);
}

void DeviceWorker::fixAlbums(const QVariantList &songs)
{
    if (!m_dev) {
        emit albumsFixed(0);
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);
    emit statusChanged(QStringLiteral("checking for songs with no album..."));
    QHash<QString, SentAlbum> albums;
    QHash<QString, QVector<uint32_t>> byArtist;
    for (const QVariant &v : songs) {
        const QVariantMap s = v.toMap();
        const uint32_t id = uint32_t(s.value(QStringLiteral("id")).toUInt());
        const QString album = s.value(QStringLiteral("album")).toString();
        QString albumArtist = s.value(QStringLiteral("albumArtist")).toString();
        if (albumArtist.isEmpty()) albumArtist = s.value(QStringLiteral("artist")).toString();
        if (!id || album.trimmed().isEmpty())
            continue;
        SentAlbum &a = albums[albumArtist.toLower() + QChar(0x1F) + album.toLower()];
        if (a.ids.isEmpty()) {
            a.name = album;
            a.artist = albumArtist;
            a.genre = s.value(QStringLiteral("genre")).toString();
            a.art = s.value(QStringLiteral("art")).toString();
        }
        a.ids.append(id);
        byArtist[s.value(QStringLiteral("artist")).toString()].append(id);
    }
    int fixed = 0;
    for (const SentAlbum &a : std::as_const(albums))
        fixed += int(a.ids.size());
    if (fixed > 0) {
        linkAlbums(m_dev, albums, byArtist, false);
        // The Zune HD resets genre and track number on songs it filed under its own
        // "Unknown Album": put them back.
        for (const QVariant &v : songs) {
            const QVariantMap s = v.toMap();
            const QByteArray genre = s.value(QStringLiteral("genre")).toString().toUtf8();
            const int trackNo = s.value(QStringLiteral("trackNo")).toInt();
            if (!genre.isEmpty() || trackNo > 0)
                zune_rewire_track(m_dev, uint32_t(s.value(QStringLiteral("id")).toUInt()),
                                  genre.constData(), uint16_t(qBound(0, trackNo, 65535)));
        }
        zune_finalize(m_dev);
    }
    if (fixed > 0) {
        emit statusChanged(QStringLiteral("reading your zune..."));
        readDevice();
    }
    emit albumsFixed(fixed);
}

void DeviceWorker::sendPodcasts(const QVariantList &episodes, const QHash<QString, QByteArray> &art)
{
    int sent = 0, failed = 0, already = 0;
    QString problem;
    if (!m_dev) {
        emit mediaSent(QStringLiteral("podcasts"), 0, int(episodes.size()), 0, QStringLiteral("The Zune was unplugged."));
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);
    QHash<uint32_t, QString> newShows;   // shows made in this send -> feed (for their picture)

    for (int i = 0; i < episodes.size(); ++i) {
        if (m_cancel) {
            failed += int(episodes.size()) - i;
            problem = QStringLiteral("Stopped.");
            break;
        }
        const QVariantMap e = episodes.at(i).toMap();
        const QString path = e.value(QStringLiteral("path")).toString();
        const QString title = e.value(QStringLiteral("title")).toString();
        const QString show = e.value(QStringLiteral("show")).toString();
        const QString author = e.value(QStringLiteral("author")).toString();
        const QByteArray feed = e.value(QStringLiteral("feedUrl")).toString().toUtf8();
        const QByteArray from = e.value(QStringLiteral("sourceUrl")).toString().toUtf8();
        emit statusChanged(QStringLiteral("sending podcast %1 of %2 to your zune: %3").arg(i + 1).arg(episodes.size()).arg(title));

        zune_refresh_storage(m_dev);
        if (QFileInfo(path).size() + 8 * 1024 * 1024 > qint64(zune_get_headroom(m_dev))) {
            failed += int(episodes.size()) - i;
            problem = QStringLiteral("Your Zune is full.");
            break;
        }

        uint32_t folder = 0, series = 0, id = 0;
        if (zune_find_podcast_episode(m_dev, feed.constData(), from.constData(), &folder, &series, &id) != 0) {
            ++failed;
            problem = QStringLiteral("Couldn't check \"%1\" on the Zune: %2").arg(title, fromC(zune_get_error()));
            continue;
        }
        if (id != 0) {      // it's there already
            ++already;
            continue;
        }
        if (series == 0) {
            // A new show: its own folder, then the show itself.
            QString name = show;
            name.replace(QRegularExpression(QStringLiteral("[\\\\/:*?\"<>|]+")), QStringLiteral(" "));
            name = name.simplified().left(60);
            name = QStringLiteral("Podcast - ") + (name.isEmpty() ? QStringLiteral("show") : name);
            ZuneFolderEntry *folders = nullptr;
            const int nf = zune_get_folders(m_dev, &folders);
            for (int k = 0; k < nf; ++k)
                if (fromC(folders[k].name) == name) { folder = folders[k].id; break; }
            if (nf > 0)
                zune_free_folders(folders, nf);
            if (folder == 0)
                folder = zune_forge_folder(m_dev, name.toUtf8().constData(), UINT32_MAX);
            if (folder == 0 || folder == UINT32_MAX) {
                ++failed;
                problem = QStringLiteral("Couldn't make a folder for \"%1\": %2").arg(show, fromC(zune_get_error()));
                continue;
            }
            uint32_t made = 0;
            if (zune_forge_podcast_series(m_dev, folder, "Podcast.ser", show.toUtf8().constData(),
                                          author.toUtf8().constData(), feed.constData(), &made) != 0) {
                ++failed;
                problem = QStringLiteral("Couldn't add the show \"%1\": %2").arg(show, fromC(zune_get_error()));
                continue;
            }
            // The Zune may have reused the show from another folder: ask where it really is.
            if (zune_find_podcast_episode(m_dev, feed.constData(), from.constData(), &folder, &series, &id) != 0
                || series == 0) {
                ++failed;
                problem = QStringLiteral("The show \"%1\" didn't turn up on the Zune after adding it.").arg(show);
                continue;
            }
            newShows.insert(series, QString::fromUtf8(feed));
        }
        // The show's name as the Zune has it.
        QString liveName = show;
        ZunePodcastSeries *all = nullptr;
        int n = 0;
        if (zune_get_podcast_series(m_dev, &all, &n) == 0) {
            for (int k = 0; k < n; ++k)
                if (all[k].item_id == series)
                    liveName = fromC(all[k].name);
            zune_free_podcast_series(all, n);
        }

        QString temp, err;
        emit statusChanged(QStringLiteral("getting podcast %1 of %2 ready: %3").arg(i + 1).arg(episodes.size()).arg(title));
        const QString mp3 = zuneMp3(path, &temp, &err);
        if (mp3.isEmpty()) {
            ++failed;
            problem = QStringLiteral("Couldn't convert \"%1\": %2").arg(title, err);
            continue;
        }
        uint32_t ms = uint32_t(qMax(0.0, e.value(QStringLiteral("ms")).toDouble()));
        if (ms == 0) ms = lengthMs(mp3);
        if (ms == 0) ms = 1000;
        const QByteArray t = title.toUtf8(), a = author.toUtf8(), s = liveName.toUtf8();
        const QByteArray desc = e.value(QStringLiteral("description")).toString().left(4000).toUtf8();
        const QByteArray date = e.value(QStringLiteral("dateStamp")).toString().toUtf8();
        ZunePodcastEpisodeInput in = {};
        in.filename = "Episode.mp3";
        in.title = t.constData();
        in.author = a.constData();
        in.series_name = s.constData();
        in.source_url = from.constData();
        in.description = desc.constData();
        in.date_authored = date.isEmpty() ? nullptr : date.constData();
        in.series_id = series;
        in.duration_ms = ms;
        emit statusChanged(QStringLiteral("sending podcast %1 of %2 to your zune: %3").arg(i + 1).arg(episodes.size()).arg(title));
        uint32_t newId = 0;
        const int r = zune_smuggle_podcast_episode(m_dev, folder, QFile::encodeName(mp3).constData(), &in, &newId);
        const QString why = fromC(zune_get_error());
        if (!temp.isEmpty())
            QFile::remove(temp);
        if (r != 0) {
            ++failed;
            problem = QStringLiteral("Couldn't send \"%1\": %2").arg(title, why);
            continue;
        }
        ++sent;
    }
    // New shows get their picture.
    for (auto it = newShows.constBegin(); it != newShows.constEnd(); ++it) {
        QImage img;
        img.loadFromData(art.value(it.value()));
        const QByteArray jpeg = zuneJpeg(m_dev, it.key(), img);
        if (!jpeg.isEmpty())
            zune_brand(m_dev, it.key(), reinterpret_cast<const uint8_t *>(jpeg.constData()), size_t(jpeg.size()));
    }
    if (sent > 0 || !newShows.isEmpty())
        { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); }
    if (m_cancel)
        problem = QStringLiteral("Stopped.");
    emit mediaSent(QStringLiteral("podcasts"), sent, failed, already, problem);
    emit statusChanged(QStringLiteral("reading your zune..."));
    readDevice();
}

void DeviceWorker::sendAudiobooks(const QVariantList &parts)
{
    int sent = 0, failed = 0, already = 0;
    QString problem;
    if (!m_dev) {
        emit mediaSent(QStringLiteral("audiobooks"), 0, int(parts.size()), 0, QStringLiteral("The Zune was unplugged."));
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);
    for (int i = 0; i < parts.size(); ++i) {
        if (m_cancel) {
            failed += int(parts.size()) - i;
            problem = QStringLiteral("Stopped.");
            break;
        }
        const QVariantMap p = parts.at(i).toMap();
        const QString path = p.value(QStringLiteral("path")).toString();
        const QString book = p.value(QStringLiteral("book")).toString();
        const QString author = p.value(QStringLiteral("author")).toString();
        const int partNo = qBound(1, p.value(QStringLiteral("partNo")).toInt(), 65535);
        QString title = p.value(QStringLiteral("title")).toString();
        if (title.isEmpty()) title = QStringLiteral("Part %1").arg(partNo);
        emit statusChanged(QStringLiteral("sending part %1 of %2 to your zune: %3").arg(i + 1).arg(parts.size()).arg(book));

        zune_refresh_storage(m_dev);
        if (QFileInfo(path).size() + 8 * 1024 * 1024 > qint64(zune_get_headroom(m_dev))) {
            failed += int(parts.size()) - i;
            problem = QStringLiteral("Your Zune is full.");
            break;
        }
        // The same book always gets the same key, so parts sent later join it.
        const QByteArray key = QCryptographicHash::hash((author.toLower() + QChar(0x1F) + book.toLower()).toUtf8(),
                                                        QCryptographicHash::Sha256).toHex();
        const QByteArray b = book.toUtf8(), a = author.toUtf8(), t = title.toUtf8();
        ZuneAudiobookPartInput in = {};
        in.book_key = key.constData();
        in.book_title = b.constData();
        in.author = a.constData();
        in.title = t.constData();
        in.part_number = uint16_t(partNo);
        uint32_t ms = uint32_t(qMax(0.0, p.value(QStringLiteral("ms")).toDouble()));
        in.duration_ms = ms ? ms : 1000;

        uint32_t folder = 0, existing = 0;
        if (zune_find_audiobook_part(m_dev, &in, &folder, &existing) != 0) {
            ++failed;
            problem = QStringLiteral("Couldn't check \"%1\" on the Zune: %2").arg(book, fromC(zune_get_error()));
            continue;
        }
        if (existing != 0) {
            ++already;
            continue;
        }
        QString temp, err;
        // Made ready ahead of time? Then it only needs copying.
        const QString prepared = p.value(QStringLiteral("ready")).toString();
        const bool havePrepared = !prepared.isEmpty() && QFileInfo::exists(prepared);
        if (!havePrepared)
            emit statusChanged(QStringLiteral("getting part %1 of %2 ready: %3").arg(i + 1).arg(parts.size()).arg(book));
        const QString mp3 = havePrepared ? prepared : zuneMp3(path, &temp, &err);
        if (mp3.isEmpty()) {
            ++failed;
            problem = QStringLiteral("Couldn't convert part %1 of \"%2\": %3").arg(partNo).arg(book, err);
            continue;
        }
        if (ms == 0) ms = lengthMs(mp3);
        in.duration_ms = ms ? ms : 1000;
        emit statusChanged(QStringLiteral("sending part %1 of %2 to your zune: %3").arg(i + 1).arg(parts.size()).arg(book));
        uint32_t id = 0;
        const int r = zune_smuggle_audiobook_part(m_dev, QFile::encodeName(mp3).constData(), &in, &id);
        const QString why = fromC(zune_get_error());
        if (!temp.isEmpty())
            QFile::remove(temp);
        if (r != 0) {
            ++failed;
            problem = QStringLiteral("Couldn't send part %1 of \"%2\": %3").arg(partNo).arg(book, why);
            continue;
        }
        ++sent;
        const QByteArray jpeg = zuneJpeg(m_dev, id, imageAt(p.value(QStringLiteral("art")).toString()));
        if (!jpeg.isEmpty())
            zune_brand(m_dev, id, reinterpret_cast<const uint8_t *>(jpeg.constData()), size_t(jpeg.size()));
    }
    if (sent > 0)
        { if (m_cancel) zune_clear_abort(m_dev); zune_finalize(m_dev); }
    if (m_cancel)
        problem = QStringLiteral("Stopped.");
    emit mediaSent(QStringLiteral("audiobooks"), sent, failed, already, problem);
    emit statusChanged(QStringLiteral("reading your zune..."));
    readDevice();
}

void DeviceWorker::readPlayCounts(const QVariantList &songs)
{
    QVariantList out;
    if (!m_dev) {
        emit playCountsRead(out);
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);
    for (int i = 0; i < songs.size(); ++i) {
        if (m_cancel)
            break;
        if (i % 100 == 0)
            emit statusChanged(QStringLiteral("reading what you've played on your zune (%1 of %2)...").arg(i + 1).arg(songs.size()));
        QVariantMap s = songs.at(i).toMap();
        uint16_t plays = 0;
        if (zune_get_track_state(m_dev, uint32_t(s.value(QStringLiteral("id")).toUInt()), &plays, nullptr, nullptr) != 0)
            continue;
        s.insert(QStringLiteral("plays"), int(plays));
        out.append(s);
    }
    emit statusChanged(QString());
    emit playCountsRead(m_cancel ? QVariantList() : out);
}

void DeviceWorker::copyTracks(const QVariantList &songs, const QString &destRoot)
{
    int copied = 0, failed = 0;
    // Straight into the collection: <music>/Artist/Album, next to everything else.
    const QString root = destRoot;
    if (!m_dev) {
        emit tracksCopied(0, int(songs.size()), root);
        return;
    }
    m_cancel = false;
    zune_clear_abort(m_dev);
    for (int i = 0; i < songs.size(); ++i) {
        if (m_cancel) {
            failed += int(songs.size()) - i;   // not copied
            break;
        }
        const QVariantMap s = songs.at(i).toMap();
        const uint32_t id = s.value(QStringLiteral("id")).toUInt();
        emit statusChanged(QStringLiteral("copying %1 of %2 to your collection").arg(i + 1).arg(songs.size()));

        uint64_t size = 0;
        uint16_t format = 0;
        if (id == 0 || zune_probe_object(m_dev, id, &size, &format) != 0) {
            ++failed;
            continue;
        }
        const QString dir = root + QLatin1Char('/')
            + safeName(s.value(QStringLiteral("artist")).toString(), QStringLiteral("Unknown Artist"))
            + QLatin1Char('/')
            + safeName(s.value(QStringLiteral("album")).toString(), QStringLiteral("Unknown Album"));
        QDir().mkpath(dir);

        const int trackNo = s.value(QStringLiteral("trackNo")).toInt();
        QString base = safeName(s.value(QStringLiteral("title")).toString(), QStringLiteral("Track"));
        if (trackNo > 0)
            base = QStringLiteral("%1 %2").arg(trackNo, 2, 10, QLatin1Char('0')).arg(base);
        const QString ext = extensionFor(format);
        QString dest = dir + QLatin1Char('/') + base + ext;
        for (int n = 2; QFileInfo::exists(dest); ++n)
            dest = dir + QLatin1Char('/') + base + QStringLiteral(" (%1)").arg(n) + ext;

        if (zune_extract_track(m_dev, id, QFile::encodeName(dest).constData()) == 0) {
            ++copied;
            // The Zune keeps song info in its own list, so the file may have none:
            // write it in, or the title would come from the file name ("08 Song").
            TagLib::FileRef f(QFile::encodeName(dest).constData());
            if (!f.isNull() && f.tag()) {
                TagLib::Tag *tag = f.tag();
                auto ts = [](const QString &q) { return TagLib::String(q.toUtf8().constData(), TagLib::String::UTF8); };
                bool dirty = false;
                if (tag->title().isEmpty()) { tag->setTitle(ts(s.value(QStringLiteral("title")).toString())); dirty = true; }
                if (tag->artist().isEmpty()) { tag->setArtist(ts(s.value(QStringLiteral("artist")).toString())); dirty = true; }
                if (tag->album().isEmpty()) { tag->setAlbum(ts(s.value(QStringLiteral("album")).toString())); dirty = true; }
                if (tag->track() == 0 && trackNo > 0) { tag->setTrack(uint(trackNo)); dirty = true; }
                if (dirty)
                    f.save();
            }
            // Album art from the Zune, once per album folder (best effort).
            const QString cover = dir + QStringLiteral("/cover.jpg");
            if (!QFileInfo::exists(cover)
                && zune_grab_thumb(m_dev, id, QFile::encodeName(cover).constData()) != 0)
                QFile::remove(cover);
        } else {
            QFile::remove(dest);   // don't leave a partial file behind
            ++failed;
        }
    }
    emit statusChanged(QStringLiteral("connected"));
    emit tracksCopied(copied, failed, root);
}

void DeviceWorker::begin()
{
    m_timer = new QTimer(this);
    m_timer->setInterval(kPollMs);
    connect(m_timer, &QTimer::timeout, this, &DeviceWorker::poll);
    m_timer->start();
    poll();
}

void DeviceWorker::shutdown()
{
    if (m_timer) {
        m_timer->stop();
        delete m_timer;
        m_timer = nullptr;
    }
    if (m_dev) {
        m_live = nullptr;     // before it closes: cancel mustn't touch a closed Zune
        zune_sever(m_dev);
        m_dev = nullptr;
    }
}

void DeviceWorker::poll()
{
    if (!m_dev) {
        ZuneDeviceHandle dev = zune_breach();
        if (!dev) {
            emit statusChanged(QStringLiteral("plug in your zune"));
            return;
        }
        m_dev = dev;
        m_live = m_dev;
        emit statusChanged(QStringLiteral("reading your zune..."));
        readDevice();
        return;
    }

    // Still there? A failed storage read means it was unplugged. (Recovery
    // mode has no storage to read, so there it's a DeviceInfo read.)
    ZrDeviceState state;
    if (m_recovery ? zr_read_state(m_dev, &state) != 0 : zune_refresh_storage(m_dev) != 0) {
        m_live = nullptr;     // before it closes: cancel mustn't touch a closed Zune
        zune_sever(m_dev);
        m_dev = nullptr;
        emit detached();
        emit statusChanged(QStringLiteral("zune disconnected"));
        return;
    }
    if (m_recovery)
        return;
    emit storageChanged(double(zune_get_headroom(m_dev)), double(zune_get_capacity(m_dev)));
}

void DeviceWorker::readDevice()
{
    QVariantMap info;
    QVariantList songs;
    QVariantList videos, photos, podcasts, audiobooks;
    auto sizeText = [](double bytes) {
        return bytes >= 1e9 ? QStringLiteral("%1 GB").arg(bytes / 1e9, 0, 'f', 1)
                            : QStringLiteral("%1 MB").arg(bytes / 1e6, 0, 'f', bytes >= 1e7 ? 0 : 1);
    };

    // Firmware version, and whether it can take a firmware restore.
    ZrDeviceState state;
    const bool stateOk = zr_read_state(m_dev, &state) == 0;
    m_recovery = stateOk && state.recovery;
    info.insert(QStringLiteral("firmware"), stateOk ? QString::fromLatin1(state.version) : QString());
    info.insert(QStringLiteral("recovery"), m_recovery);
    info.insert(QStringLiteral("canRestore"), stateOk && state.can_stage && state.can_commit);
    info.insert(QStringLiteral("zune30"), zune_get_family(m_dev) == ZUNE_FAMILY_KEEL);
    // Which firmware list a restore uses: "keel" (Zune 30), "scorpius" (Zune 4/8/16),
    // "" for models it doesn't cover yet (and in recovery mode, where it can't tell).
    info.insert(QStringLiteral("firmwareModel"),
                zune_get_family(m_dev) == ZUNE_FAMILY_KEEL ? QStringLiteral("keel")
                : zune_get_family(m_dev) == ZUNE_FAMILY_SCORPIUS ? QStringLiteral("scorpius") : QString());

    if (m_recovery) {
        // The bootloader's USB recovery mode: no library, no sign-in, just the
        // firmware channel. Reading the media database here would only stall it.
        info.insert(QStringLiteral("name"), QStringLiteral("zune"));
        info.insert(QStringLiteral("model"), QStringLiteral("recovery mode"));
        info.insert(QStringLiteral("battery"), 0);
        info.insert(QStringLiteral("authOk"), false);
        emit statusChanged(QStringLiteral("your zune is in recovery mode"));
        QVariantMap none;
        for (const char *k : { "videos", "photos", "podcasts", "audiobooks" })
            none.insert(QString::fromLatin1(k), QVariantList());
        emit attached(info, QVariantList(), none);
        return;
    }

    info.insert(QStringLiteral("name"), fromC(zune_get_name(m_dev)));
    info.insert(QStringLiteral("model"), familyName(zune_get_family(m_dev)));
    info.insert(QStringLiteral("battery"), int(zune_get_battery(m_dev)));
    zune_refresh_storage(m_dev); // falls back to the connect-time snapshot
    info.insert(QStringLiteral("capacity"), double(zune_get_capacity(m_dev)));
    info.insert(QStringLiteral("free"), double(zune_get_headroom(m_dev)));

    // Reading the media database needs a working MTPZ sign-in, so this
    // also tells us whether authentication worked.
    ZuneDBLibrary *lib = nullptr;
    if (zune_infiltrate(m_dev, &lib) == 0 && lib) {
        info.insert(QStringLiteral("authOk"), true);

        double musicBytes = 0;
        songs.reserve(lib->track_count);
        // Song sizes the database got wrong: from what we measured before, or measured now.
        QHash<quint32, quint64> measured = loadSizeCache();
        bool measuredMore = false;
        int toMeasure = 0;
        for (int i = 0; i < lib->track_count; ++i)
            if (implausibleSize(lib->tracks[i].filesize, lib->tracks[i].duration_ms)
                && !measured.contains(lib->tracks[i].item_id))
                ++toMeasure;
        int measuring = 0;
        for (int i = 0; i < lib->track_count; ++i) {
            const ZuneTrack &t = lib->tracks[i];
            quint64 size = t.filesize;
            if (implausibleSize(size, t.duration_ms)) {
                auto it = measured.constFind(t.item_id);
                if (it != measured.constEnd()) {
                    size = it.value();
                } else {
                    if (measuring++ % 50 == 0)
                        emit statusChanged(QStringLiteral("measuring the songs on your zune (%1 of %2, only the first time)...")
                                               .arg(measuring).arg(toMeasure));
                    uint64_t real = 0;
                    if (zune_probe_object(m_dev, t.item_id, &real, nullptr) == 0 && real > 0) {
                        size = real;
                        measured.insert(t.item_id, real);
                        measuredMore = true;
                    }
                }
            }
            musicBytes += double(size);
            QVariantMap s;
            s.insert(QStringLiteral("title"), fromC(t.title));
            s.insert(QStringLiteral("artist"), fromC(t.artist));
            s.insert(QStringLiteral("album"), fromC(t.album));
            s.insert(QStringLiteral("length"), mmss(t.duration_ms));
            s.insert(QStringLiteral("path"), QString());
            s.insert(QStringLiteral("id"), uint(t.item_id));
            s.insert(QStringLiteral("trackNo"), int(t.tracknumber));
            s.insert(QStringLiteral("size"), double(size));
            songs.append(s);
        }
        if (measuredMore) {
            // forget ids that aren't songs any more, so a reused id gets measured again
            QSet<quint32> now;
            for (int i = 0; i < lib->track_count; ++i)
                now.insert(lib->tracks[i].item_id);
            for (auto it = measured.begin(); it != measured.end();)
                it = now.contains(it.key()) ? std::next(it) : measured.erase(it);
            saveSizeCache(measured);
        }
        double videoBytes = 0;
        for (int i = 0; i < lib->video_count; ++i) {
            const ZuneVideoFile &v = lib->videos[i];
            videoBytes += double(v.filesize);
            QString title = fromC(v.title);
            if (title.isEmpty()) title = fromC(v.filename);
            if (title.isEmpty()) title = fromC(v.object_filename);
            const QString kind = v.metagenre == ZUNE_METAGENRE_TV_SHOW ? QStringLiteral("tv show")
                               : v.metagenre == 0x23 ? QStringLiteral("music video") : QStringLiteral("video");
            QVariantMap m;
            m.insert(QStringLiteral("id"), uint(v.item_id));
            m.insert(QStringLiteral("title"), title.isEmpty() ? QStringLiteral("(untitled video)") : title);
            m.insert(QStringLiteral("artist"), kind);
            m.insert(QStringLiteral("album"), sizeText(double(v.filesize)));
            m.insert(QStringLiteral("length"), QString());
            m.insert(QStringLiteral("size"), double(v.filesize));
            m.insert(QStringLiteral("path"), QString());
            videos.append(m);
        }
        QHash<uint32_t, QString> photoAlbum;
        for (int i = 0; i < lib->photo_album_count; ++i)
            photoAlbum.insert(lib->photo_albums[i].album_id, fromC(lib->photo_albums[i].name));
        double photoBytes = 0;
        for (int i = 0; i < lib->photo_count; ++i) {
            const ZunePhotoFile &p = lib->photos[i];
            photoBytes += double(p.filesize);
            QVariantMap m;
            m.insert(QStringLiteral("id"), uint(p.item_id));
            m.insert(QStringLiteral("title"), fromC(p.filename).isEmpty() ? QStringLiteral("(photo)") : fromC(p.filename));
            m.insert(QStringLiteral("artist"), photoAlbum.value(p.parent_id));
            m.insert(QStringLiteral("album"), sizeText(double(p.filesize)));
            m.insert(QStringLiteral("length"), QString());
            m.insert(QStringLiteral("size"), double(p.filesize));
            m.insert(QStringLiteral("path"), QString());
            photos.append(m);
        }

        info.insert(QStringLiteral("songCount"), lib->track_count);
        info.insert(QStringLiteral("albumCount"), lib->album_count);
        info.insert(QStringLiteral("artistCount"), lib->artist_count);
        info.insert(QStringLiteral("videoCount"), lib->video_count);
        info.insert(QStringLiteral("photoCount"), lib->photo_count);
        info.insert(QStringLiteral("musicBytes"), musicBytes);
        info.insert(QStringLiteral("videoBytes"), videoBytes);
        info.insert(QStringLiteral("photoBytes"), photoBytes);
        zune_free_scan(lib);

        // Where you are in each episode and book part on the Zune.
        QHash<uint32_t, uint32_t> spotMs;
        {
            ZuneSpot *spots = nullptr;
            int spotCount = 0;
            if (zune_read_spots(m_dev, &spots, &spotCount) == 0) {
                for (int i = 0; i < spotCount; ++i)
                    spotMs.insert(spots[i].item_id, spots[i].ms);
                free(spots);
            }
        }

        ZunePodcastEpisode *episodes = nullptr;
        int episodeCount = 0;
        double podcastBytes = 0;
        if (zune_get_podcast_episodes(m_dev, &episodes, &episodeCount) == 0) {
            QHash<uint32_t, QString> showName;
            // Where each episode came from (feed + episode address, as sent from here)
            // and whether it's been played on the Zune.
            QHash<uint32_t, QPair<QString, QString>> source;
            ZunePodcastEpisodeSource *src = nullptr;
            int srcCount = 0;
            if (zune_get_podcast_episode_sources(m_dev, &src, &srcCount) == 0) {
                for (int i = 0; i < srcCount; ++i)
                    source.insert(src[i].item_id, qMakePair(fromC(src[i].feed_url), fromC(src[i].source_url)));
                zune_free_podcast_episode_sources(src, srcCount);
            }
            QHash<uint32_t, bool> played;
            ZunePodcastState *states = nullptr;
            int stateCount = 0;
            const bool haveStates = zune_get_podcast_states(m_dev, &states, &stateCount) == 0;
            if (haveStates) {
                for (int i = 0; i < stateCount; ++i)
                    played.insert(states[i].item_id, states[i].marked_played != 0);
                zune_free_podcast_states(states, stateCount);
            }
            ZunePodcastSeries *series = nullptr;
            int seriesCount = 0;
            if (zune_get_podcast_series(m_dev, &series, &seriesCount) == 0) {
                for (int i = 0; i < seriesCount; ++i)
                    showName.insert(series[i].item_id, fromC(series[i].name));
                zune_free_podcast_series(series, seriesCount);
            }
            for (int i = 0; i < episodeCount; ++i) {
                const ZunePodcastEpisode &e = episodes[i];
                podcastBytes += double(e.filesize);
                QString show = fromC(e.series_name);
                if (show.isEmpty()) show = showName.value(e.series_id);
                QVariantMap m;
                m.insert(QStringLiteral("id"), uint(e.item_id));
                m.insert(QStringLiteral("title"), fromC(e.title).isEmpty() ? QStringLiteral("(episode)") : fromC(e.title));
                m.insert(QStringLiteral("artist"), show);
                m.insert(QStringLiteral("album"), sizeText(double(e.filesize)));
                m.insert(QStringLiteral("length"), mmss(e.duration_ms));
                m.insert(QStringLiteral("size"), double(e.filesize));
                m.insert(QStringLiteral("path"), QString());
                m.insert(QStringLiteral("ms"), double(e.duration_ms));
                m.insert(QStringLiteral("feedUrl"), source.value(e.item_id).first);
                m.insert(QStringLiteral("sourceUrl"), source.value(e.item_id).second);
                // only true when the Zune says so (unknown is never "played")
                m.insert(QStringLiteral("played"), haveStates && played.value(e.item_id, false));
                if (spotMs.contains(e.item_id))
                    m.insert(QStringLiteral("spotMs"), double(spotMs.value(e.item_id)));
                podcasts.append(m);
            }
            zune_free_podcast_episodes(episodes, episodeCount);
        }
        info.insert(QStringLiteral("podcastCount"), episodeCount);
        info.insert(QStringLiteral("podcastBytes"), podcastBytes);

        ZuneAudiobookPart *parts = nullptr;
        int partCount = 0;
        double audiobookBytes = 0;
        if (zune_get_audiobook_parts(m_dev, &parts, &partCount) == 0) {
            for (int i = 0; i < partCount; ++i) {
                const ZuneAudiobookPart &p = parts[i];
                audiobookBytes += double(p.filesize);
                QString book = fromC(p.book_title);
                if (!fromC(p.author).isEmpty()) book += QStringLiteral(" · ") + fromC(p.author);
                QVariantMap m;
                m.insert(QStringLiteral("id"), uint(p.item_id));
                m.insert(QStringLiteral("title"), fromC(p.title).isEmpty()
                         ? QStringLiteral("part %1").arg(p.part_number) : fromC(p.title));
                m.insert(QStringLiteral("artist"), book);
                m.insert(QStringLiteral("album"), sizeText(double(p.filesize)));
                m.insert(QStringLiteral("length"), mmss(p.duration_ms));
                m.insert(QStringLiteral("ms"), double(p.duration_ms));
                m.insert(QStringLiteral("size"), double(p.filesize));
                m.insert(QStringLiteral("path"), QString());
                m.insert(QStringLiteral("book"), fromC(p.book_title));
                m.insert(QStringLiteral("author"), fromC(p.author));
                m.insert(QStringLiteral("partNo"), int(p.part_number));
                if (spotMs.contains(p.item_id))
                    m.insert(QStringLiteral("spotMs"), double(spotMs.value(p.item_id)));
                audiobooks.append(m);
            }
            zune_free_audiobook_parts(parts, partCount);
        }
        info.insert(QStringLiteral("audiobookCount"), partCount);
        info.insert(QStringLiteral("audiobookBytes"), audiobookBytes);

        emit statusChanged(QStringLiteral("connected"));
    } else {
        info.insert(QStringLiteral("authOk"), false);
        info.insert(QStringLiteral("error"), fromC(zune_get_error()));
        emit statusChanged(QStringLiteral("connected, but sign-in failed"));
    }

    QVariantMap other;
    other.insert(QStringLiteral("videos"), videos);
    other.insert(QStringLiteral("photos"), photos);
    other.insert(QStringLiteral("podcasts"), podcasts);
    other.insert(QStringLiteral("audiobooks"), audiobooks);
    emit attached(info, songs, other);
}

namespace {
void restoreStage(const char *stage, void *ctx)
{
    auto *w = static_cast<DeviceWorker *>(ctx);
    emit w->statusChanged(QString::fromUtf8(stage));
}
} // namespace

void DeviceWorker::renameZune(const QString &name)
{
    if (!m_dev) {
        emit renamed(false, name, QStringLiteral("The Zune isn't connected."));
        return;
    }
    if (zune_rename(m_dev, name.toUtf8().constData()) != 0) {
        emit renamed(false, name, fromC(zune_get_error()));
        return;
    }
    emit renamed(true, name, QString());
}

void DeviceWorker::eraseZune()
{
    if (!m_dev) {
        emit eraseDone(false, QStringLiteral("plug in your zune"), QStringLiteral("The Zune isn't connected."));
        return;
    }
    emit statusChanged(QStringLiteral("erasing your zune..."));
    char err[300] = { 0 };
    const int r = zreset_erase(m_dev, err, sizeof(err));
    // Either way, let go of it: what libzune knew about it is out of date now, and the
    // Zune rebuilds its library. It's picked up again by itself.
    m_live = nullptr;
    zr_forget(m_dev);
    zune_sever(m_dev);
    m_dev = nullptr;
    emit detached();
    emit statusChanged(QStringLiteral("plug in your zune"));
    if (r == ZRESET_FORMATTED || r == ZRESET_DELETED_ALL)
        emit eraseDone(true, QStringLiteral("your zune is empty"),
                       QStringLiteral("Everything on it is erased. It may say it's updating its library, or restart, for a "
                                      "minute; leave it plugged in and it shows up here again by itself (or unplug it and "
                                      "plug it back in)."));
    else
        emit eraseDone(false, QStringLiteral("the zune wasn't erased"), QString::fromUtf8(err));
}

void DeviceWorker::restoreFirmware(const QVariantList &files, const QString &expectNk, int expectBuild)
{
    auto finish = [this](bool ok, const QString &title, const QString &message) {
        emit restoreDone(ok, title, message);
    };
    if (!m_dev) {
        finish(false, QStringLiteral("plug in your zune"),
               QStringLiteral("Connect the Zune, wait for it to show up here, then restore."));
        return;
    }
    ZrDeviceState before;
    if (zr_read_state(m_dev, &before) != 0) {
        finish(false, QStringLiteral("the zune didn't answer"),
               QStringLiteral("Unplug it, plug it back in, and try again."));
        return;
    }
    // For the Zune 30 and the Zune 4/8/16. In recovery mode the Zune can't say
    // which model it is; the dialog asks the user which one it is.
    if (!before.recovery && zune_get_family(m_dev) != ZUNE_FAMILY_KEEL && zune_get_family(m_dev) != ZUNE_FAMILY_SCORPIUS) {
        finish(false, QStringLiteral("not for this zune"),
               QStringLiteral("Firmware restore is for the Zune 30 and the Zune 4, 8 and 16 so far. This one is a %1.")
                   .arg(familyName(zune_get_family(m_dev))));
        return;
    }
    const int battery = before.recovery ? 0 : int(zune_get_battery(m_dev));
    if (battery > 0 && battery < 30) {
        finish(false, QStringLiteral("charge your zune first"),
               QStringLiteral("The battery is at %1%. A restore mustn't lose power halfway, so let it charge "
                              "to at least 30% (it charges while plugged in), then restore.").arg(battery));
        return;
    }

    // The files, as C strings that live through the call.
    QList<QByteArray> names, paths;
    QVector<ZrFile> set;
    QStringList sentNames;
    for (const QVariant &v : files) {
        const QVariantMap f = v.toMap();
        names << f.value(QStringLiteral("name")).toString().toUtf8();
        paths << QFile::encodeName(f.value(QStringLiteral("path")).toString());
        sentNames << f.value(QStringLiteral("name")).toString();
    }
    for (int i = 0; i < files.size(); ++i)
        set.append(ZrFile{ names.at(i).constData(), paths.at(i).constData(),
                           files.at(i).toMap().value(QStringLiteral("verified")).toBool() ? 1 : 0 });

    char err[512] = { 0 };
    const int r = zr_flash_set(m_dev, set.constData(), int(set.size()), &restoreStage, this, err, sizeof(err));
    if (r != ZR_OK) {
        if (r == ZR_SEND_FAILED) {   // the connection may be in a bad way: start fresh
            m_live = nullptr;
            zr_forget(m_dev);
            zune_sever(m_dev);
            m_dev = nullptr;
            emit detached();
        }
        emit statusChanged(m_dev ? QStringLiteral("connected") : QStringLiteral("plug in your zune"));
        finish(false, QStringLiteral("the restore didn't start"), QString::fromUtf8(err));
        return;
    }

    // Sent and committed: the Zune is installing and restarting.
    m_live = nullptr;
    zr_forget(m_dev);
    zune_sever(m_dev);
    m_dev = nullptr;
    m_recovery = false;
    emit detached();
    emit statusChanged(sentNames.contains(QStringLiteral("eboot.bin"))
                           ? QStringLiteral("installing. the zune restarts more than once; keep it plugged in...")
                           : QStringLiteral("installing. your zune restarts by itself; keep it plugged in..."));

    QElapsedTimer waited;
    waited.start();
    QThread::msleep(8000);   // let it drop off the bus before looking again
    const qint64 limit = sentNames.contains(QStringLiteral("eboot.bin")) ? 8 * 60 * 1000 : 4 * 60 * 1000;
    while (!m_dev && !m_quitting && waited.elapsed() < limit) {
        m_dev = zune_breach();
        if (!m_dev)
            QThread::msleep(4000);
    }
    if (!m_dev) {
        if (!m_quitting)
            finish(false, QStringLiteral("your zune hasn't come back yet"),
                   QStringLiteral("The firmware was sent and the Zune was told to install it, but it hasn't "
                                  "reconnected yet. Leave it plugged in; installing can take a while, and it will "
                                  "show up here when it's done. If the screen stays dark or stuck for more than ten "
                                  "minutes, reset it (hold Back and Up) and restore again from recovery mode."));
        return;
    }
    m_live = m_dev;
    emit statusChanged(QStringLiteral("reading your zune..."));
    readDevice();
    ZrDeviceState after;
    zr_read_state(m_dev, &after);
    const QString now = QString::fromLatin1(after.version);
    if (after.recovery) {
        finish(false, QStringLiteral("your zune came back in recovery mode"),
               QStringLiteral("The new system didn't start. Most likely the Zune's bootloader rejected a file or "
                              "couldn't read it, and cleared the system area: your music and library stay, but "
                              "the Zune's settings go back to their defaults. Rarely, if the disk itself looks "
                              "damaged, the Zune erases all of it, music included (you'd have seen 'Clearing "
                              "contents' on its screen). Restore the official firmware from here to get it going "
                              "again; your collection here is untouched."));
        return;
    }
    QStringList problems;
    if (!expectNk.isEmpty() && !now.startsWith(expectNk))
        problems << QStringLiteral("it reports firmware %1, not %2 as expected").arg(now, expectNk);
    if (expectBuild > 0) {
        const int build = fwplan::bootBuild(now.toStdString());
        if (build != expectBuild)
            problems << QStringLiteral("its bootloader reports build %1, not %2").arg(build).arg(expectBuild);
    }
    if (!problems.isEmpty()) {
        finish(false, QStringLiteral("check your zune"),
               QStringLiteral("The Zune restarted, but %1. It may have kept its old files. Your collection here "
                              "is untouched.").arg(problems.join(QStringLiteral(", and "))));
        return;
    }
    finish(true, QStringLiteral("your zune is restored"),
           QStringLiteral("It's running firmware %1. Your collection here is untouched; syncing works as before.")
               .arg(now));
}

// ---- Device (UI thread) ----

Device::Device(QObject *parent)
    : QObject(parent)
{
    // Process-wide and must be set before the first connection.
    zune_wiretap(&logTap, nullptr);
    zune_set_chatter(ZUNE_CHATTER_TALK);

    m_status = QStringLiteral("looking for your zune...");
    m_worker = new DeviceWorker;
    m_worker->moveToThread(&m_thread);

    connect(m_worker, &DeviceWorker::attached, this,
            [this](const QVariantMap &info, const QVariantList &songs, const QVariantMap &other) {
                m_info = info;
                m_songs = songs;
                m_other = other;
                const bool was = m_connected;
                m_connected = true;
                emit infoChanged();
                if (!was)
                    emit connectedChanged();
            });
    connect(m_worker, &DeviceWorker::detached, this, [this] {
        m_connected = false;
        m_info.clear();
        m_songs.clear();
        m_other.clear();
        emit infoChanged();
        emit connectedChanged();
    });
    connect(m_worker, &DeviceWorker::storageChanged, this,
            [this](double freeBytes, double capacityBytes) {
                if (m_info.value(QStringLiteral("free")).toDouble() == freeBytes)
                    return;
                m_info.insert(QStringLiteral("free"), freeBytes);
                m_info.insert(QStringLiteral("capacity"), capacityBytes);
                emit infoChanged();
            });
    connect(m_worker, &DeviceWorker::tracksDeleted, this,
            [this](const QVariantList &deletedIds, int failed) {
                QSet<uint> gone;
                for (const QVariant &v : deletedIds)
                    gone.insert(v.toUInt());
                QVariantList keep;
                for (const QVariant &v : std::as_const(m_songs))
                    if (!gone.contains(v.toMap().value(QStringLiteral("id")).toUInt()))
                        keep.append(v);
                m_songs = keep;
                m_info.insert(QStringLiteral("songCount"), int(m_songs.size()));
                emit infoChanged();
                setBusy(false);
                emit songsDeleted(int(deletedIds.size()), failed);
            });
    connect(m_worker, &DeviceWorker::mediaDeleted, this,
            [this](const QString &kind, int deleted, int failed) {
                setBusy(false);
                emit mediaDeleted(kind, deleted, failed);
            });
    connect(m_worker, &DeviceWorker::videoSent, this,
            [this](const QString &title, bool ok, const QString &message) {
                if (--m_sending <= 0) {
                    m_sending = 0;
                    setBusy(false);
                }
                emit videoSent(title, ok, message);
            });
    connect(m_worker, &DeviceWorker::songsSent, this, [this](int sent, int failed, const QString &message) {
        setBusy(false);
        emit songsSent(sent, failed, m_alreadyOn, message);
    });
    connect(m_worker, &DeviceWorker::orphansFound, this, [this](const QVariantList &songs) {
        setBusy(false);
        emit orphansFound(songs);
    });
    connect(m_worker, &DeviceWorker::albumsFixed, this, [this](int count) {
        setBusy(false);
        emit albumsFixed(count);
    });
    connect(m_worker, &DeviceWorker::playCountsRead, this, [this](const QVariantList &songs) {
        setBusy(false);
        emit playCountsRead(songs);
    });
    connect(m_worker, &DeviceWorker::mediaSent, this,
            [this](const QString &kind, int sent, int failed, int already, const QString &message) {
                setBusy(false);
                emit mediaSent(kind, sent, failed, already, message);
            });
    connect(m_worker, &DeviceWorker::tracksCopied, this,
            [this](int copied, int failed, const QString &folder) {
                setBusy(false);
                emit songsCopied(copied, failed, folder);
            });
    connect(m_worker, &DeviceWorker::renamed, this, [this](bool ok, const QString &name, const QString &error) {
        setBusy(false);
        if (ok) {
            m_info.insert(QStringLiteral("name"), name);
            emit infoChanged();
        }
        emit renameFinished(ok, name, error);
    });
    connect(m_worker, &DeviceWorker::eraseDone, this,
            [this](bool ok, const QString &title, const QString &message) {
                setBusy(false);
                emit eraseFinished(ok, title, message);
            });
    connect(m_worker, &DeviceWorker::restoreDone, this,
            [this](bool ok, const QString &title, const QString &message) {
                m_restoring = false;
                m_busy = false;
                emit busyChanged();
                emit restoreFinished(ok, title, message);
            });
    connect(m_worker, &DeviceWorker::statusChanged, this, [this](const QString &s) {
        if (s == m_status)
            return;
        m_status = s;
        emit statusChanged();
    });
}

Device::~Device()
{
    if (m_thread.isRunning()) {
        m_worker->m_quitting = true;   // stop waiting on a restore that's restarting the Zune
        QMetaObject::invokeMethod(m_worker, "shutdown", Qt::BlockingQueuedConnection);
        m_thread.quit();
        m_thread.wait();
    }
    delete m_worker;
    zune_go_dark();
}

void Device::start()
{
    m_thread.start();
    QMetaObject::invokeMethod(m_worker, "begin", Qt::QueuedConnection);
}

void Device::setBusy(bool busy)
{
    if (busy == m_busy)
        return;
    m_busy = busy;
    emit busyChanged();
}

void Device::deleteSongs(const QVariantList &songs)
{
    if (m_busy || songs.isEmpty())
        return;
    QVariantList ids;
    for (const QVariant &v : songs)
        ids.append(v.toMap().value(QStringLiteral("id")));
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, ids] { w->deleteTracks(ids); }, Qt::QueuedConnection);
}

namespace {
// Same song whatever the spelling (matches the collection's merge rule).
QString songIdentity(const QVariantMap &s)
{
    auto norm = [](const QString &x) {
        QString d = x.normalized(QString::NormalizationForm_KD).toLower();
        d.replace(QLatin1Char('&'), QStringLiteral(" and "));
        QString out;
        for (const QChar c : std::as_const(d))
            if (c.isLetterOrNumber()) out += c;
            else if (c.isSpace()) out += QLatin1Char(' ');
        out = out.simplified();
        if (out.startsWith(QLatin1String("the "))) out = out.mid(4);
        out.remove(QLatin1Char(' '));
        return out;
    };
    return norm(s.value(QStringLiteral("title")).toString()) + QChar(0x1F) + norm(s.value(QStringLiteral("artist")).toString());
}
} // namespace

void Device::sendSongs(const QVariantList &songs, int alreadyOn)
{
    if (m_busy || !m_connected)
        return;
    if (songs.isEmpty()) {
        m_alreadyOn = alreadyOn;
        if (alreadyOn > 0)
            emit songsSent(0, 0, alreadyOn, QString());
        return;
    }
    QSet<QString> onZune;
    for (const QVariant &v : std::as_const(m_songs))
        onZune.insert(songIdentity(v.toMap()));
    QVariantList todo;
    QSet<QString> queued;
    for (const QVariant &v : songs) {
        const QString k = songIdentity(v.toMap());
        if (!onZune.contains(k) && !queued.contains(k)) {
            todo.append(v);
            queued.insert(k);
        }
    }
    m_alreadyOn = int(songs.size() - todo.size()) + alreadyOn;
    if (todo.isEmpty()) {
        emit songsSent(0, 0, m_alreadyOn, QString());
        return;
    }
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, todo] { w->sendSongs(todo); }, Qt::QueuedConnection);
}

void Device::deleteMedia(const QVariantList &items, const QString &kind)
{
    if (m_busy || items.isEmpty())
        return;
    QVariantList ids;
    for (const QVariant &v : items)
        ids.append(v.toMap().value(QStringLiteral("id")));
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, ids, kind] { w->deleteMedia(ids, kind); }, Qt::QueuedConnection);
}

void Device::copySongs(const QVariantList &songs, const QString &destRoot)
{
    if (m_busy || songs.isEmpty())
        return;
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, songs, destRoot] { w->copyTracks(songs, destRoot); },
                              Qt::QueuedConnection);
}

void Device::sendVideo(const QString &path, const QVariantMap &item, bool removeAfter)
{
    const QString title = item.value(QStringLiteral("title")).toString();
    if (!m_connected) {
        if (removeAfter)
            QFile::remove(path);
        emit videoSent(title, false, QStringLiteral("Plug in your Zune, then try again."));
        return;
    }
    ++m_sending;
    setBusy(true);
    // The poster first (Jellyfin's picture, as a small JPEG), then convert and send on the worker.
    auto go = [this, path, item, removeAfter](const QByteArray &poster) {
        DeviceWorker *w = m_worker;
        QMetaObject::invokeMethod(w, [w, path, item, poster, removeAfter] { w->sendVideo(path, item, poster, removeAfter); },
                                  Qt::QueuedConnection);
    };
    const QString art = item.value(QStringLiteral("art")).toString();
    if (!art.startsWith(QLatin1String("http"))) {
        // Your own videos: their poster (or a frame) is a file here.
        QByteArray jpeg;
        QImage img(art.startsWith(QLatin1String("file:")) ? QUrl(art).toLocalFile() : art);
        if (!art.isEmpty() && !img.isNull()) {
            img = img.scaled(240, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
            QBuffer buf(&jpeg);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPG", 85);
        }
        go(jpeg);
        return;
    }
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{QUrl(art)};
    req.setTransferTimeout(15000);
    QNetworkReply *reply = m_net->get(req);
    connect(reply, &QNetworkReply::finished, this, [reply, go] {
        reply->deleteLater();
        QImage img;
        QByteArray jpeg;
        if (reply->error() == QNetworkReply::NoError && img.loadFromData(reply->readAll())) {
            img = img.scaled(240, 320, Qt::KeepAspectRatio, Qt::SmoothTransformation).convertToFormat(QImage::Format_RGB32);
            QBuffer buf(&jpeg);
            buf.open(QIODevice::WriteOnly);
            img.save(&buf, "JPG", 85);
        }
        go(jpeg);
    });
}

void Device::findOrphans()
{
    if (m_busy || !m_connected)
        return;
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w] { w->findOrphans(); }, Qt::QueuedConnection);
}

void Device::fixAlbums(const QVariantList &songs)
{
    if (m_busy || !m_connected || songs.isEmpty())
        return;
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, songs] { w->fixAlbums(songs); }, Qt::QueuedConnection);
}

void Device::readPlayCounts()
{
    if (m_busy || !m_connected)
        return;
    QVariantList songs = m_songs;
    for (const QVariant &v : m_other.value(QStringLiteral("audiobooks")).toList()) {
        QVariantMap p = v.toMap();
        p.insert(QStringLiteral("kind"), QStringLiteral("audiobook"));
        songs.append(p);
    }
    if (songs.isEmpty())
        return;
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, songs] { w->readPlayCounts(songs); }, Qt::QueuedConnection);
}

void Device::sendAudiobooks(const QVariantList &parts)
{
    if (m_busy || parts.isEmpty() || !m_connected)
        return;
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, parts] { w->sendAudiobooks(parts); }, Qt::QueuedConnection);
}

void Device::sendPodcasts(const QVariantList &episodes)
{
    if (m_busy || episodes.isEmpty() || !m_connected)
        return;
    setBusy(true);
    // Each show's picture first (downloaded, or a file here), then the send on the worker.
    QHash<QString, QString> pictureOf;   // feed -> picture
    for (const QVariant &v : episodes) {
        const QVariantMap e = v.toMap();
        const QString feed = e.value(QStringLiteral("feedUrl")).toString();
        if (!pictureOf.contains(feed))
            pictureOf.insert(feed, e.value(QStringLiteral("showArt")).toString());
    }
    auto pictures = QSharedPointer<QHash<QString, QByteArray>>::create();
    auto waiting = QSharedPointer<int>::create(0);
    auto go = [this, episodes, pictures] {
        DeviceWorker *w = m_worker;
        const QHash<QString, QByteArray> art = *pictures;
        QMetaObject::invokeMethod(w, [w, episodes, art] { w->sendPodcasts(episodes, art); }, Qt::QueuedConnection);
    };
    QList<QPair<QString, QString>> fetch;   // feed, web address
    for (auto it = pictureOf.constBegin(); it != pictureOf.constEnd(); ++it) {
        const QString where = it.value();
        if (where.startsWith(QLatin1String("http"))) {
            fetch.append(qMakePair(it.key(), where));
            continue;
        }
        QFile f(where.startsWith(QLatin1String("file:")) ? QUrl(where).toLocalFile() : where);
        if (!where.isEmpty() && f.open(QIODevice::ReadOnly))
            pictures->insert(it.key(), f.readAll());
    }
    if (fetch.isEmpty()) {
        go();
        return;
    }
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    *waiting = int(fetch.size());
    for (const auto &one : std::as_const(fetch)) {
        QNetworkRequest req{QUrl(one.second)};
        req.setTransferTimeout(15000);
        QNetworkReply *reply = m_net->get(req);
        const QString feed = one.first;
        connect(reply, &QNetworkReply::finished, this, [reply, feed, pictures, waiting, go] {
            reply->deleteLater();
            if (reply->error() == QNetworkReply::NoError)
                pictures->insert(feed, reply->readAll());
            if (--*waiting == 0)
                go();
        });
    }
}

void Device::renameZune(const QString &name)
{
    const QString n = name.simplified().left(32);
    if (n.isEmpty())
        return;
    if (m_busy || !m_connected) {
        emit renameFinished(false, n, m_connected ? QStringLiteral("The Zune is busy. Wait for it to finish, then try again.")
                                                  : QStringLiteral("Plug in your Zune first."));
        return;
    }
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, n] { w->renameZune(n); }, Qt::QueuedConnection);
}

void Device::eraseZune()
{
    if (m_busy) {
        emit eraseFinished(false, QStringLiteral("the zune is busy"),
                           QStringLiteral("Wait for what it's doing to finish, then try again."));
        return;
    }
    if (!m_connected) {
        emit eraseFinished(false, QStringLiteral("plug in your zune"),
                           QStringLiteral("Connect the Zune, wait for it to show up here, then try again."));
        return;
    }
    setBusy(true);
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w] { w->eraseZune(); }, Qt::QueuedConnection);
}

void Device::restoreFirmware(const QVariantList &files, const QString &expectNk, int expectBuild)
{
    if (m_busy) {
        emit restoreFinished(false, QStringLiteral("the zune is busy"),
                             QStringLiteral("Wait for what it's doing to finish, then restore."));
        return;
    }
    if (!m_connected) {
        emit restoreFinished(false, QStringLiteral("plug in your zune"),
                             QStringLiteral("Connect the Zune, wait for it to show up here, then restore."));
        return;
    }
    m_restoring = true;
    setBusy(true);
    emit busyChanged();   // restoring changed too
    DeviceWorker *w = m_worker;
    QMetaObject::invokeMethod(w, [w, files, expectNk, expectBuild] { w->restoreFirmware(files, expectNk, expectBuild); },
                              Qt::QueuedConnection);
}

void Device::cancel()
{
    if (!m_worker || !m_busy)
        return;
    m_worker->m_cancel = true;
    // stop the file being copied right now too, not just before the next one
    if (ZuneDevice *dev = m_worker->m_live.load())
        zune_abort(dev);
    m_status = QStringLiteral("stopping...");
    emit statusChanged();
}

QString Device::libraryVersion() const
{
    return fromC(zune_dossier());
}
