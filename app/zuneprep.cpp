#include "zuneprep.h"
#include "library.h"

#include <QCryptographicHash>
#include <QDateTime>
#include <QDir>
#include <QDirIterator>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QVariantMap>
#include <QSet>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>

ZunePrep::ZunePrep(Library *library, QObject *parent)
    : QObject(parent), m_library(library)
{
    m_enabled = QSettings().value(QStringLiteral("zune/prepareAudiobooks"), true).toBool();
    connect(m_library, &Library::changed, this, [this] {
        // wait for the collection to settle (a scan sends several of these)
        QTimer::singleShot(3000, this, &ZunePrep::collectionChanged);
    });
}

ZunePrep::~ZunePrep()
{
    if (m_proc) {
        m_proc->disconnect(this);
        m_proc->kill();
        m_proc->waitForFinished(2000);
        QFile::remove(m_currentOut + QStringLiteral(".part.mp3"));
        QDir dir(cacheDir());
        for (const QString &f : dir.entryList({QFileInfo(m_currentOut).completeBaseName() + QStringLiteral(".part.c*.mp3")}, QDir::Files))
            dir.remove(f);
    }
}

void ZunePrep::setEnabled(bool on)
{
    if (on == m_enabled)
        return;
    m_enabled = on;
    QSettings().setValue(QStringLiteral("zune/prepareAudiobooks"), on);
    if (on) {
        collectionChanged();
    } else {
        m_todo.clear();
        if (m_proc)
            m_proc->kill();   // finished() tidies up
        m_status.clear();
    }
    emit changed();
}

QString ZunePrep::cacheDir() const
{
    return QStandardPaths::writableLocation(QStandardPaths::CacheLocation) + QStringLiteral("/zune-ready");
}

QString ZunePrep::keyFor(const QString &path) const
{
    const QFileInfo fi(path);
    // "v2|": files ready from before chapters were split get made again.
    const QByteArray id = (QStringLiteral("v2|") + path + QLatin1Char('|') + QString::number(fi.size()) + QLatin1Char('|')
                           + QString::number(fi.lastModified().toMSecsSinceEpoch())).toUtf8();
    return QString::fromLatin1(QCryptographicHash::hash(id, QCryptographicHash::Sha1).toHex());
}

QString ZunePrep::readyFile(const QString &path) const
{
    if (path.isEmpty())
        return QString();
    const QString f = cacheDir() + QLatin1Char('/') + keyFor(path) + QStringLiteral(".mp3");
    return QFile::exists(f) ? f : QString();
}

QVariantList ZunePrep::readyParts(const QString &path) const
{
    QVariantList out;
    if (path.isEmpty())
        return out;
    const QString base = cacheDir() + QLatin1Char('/') + keyFor(path);
    QFile list(base + QStringLiteral(".chapters.json"));
    if (list.open(QIODevice::ReadOnly)) {
        const QJsonArray arr = QJsonDocument::fromJson(list.readAll()).array();
        for (const QJsonValue &v : arr) {
            const QJsonObject o = v.toObject();
            const QString file = cacheDir() + QLatin1Char('/') + o.value(QStringLiteral("file")).toString();
            if (!QFile::exists(file))
                return QVariantList();   // something's missing: not ready
            QVariantMap m;
            m.insert(QStringLiteral("ready"), file);
            m.insert(QStringLiteral("title"), o.value(QStringLiteral("title")).toString());
            m.insert(QStringLiteral("ms"), o.value(QStringLiteral("ms")).toDouble());
            out.append(m);
        }
        return out;
    }
    const QString whole = readyFile(path);
    if (!whole.isEmpty()) {
        QVariantMap m;
        m.insert(QStringLiteral("ready"), whole);
        m.insert(QStringLiteral("title"), QString());
        m.insert(QStringLiteral("ms"), 0.0);
        out.append(m);
    }
    return out;
}

int ZunePrep::ready() const
{
    int n = 0;
    for (const QString &p : m_files)
        if (!readyParts(p).isEmpty())
            ++n;
    return n;
}

double ZunePrep::cacheBytes() const
{
    double total = 0;
    QDirIterator it(cacheDir(), {QStringLiteral("*.mp3"), QStringLiteral("*.json")}, QDir::Files);
    while (it.hasNext())
        total += double(QFileInfo(it.next()).size());
    return total;
}

void ZunePrep::clear()
{
    m_todo.clear();
    if (m_proc)
        m_proc->kill();
    QDir(cacheDir()).removeRecursively();
    emit changed();
    if (m_enabled)
        QTimer::singleShot(500, this, &ZunePrep::collectionChanged);
}

void ZunePrep::collectionChanged()
{
    m_files = m_library->audiobookFiles();
    tidy();
    if (m_enabled) {
        m_todo.clear();
        for (const QString &p : std::as_const(m_files))
            if (readyParts(p).isEmpty() && m_failed.value(p) < 2 && p != m_current)
                m_todo.append(p);
        startNext();
    }
    emit changed();
}

void ZunePrep::tidy()
{
    QSet<QString> keep;   // keys still in the collection (a file and its chapters share one)
    for (const QString &p : std::as_const(m_files))
        keep.insert(keyFor(p));
    QDir dir(cacheDir());
    for (const QString &f : dir.entryList({QStringLiteral("*.mp3"), QStringLiteral("*.json")}, QDir::Files)) {
        if (f.contains(QLatin1String(".part")) && m_proc)
            continue;   // being made now
        if (!keep.contains(f.section(QLatin1Char('.'), 0, 0)))
            dir.remove(f);
    }
}

void ZunePrep::startNext()
{
    if (m_proc || !m_enabled)
        return;
    while (!m_todo.isEmpty() && (!QFile::exists(m_todo.first()) || !readyParts(m_todo.first()).isEmpty()))
        m_todo.removeFirst();
    if (m_todo.isEmpty()) {
        m_status.clear();
        emit changed();
        return;
    }
    m_current = m_todo.takeFirst();
    QDir().mkpath(cacheDir());
    m_currentOut = cacheDir() + QLatin1Char('/') + keyFor(m_current) + QStringLiteral(".mp3");

    QString ffmpeg = qEnvironmentVariable("ZUNE_FFMPEG");
    if (ffmpeg.isEmpty())
        ffmpeg = QStringLiteral("ffmpeg");
    const bool isMp3 = QFileInfo(m_current).suffix().compare(QLatin1String("mp3"), Qt::CaseInsensitive) == 0;

    // Chapters? (ffprobe is quick: it only reads the file's header)
    m_currentChapters.clear();
    {
        QString ffprobe = qEnvironmentVariable("ZUNE_FFPROBE");
        if (ffprobe.isEmpty())
            ffprobe = QStringLiteral("ffprobe");
        QProcess probe;
        probe.start(ffprobe, {QStringLiteral("-v"), QStringLiteral("error"), QStringLiteral("-show_chapters"),
                              QStringLiteral("-of"), QStringLiteral("json"), m_current});
        if (probe.waitForFinished(15000) && probe.exitCode() == 0) {
            const QJsonArray chapters = QJsonDocument::fromJson(probe.readAllStandardOutput())
                                            .object().value(QStringLiteral("chapters")).toArray();
            for (const QJsonValue &v : chapters) {
                const QJsonObject c = v.toObject();
                const double start = c.value(QStringLiteral("start_time")).toString().toDouble();
                const double end = c.value(QStringLiteral("end_time")).toString().toDouble();
                if (end - start < 1.0)
                    continue;   // markers with no length
                QVariantMap m;
                m.insert(QStringLiteral("title"), c.value(QStringLiteral("tags")).toObject().value(QStringLiteral("title")).toString());
                m.insert(QStringLiteral("start"), start);
                m.insert(QStringLiteral("ms"), (end - start) * 1000.0);
                m_currentChapters.append(m);
            }
        } else {
            probe.kill();
        }
        if (m_currentChapters.size() < 2)
            m_currentChapters.clear();
    }
    const bool split = !m_currentChapters.isEmpty();
    // Only the sound; tags are set when it's sent, so none are kept here. ID3v2.3 is what the Zune reads.
    QStringList args{QStringLiteral("-nostdin"), QStringLiteral("-hide_banner"), QStringLiteral("-loglevel"), QStringLiteral("error"),
                     QStringLiteral("-y"), QStringLiteral("-i"), m_current,
                     QStringLiteral("-map"), QStringLiteral("0:a:0"), QStringLiteral("-map_metadata"), QStringLiteral("-1"),
                     QStringLiteral("-map_chapters"), QStringLiteral("-1")};
    if (isMp3)
        args << QStringLiteral("-c:a") << QStringLiteral("copy");
    else   // speech: 96 kbps MP3 sounds the same as the original and stays small
        args << QStringLiteral("-c:a") << QStringLiteral("libmp3lame") << QStringLiteral("-b:a") << QStringLiteral("96k")
             << QStringLiteral("-ar") << QStringLiteral("44100");
    if (split) {
        // one file per chapter: <key>.part.c001.mp3, ...
        QStringList times;
        for (int i = 1; i < m_currentChapters.size(); ++i)
            times << QString::number(m_currentChapters.at(i).toMap().value(QStringLiteral("start")).toDouble(), 'f', 3);
        args << QStringLiteral("-f") << QStringLiteral("segment") << QStringLiteral("-segment_format") << QStringLiteral("mp3")
             << QStringLiteral("-segment_format_options") << QStringLiteral("id3v2_version=3")
             << QStringLiteral("-segment_times") << times.join(QLatin1Char(','))
             << QStringLiteral("-reset_timestamps") << QStringLiteral("1")
             << m_currentOut.chopped(4) + QStringLiteral(".part.c%03d.mp3");
    } else {
        args << QStringLiteral("-id3v2_version") << QStringLiteral("3") << QStringLiteral("-f") << QStringLiteral("mp3")
             << m_currentOut + QStringLiteral(".part.mp3");
    }

    m_proc = new QProcess(this);
    m_proc->setProcessChannelMode(QProcess::MergedChannels);
#ifndef Q_OS_WIN
    // low priority, so it doesn't get in the way of anything else
    if (!QStandardPaths::findExecutable(QStringLiteral("nice")).isEmpty()) {
        args.prepend(ffmpeg);
        args.prepend(QStringLiteral("19"));
        args.prepend(QStringLiteral("-n"));
        ffmpeg = QStringLiteral("nice");
    }
#endif
    connect(m_proc, &QProcess::finished, this, &ZunePrep::finished);
    connect(m_proc, &QProcess::errorOccurred, this, [this](QProcess::ProcessError e) {
        if (e == QProcess::FailedToStart)
            finished(-1, QProcess::CrashExit);
    });
    const int done = ready();
    m_status = QStringLiteral("getting audiobooks ready for the zune: %1 of %2 (%3)")
                   .arg(done + 1).arg(m_files.size()).arg(QFileInfo(m_current).completeBaseName());
    emit changed();
    m_proc->start(ffmpeg, args);
}

void ZunePrep::finished(int exitCode, QProcess::ExitStatus status)
{
    if (!m_proc)
        return;
    QProcess *p = m_proc;
    m_proc = nullptr;
    p->deleteLater();
    const bool ok = status == QProcess::NormalExit && exitCode == 0;
    if (!m_currentChapters.isEmpty()) {
        // chapters: rename each piece, then write the list that says they're ready
        const QString base = m_currentOut.chopped(4);   // .../<key>
        const QString key = QFileInfo(base).fileName();
        QJsonArray list;
        bool all = ok;
        for (int i = 0; i < m_currentChapters.size(); ++i) {
            const QString num = QString::asprintf("%03d", i);
            const QString part = base + QStringLiteral(".part.c") + num + QStringLiteral(".mp3");
            const QString done = base + QStringLiteral(".c") + num + QStringLiteral(".mp3");
            if (all && QFileInfo(part).size() > 0) {
                QFile::remove(done);
                QFile::rename(part, done);
                const QVariantMap c = m_currentChapters.at(i).toMap();
                QJsonObject o;
                o.insert(QStringLiteral("file"), key + QStringLiteral(".c") + num + QStringLiteral(".mp3"));
                o.insert(QStringLiteral("title"), c.value(QStringLiteral("title")).toString());
                o.insert(QStringLiteral("ms"), c.value(QStringLiteral("ms")).toDouble());
                list.append(o);
            } else {
                all = false;
                QFile::remove(part);
            }
        }
        if (all) {
            QFile f(base + QStringLiteral(".chapters.json"));
            if (f.open(QIODevice::WriteOnly))
                f.write(QJsonDocument(list).toJson(QJsonDocument::Compact));
        } else {
            for (int i = 0; i < m_currentChapters.size(); ++i)
                QFile::remove(base + QStringLiteral(".c") + QString::asprintf("%03d", i) + QStringLiteral(".mp3"));
            if (m_enabled)
                m_failed[m_current] += 1;
        }
        m_currentChapters.clear();
    } else {
        const QString part = m_currentOut + QStringLiteral(".part.mp3");
        if (ok && QFileInfo(part).size() > 0) {
            QFile::remove(m_currentOut);
            QFile::rename(part, m_currentOut);
        } else {
            QFile::remove(part);
            if (m_enabled)
                m_failed[m_current] += 1;
        }
    }
    m_current.clear();
    emit changed();
    startNext();
}
