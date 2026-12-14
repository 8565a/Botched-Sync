// zunesync — audio playback through libmpv.
// License: GPL-3.0-or-later
#include "player.h"

#include <QByteArray>
#include <QMetaObject>
#include <QSettings>
#include <QUrl>
#include <QVariantMap>

#include <mpv/client.h>

namespace {

// mpv calls this from its own thread; hop to the UI thread to read events.
void wakeup(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<Player *>(ctx), "processEvents", Qt::QueuedConnection);
}

} // namespace

Player::Player(QObject *parent)
    : QObject(parent)
{
    QSettings s;   // volume and mute are remembered between sessions
    m_volume = qBound(0.0, s.value(QStringLiteral("playback/volume"), 80.0).toDouble(), 100.0);
    m_muted = s.value(QStringLiteral("playback/muted"), false).toBool();

    m_mpv = mpv_create();
    if (!m_mpv)
        return;
    mpv_set_option_string(m_mpv, "vid", "no");            // audio only
    mpv_set_option_string(m_mpv, "audio-display", "no");  // ignore cover art streams
    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "idle", "yes");
    mpv_set_option_string(m_mpv, "keep-open", "no");
    mpv_set_option_string(m_mpv, "volume", QByteArray::number(m_volume, 'f', 0).constData());
    mpv_set_option_string(m_mpv, "mute", m_muted ? "yes" : "no");
    if (mpv_initialize(m_mpv) < 0) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }
    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "chapter", MPV_FORMAT_INT64);
    mpv_set_wakeup_callback(m_mpv, &wakeup, this);
}

Player::~Player()
{
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
    }
}

void Player::setSource(const QString &url)
{
    m_source = url;
    m_pendingSeek = -1;
    m_loaded = false;          // until mpv says the new file is loaded (seeks wait for it)
    emit sourceChanged();
    emit playingChanged();
    if (!m_mpv)
        return;
    const QUrl u(url);
    const QByteArray target = u.isLocalFile() ? u.toLocalFile().toUtf8() : url.toUtf8();
    const char *cmd[] = {"loadfile", target.constData(), "replace", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void Player::play()
{
    if (m_mpv)
        mpv_set_property_string(m_mpv, "pause", "no");
}

void Player::pause()
{
    if (m_mpv)
        mpv_set_property_string(m_mpv, "pause", "yes");
}

void Player::stop()
{
    if (!m_mpv)
        return;
    const char *cmd[] = {"stop", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void Player::setPosition(double ms)
{
    if (!m_mpv)
        return;
    if (!m_loaded) {           // still loading (e.g. a chapter picked on another episode)
        m_pendingSeek = ms;
        return;
    }
    const QByteArray secs = QByteArray::number(ms / 1000.0, 'f', 3);
    const char *cmd[] = {"seek", secs.constData(), "absolute", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void Player::setMuted(bool muted)
{
    if (muted == m_muted)
        return;
    m_muted = muted;
    if (m_mpv)
        mpv_set_property_string(m_mpv, "mute", muted ? "yes" : "no");
    QSettings().setValue(QStringLiteral("playback/muted"), muted);
    emit volumeChanged();
}

void Player::setVolume(double volume)
{
    volume = qBound(0.0, volume, 100.0);
    if (volume == m_volume)
        return;
    m_volume = volume;
    QSettings().setValue(QStringLiteral("playback/volume"), volume);
    if (m_mpv) {
        double v = m_volume;
        mpv_set_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &v);
    }
    emit volumeChanged();
}

void Player::readChapters()
{
    QVariantList list;
    mpv_node node;
    if (mpv_get_property(m_mpv, "chapter-list", MPV_FORMAT_NODE, &node) >= 0) {
        if (node.format == MPV_FORMAT_NODE_ARRAY && node.u.list) {
            for (int i = 0; i < node.u.list->num; ++i) {
                const mpv_node &c = node.u.list->values[i];
                if (c.format != MPV_FORMAT_NODE_MAP || !c.u.list)
                    continue;
                QString title;
                double ms = 0;
                for (int k = 0; k < c.u.list->num; ++k) {
                    const QByteArray key(c.u.list->keys[k]);
                    const mpv_node &v = c.u.list->values[k];
                    if (key == "title" && v.format == MPV_FORMAT_STRING)
                        title = QString::fromUtf8(v.u.string);
                    else if (key == "time" && v.format == MPV_FORMAT_DOUBLE)
                        ms = v.u.double_ * 1000.0;
                }
                QVariantMap m;
                m.insert(QStringLiteral("title"), title.isEmpty() ? QStringLiteral("Chapter %1").arg(i + 1) : title);
                m.insert(QStringLiteral("ms"), ms);
                list.append(m);
            }
        }
        mpv_free_node_contents(&node);
    }
    m_chapters = list;
    emit chaptersChanged();
}

void Player::processEvents()
{
    if (!m_mpv)
        return;
    for (;;) {
        mpv_event *event = mpv_wait_event(m_mpv, 0);
        if (event->event_id == MPV_EVENT_NONE)
            break;

        switch (event->event_id) {
        case MPV_EVENT_PROPERTY_CHANGE: {
            const auto *prop = static_cast<mpv_event_property *>(event->data);
            const QByteArray name(prop->name);
            if (name == "time-pos") {
                const double v = prop->format == MPV_FORMAT_DOUBLE ? *static_cast<double *>(prop->data) * 1000.0 : 0;
                if (v != m_position) {
                    m_position = v;
                    emit positionChanged();
                }
            } else if (name == "duration") {
                const double v = prop->format == MPV_FORMAT_DOUBLE ? *static_cast<double *>(prop->data) * 1000.0 : 0;
                if (v != m_duration) {
                    m_duration = v;
                    emit durationChanged();
                }
            } else if (name == "chapter") {
                const int c = prop->format == MPV_FORMAT_INT64 ? int(*static_cast<int64_t *>(prop->data)) : -1;
                if (c != m_chapter) {
                    m_chapter = c;
                    emit chapterChanged();
                }
            } else if (name == "pause" && prop->format == MPV_FORMAT_FLAG) {
                const bool paused = *static_cast<int *>(prop->data) != 0;
                if (paused != m_paused) {
                    m_paused = paused;
                    emit playingChanged();
                }
            }
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            m_loaded = true;
            emit playingChanged();
            readChapters();
            if (m_pendingSeek >= 0) {
                const double ms = m_pendingSeek;
                m_pendingSeek = -1;
                setPosition(ms);
            }
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<mpv_event_end_file *>(event->data);
            m_loaded = false;
            if (!m_chapters.isEmpty()) {
                m_chapters.clear();
                emit chaptersChanged();
            }
            m_position = 0;
            emit positionChanged();
            emit playingChanged();
            if (end->reason == MPV_END_FILE_REASON_EOF)
                emit endOfMedia();
            else if (end->reason == MPV_END_FILE_REASON_ERROR)
                emit failed(QString::fromUtf8(mpv_error_string(end->error)));
            break;
        }
        default:
            break;
        }
    }
}
