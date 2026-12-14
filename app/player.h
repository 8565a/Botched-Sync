// zunesync — audio playback through libmpv (the engine behind mpv).
// Replaces Qt Multimedia, whose FFmpeg audio path crackled on PipeWire.
// Same names the QML used before: source, play(), pause(), position,
// duration, setPosition(), plus playing and endOfMedia().
// License: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariantList>
#include <QString>

struct mpv_handle;

class Player : public QObject
{
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)   // ms
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)   // ms
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged) // 0..100
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    // Chapters in the playing file (audiobooks, some podcasts): [{ title, ms }],
    // and which one is playing (-1 = none). Next/previous step through them.
    Q_PROPERTY(QVariantList chapters READ chapters NOTIFY chaptersChanged)
    Q_PROPERTY(int chapter READ chapter NOTIFY chapterChanged)

public:
    explicit Player(QObject *parent = nullptr);
    ~Player() override;

    QString source() const { return m_source; }
    void setSource(const QString &url);
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool playing() const { return m_loaded && !m_paused; }
    double volume() const { return m_volume; }
    void setVolume(double volume);
    bool muted() const { return m_muted; }
    void setMuted(bool muted);

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void setPosition(double ms);
    QVariantList chapters() const { return m_chapters; }
    int chapter() const { return m_chapter; }

signals:
    void sourceChanged();
    void positionChanged();
    void durationChanged();
    void playingChanged();
    void volumeChanged();
    void endOfMedia();
    void chaptersChanged();
    void chapterChanged();
    void failed(const QString &message);

private slots:
    void processEvents();

private:
    mpv_handle *m_mpv = nullptr;
    QString m_source;
    double m_position = 0;
    double m_duration = 0;
    double m_volume = 80;
    bool m_loaded = false;
    QVariantList m_chapters;
    int m_chapter = -1;
    void readChapters();
    double m_pendingSeek = -1;   // ms; a seek asked for before the file finished loading
    bool m_paused = true;
    bool m_muted = false;
};
