// zunesync — video inside the app: libmpv drawing into a Qt Quick item
// through mpv's OpenGL render API. Used from QML as MpvVideo (import
// BotchedSync 1.0). Same control names as the audio Player.
// License: GPL-3.0-or-later
#pragma once

#include <QQuickFramebufferObject>
#include <QString>
#include <QVariantList>

struct mpv_handle;
struct mpv_render_context;

class MpvVideo : public QQuickFramebufferObject
{
    Q_OBJECT
    Q_PROPERTY(QString source READ source WRITE setSource NOTIFY sourceChanged)
    Q_PROPERTY(double position READ position NOTIFY positionChanged)   // ms
    Q_PROPERTY(double duration READ duration NOTIFY durationChanged)   // ms
    Q_PROPERTY(bool playing READ playing NOTIFY playingChanged)
    Q_PROPERTY(double volume READ volume WRITE setVolume NOTIFY volumeChanged)   // 0..100
    Q_PROPERTY(bool muted READ muted WRITE setMuted NOTIFY volumeChanged)
    // Audio tracks in the file: [{ id, label, lang }]; audioTrack = the playing id (0 = none).
    Q_PROPERTY(QVariantList audioTracks READ audioTracks NOTIFY tracksChanged)
    Q_PROPERTY(int audioTrack READ audioTrack NOTIFY tracksChanged)

public:
    explicit MpvVideo(QQuickItem *parent = nullptr);
    ~MpvVideo() override;
    Renderer *createRenderer() const override;

    QString source() const { return m_source; }
    void setSource(const QString &url);
    double position() const { return m_position; }
    double duration() const { return m_duration; }
    bool playing() const { return m_loaded && !m_paused; }
    double volume() const { return m_volume; }
    void setVolume(double v);
    bool muted() const { return m_muted; }
    void setMuted(bool m);

    Q_INVOKABLE void play();
    Q_INVOKABLE void pause();
    Q_INVOKABLE void stop();
    Q_INVOKABLE void setPosition(double ms);
    // Playback speed (1 = normal). The watch party nudges it a little to stay in step.
    Q_INVOKABLE void setSpeed(double speed);
    QVariantList audioTracks() const { return m_audioTracks; }
    int audioTrack() const { return m_audioTrack; }
    Q_INVOKABLE void setAudioTrack(int id);   // also remembers its language for next time
    // Where the next file starts (ms); used once, then back to the beginning.
    Q_INVOKABLE void setStartAt(double ms) { m_startAt = ms; }

    // Used by the renderer (render thread).
    mpv_handle *mpv() const { return m_mpv; }
    mpv_render_context *renderContext = nullptr;

signals:
    void sourceChanged();
    void positionChanged();
    void durationChanged();
    void playingChanged();
    void volumeChanged();
    void tracksChanged();
    void endOfMedia();
    void failed(const QString &message);

public slots:
    void renderReady();      // render context exists: load anything waiting

private slots:
    void processEvents();

private:
    void load();

    mpv_handle *m_mpv = nullptr;
    QString m_source;
    bool m_pendingLoad = false;
    double m_position = 0, m_duration = 0, m_volume = 80;
    bool m_loaded = false, m_paused = true, m_muted = false;
    QVariantList m_audioTracks;
    double m_startAt = 0;
    int m_audioTrack = 0;
};
