// zunesync — Smart DJ: listens to each song (45 s from the middle) and
// measures tempo, loudness, brightness and timbre, so it can find songs that
// sound alike and group the collection into automatic mixes.
// Decoding uses the FFmpeg libraries the app already links; results are
// cached in ~/.local/share/zunesync/zunesync/analysis.json.
// License: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QObject>
#include <QSet>
#include <QThreadPool>
#include <QTimer>
#include <QVariantList>
#include <QVector>

#include <atomic>

class Library;

class Analyzer : public QObject
{
    Q_OBJECT
    Q_PROPERTY(int done READ done NOTIFY progressChanged)
    Q_PROPERTY(int total READ total NOTIFY progressChanged)
    Q_PROPERTY(bool running READ running NOTIFY progressChanged)
    Q_PROPERTY(int analyzedCount READ analyzedCount NOTIFY progressChanged)
    Q_PROPERTY(int revision READ revision NOTIFY mixesChanged)

public:
    explicit Analyzer(Library *library, QObject *parent = nullptr);
    ~Analyzer() override;
    void start();

    int done() const { return m_done; }
    int total() const { return m_total; }
    bool running() const { return m_done < m_total; }
    int analyzedCount() const;
    int revision() const { return m_revision; }

    // Has this song been listened to yet?
    Q_INVOKABLE bool has(const QString &path) const;
    // Songs that sound like this one (seed first), at most 3 per artist.
    Q_INVOKABLE QVariantList similar(const QString &path, int count);
    // Automatic mixes: [{ name, count }]
    Q_INVOKABLE QVariantList mixes();
    Q_INVOKABLE QVariantList mixSongs(int index);

signals:
    void progressChanged();
    void mixesChanged();

private:
    struct Item {
        qint64 mtime = 0;
        float bpm = 0;
        QVector<float> v;   // empty = couldn't be analyzed
    };
    struct Mix {
        QString name;
        QStringList paths;
    };

    void queueNew();
    void onResult(const QString &path, qint64 mtime, float bpm, const QVector<float> &v);
    void load();
    void save() const;
    void prepareSpace();                       // normalization over the collection
    QVector<float> embed(const Item &it) const;
    void buildMixes();

    Library *m_library;
    QHash<QString, Item> m_items;
    QSet<QString> m_pending;
    QThreadPool m_pool;
    std::atomic<bool> m_stop{false};
    QTimer m_debounce;
    int m_done = 0, m_total = 0, m_sinceSave = 0;

    bool m_spaceDirty = true;
    QVector<float> m_mean, m_std;
    bool m_mixesDirty = true;
    QVector<Mix> m_mixes;
    int m_revision = 0;
};
