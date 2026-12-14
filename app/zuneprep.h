// Gets audiobooks ready for the Zune ahead of time, so sending one only copies
// files: each part becomes a Zune-ready MP3 (anything else converted, MP3s
// copied with tags the Zune reads), kept in the cache folder until the book
// leaves your collection. A file with chapters (most .m4b books) is split into
// one MP3 per chapter, so the Zune's next button goes to the next chapter.
// One file at a time, at low priority.
#pragma once

#include <QHash>
#include <QObject>
#include <QProcess>
#include <QStringList>
#include <QVariantList>

class Library;

class ZunePrep : public QObject
{
    Q_OBJECT
    // On by default; QSettings zune/prepareAudiobooks.
    Q_PROPERTY(bool enabled READ enabled WRITE setEnabled NOTIFY changed)
    Q_PROPERTY(int ready READ ready NOTIFY changed)        // parts ready now
    Q_PROPERTY(int total READ total NOTIFY changed)        // audiobook parts in the collection
    Q_PROPERTY(QString status READ status NOTIFY changed)  // what it's doing, or ""
    Q_PROPERTY(double cacheBytes READ cacheBytes NOTIFY changed)

public:
    explicit ZunePrep(Library *library, QObject *parent = nullptr);
    ~ZunePrep() override;

    bool enabled() const { return m_enabled; }
    void setEnabled(bool on);
    int ready() const;
    int total() const { return int(m_files.size()); }
    QString status() const { return m_status; }
    double cacheBytes() const;

    // The Zune-ready copy of a file, or "" when it isn't ready yet (or was split by chapter).
    Q_INVOKABLE QString readyFile(const QString &path) const;
    // What goes on the Zune for a file: [{ ready (file), title (chapter title, or ""), ms }]
    // one per chapter, or one for the whole file; empty when it isn't ready yet.
    Q_INVOKABLE QVariantList readyParts(const QString &path) const;
    // Delete every prepared file (they're made again if it's on).
    Q_INVOKABLE void clear();

signals:
    void changed();

private:
    void collectionChanged();
    void startNext();
    void finished(int exitCode, QProcess::ExitStatus status);
    QString cacheDir() const;
    QString keyFor(const QString &path) const;   // path + size + modified time
    void tidy();                                 // drop prepared files whose book is gone

    Library *m_library;
    bool m_enabled = true;
    QStringList m_files;          // audiobook parts in the collection
    QStringList m_todo;
    QProcess *m_proc = nullptr;
    QString m_current, m_currentOut;
    QVariantList m_currentChapters;   // [{ title, ms }] of the file being split
    QHash<QString, int> m_failed; // path -> tries (gives up after 2)
    QString m_status;
};
