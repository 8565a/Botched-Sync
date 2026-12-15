// zunesync — video inside the app (libmpv render API).
// License: GPL-3.0-or-later
#include "mpvvideo.h"

#include <QByteArray>
#include <QLocale>
#include <QMetaObject>
#include <QOpenGLContext>
#include <QOpenGLFramebufferObject>
#include <QQuickOpenGLUtils>
#include <QQuickWindow>
#include <QSettings>
#include <QVariantMap>
#include <QUrl>

#include <mpv/client.h>
#include <mpv/render_gl.h>

namespace {

void *getProcAddress(void *, const char *name)
{
    QOpenGLContext *ctx = QOpenGLContext::currentContext();
    return ctx ? reinterpret_cast<void *>(ctx->getProcAddress(QByteArray(name))) : nullptr;
}

void onMpvEvents(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<MpvVideo *>(ctx), "processEvents", Qt::QueuedConnection);
}

void onMpvRedraw(void *ctx)
{
    QMetaObject::invokeMethod(static_cast<MpvVideo *>(ctx), "update", Qt::QueuedConnection);
}

class MpvRenderer : public QQuickFramebufferObject::Renderer
{
public:
    explicit MpvRenderer(MpvVideo *item) : m_item(item) {}

    QOpenGLFramebufferObject *createFramebufferObject(const QSize &size) override
    {
        if (!m_item->renderContext && m_item->mpv()) {
            mpv_opengl_init_params gl{&getProcAddress, nullptr};
            int advanced = 0;
            mpv_render_param params[] = {
                {MPV_RENDER_PARAM_API_TYPE, const_cast<char *>(MPV_RENDER_API_TYPE_OPENGL)},
                {MPV_RENDER_PARAM_OPENGL_INIT_PARAMS, &gl},
                {MPV_RENDER_PARAM_ADVANCED_CONTROL, &advanced},
                {MPV_RENDER_PARAM_INVALID, nullptr}};
            if (mpv_render_context_create(&m_item->renderContext, m_item->mpv(), params) >= 0) {
                mpv_render_context_set_update_callback(m_item->renderContext, &onMpvRedraw, m_item);
                QMetaObject::invokeMethod(m_item, "renderReady", Qt::QueuedConnection);
            }
        }
        return QQuickFramebufferObject::Renderer::createFramebufferObject(size);
    }

    void render() override
    {
        if (!m_item->renderContext)
            return;
        QOpenGLFramebufferObject *fbo = framebufferObject();
        mpv_opengl_fbo target{static_cast<int>(fbo->handle()), fbo->width(), fbo->height(), 0};
        int flipY = 0;
        mpv_render_param params[] = {
            {MPV_RENDER_PARAM_OPENGL_FBO, &target},
            {MPV_RENDER_PARAM_FLIP_Y, &flipY},
            {MPV_RENDER_PARAM_INVALID, nullptr}};
        mpv_render_context_render(m_item->renderContext, params);
        QQuickOpenGLUtils::resetOpenGLState();   // hand GL back to Qt Quick cleanly
    }

private:
    MpvVideo *m_item;
};

} // namespace

MpvVideo::MpvVideo(QQuickItem *parent)
    : QQuickFramebufferObject(parent)
{
    // No vertical mirroring: with FLIP_Y = 0, mpv already draws the right way up.
    m_mpv = mpv_create();
    if (!m_mpv)
        return;
    mpv_set_option_string(m_mpv, "vo", "libmpv");
    mpv_set_option_string(m_mpv, "hwdec", "auto-safe");
    mpv_set_option_string(m_mpv, "terminal", "no");
    mpv_set_option_string(m_mpv, "idle", "yes");
    mpv_set_option_string(m_mpv, "keep-open", "yes");   // stay on the last frame at the end
    // English audio first; a language picked from "audio" wins after that.
    // If the file has neither, mpv plays its default track.
    QByteArray lang = QSettings().value(QStringLiteral("playback/audioLang")).toString().toUtf8();
    lang += lang.isEmpty() ? "eng,en" : ",eng,en";
    mpv_set_option_string(m_mpv, "alang", lang.constData());
    if (mpv_initialize(m_mpv) < 0) {
        mpv_terminate_destroy(m_mpv);
        m_mpv = nullptr;
        return;
    }
    mpv_observe_property(m_mpv, 0, "time-pos", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "duration", MPV_FORMAT_DOUBLE);
    mpv_observe_property(m_mpv, 0, "pause", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "eof-reached", MPV_FORMAT_FLAG);
    mpv_observe_property(m_mpv, 0, "track-list", MPV_FORMAT_NODE);
    mpv_observe_property(m_mpv, 0, "aid", MPV_FORMAT_STRING);
    mpv_set_wakeup_callback(m_mpv, &onMpvEvents, this);
}

MpvVideo::~MpvVideo()
{
    if (renderContext)
        mpv_render_context_free(renderContext);
    if (m_mpv) {
        mpv_set_wakeup_callback(m_mpv, nullptr, nullptr);
        mpv_terminate_destroy(m_mpv);
    }
}

QQuickFramebufferObject::Renderer *MpvVideo::createRenderer() const
{
    return new MpvRenderer(const_cast<MpvVideo *>(this));
}

void MpvVideo::renderReady()
{
    if (m_pendingLoad)
        load();
}

void MpvVideo::setSource(const QString &url)
{
    m_source = url;
    emit sourceChanged();
    if (renderContext)
        load();
    else
        m_pendingLoad = true;   // video output needs the render context first
    update();
}

void MpvVideo::load()
{
    m_pendingLoad = false;
    if (!m_mpv || m_source.isEmpty())
        return;
    const QUrl u(m_source);
    const QByteArray target = u.isLocalFile() ? u.toLocalFile().toUtf8() : m_source.toUtf8();
    // Resume: mpv's "start" applies to the file loaded next.
    const QByteArray start = m_startAt > 1000 ? QByteArray::number(m_startAt / 1000.0, 'f', 1) : QByteArray("none");
    mpv_set_property_string(m_mpv, "start", start.constData());
    m_startAt = 0;
    const char *cmd[] = {"loadfile", target.constData(), "replace", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void MpvVideo::play()
{
    if (m_mpv)
        mpv_set_property_string(m_mpv, "pause", "no");
}

void MpvVideo::pause()
{
    if (m_mpv)
        mpv_set_property_string(m_mpv, "pause", "yes");
}

void MpvVideo::stop()
{
    m_pendingLoad = false;
    if (!m_mpv)
        return;
    const char *cmd[] = {"stop", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void MpvVideo::setPosition(double ms)
{
    if (!m_mpv || !m_loaded)
        return;
    const QByteArray secs = QByteArray::number(ms / 1000.0, 'f', 3);
    const char *cmd[] = {"seek", secs.constData(), "absolute", nullptr};
    mpv_command_async(m_mpv, 0, cmd);
}

void MpvVideo::setSpeed(double speed)
{
    if (!m_mpv)
        return;
    double x = speed;
    mpv_set_property(m_mpv, "speed", MPV_FORMAT_DOUBLE, &x);
}

void MpvVideo::setVolume(double v)
{
    m_volume = qBound(0.0, v, 100.0);
    if (m_mpv) {
        double x = m_volume;
        mpv_set_property(m_mpv, "volume", MPV_FORMAT_DOUBLE, &x);
    }
    emit volumeChanged();
}

void MpvVideo::setMuted(bool m)
{
    m_muted = m;
    if (m_mpv)
        mpv_set_property_string(m_mpv, "mute", m ? "yes" : "no");
    emit volumeChanged();
}

void MpvVideo::setAudioTrack(int id)
{
    if (!m_mpv)
        return;
    const QByteArray v = QByteArray::number(id);
    mpv_set_property_string(m_mpv, "aid", v.constData());
    for (const QVariant &t : std::as_const(m_audioTracks)) {
        const QVariantMap m = t.toMap();
        if (m.value(QStringLiteral("id")).toInt() == id && !m.value(QStringLiteral("lang")).toString().isEmpty()) {
            const QString lang = m.value(QStringLiteral("lang")).toString();
            QSettings().setValue(QStringLiteral("playback/audioLang"), lang);
            const QByteArray l = lang.toUtf8() + ",eng,en";
            mpv_set_property_string(m_mpv, "alang", l.constData());
        }
    }
}

namespace {
const mpv_node *nodeValue(const mpv_node &map, const char *key)
{
    if (map.format != MPV_FORMAT_NODE_MAP)
        return nullptr;
    for (int i = 0; i < map.u.list->num; ++i)
        if (qstrcmp(map.u.list->keys[i], key) == 0)
            return &map.u.list->values[i];
    return nullptr;
}
QString nodeString(const mpv_node &map, const char *key)
{
    const mpv_node *n = nodeValue(map, key);
    return n && n->format == MPV_FORMAT_STRING ? QString::fromUtf8(n->u.string) : QString();
}
qint64 nodeInt(const mpv_node &map, const char *key)
{
    const mpv_node *n = nodeValue(map, key);
    return n && n->format == MPV_FORMAT_INT64 ? n->u.int64 : 0;
}

// "eng" -> "English" where Qt knows the language.
QString languageName(const QString &code)
{
    if (code.isEmpty())
        return QString();
    const QLocale::Language l = QLocale::codeToLanguage(code, QLocale::AnyLanguageCode);
    return l == QLocale::AnyLanguage ? code : QLocale::languageToString(l);
}
} // namespace

void MpvVideo::processEvents()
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
                m_position = prop->format == MPV_FORMAT_DOUBLE ? *static_cast<double *>(prop->data) * 1000.0 : 0;
                emit positionChanged();
            } else if (name == "duration") {
                m_duration = prop->format == MPV_FORMAT_DOUBLE ? *static_cast<double *>(prop->data) * 1000.0 : 0;
                emit durationChanged();
            } else if (name == "pause" && prop->format == MPV_FORMAT_FLAG) {
                m_paused = *static_cast<int *>(prop->data) != 0;
                emit playingChanged();
            } else if (name == "track-list" && prop->format == MPV_FORMAT_NODE) {
                const auto *list = static_cast<mpv_node *>(prop->data);
                QVariantList tracks;
                if (list->format == MPV_FORMAT_NODE_ARRAY) {
                    for (int i = 0; i < list->u.list->num; ++i) {
                        const mpv_node &t = list->u.list->values[i];
                        if (nodeString(t, "type") != QLatin1String("audio"))
                            continue;
                        const QString lang = nodeString(t, "lang");
                        const QString title = nodeString(t, "title");
                        const QString codec = nodeString(t, "codec");
                        const qint64 channels = nodeInt(t, "demux-channel-count");
                        QStringList parts;
                        if (!lang.isEmpty())
                            parts << languageName(lang);
                        if (!title.isEmpty() && !parts.contains(title))
                            parts << title;
                        QStringList detail;
                        if (!codec.isEmpty())
                            detail << codec.toUpper();
                        if (channels > 0)
                            detail << (channels == 6 ? QStringLiteral("5.1") : channels == 8 ? QStringLiteral("7.1")
                                       : channels == 2 ? QStringLiteral("stereo") : QStringLiteral("%1 ch").arg(channels));
                        QString label = parts.isEmpty() ? QStringLiteral("Track %1").arg(tracks.size() + 1)
                                                        : parts.join(QStringLiteral(" · "));
                        if (!detail.isEmpty())
                            label += QStringLiteral("  (") + detail.join(QLatin1Char(' ')) + QLatin1Char(')');
                        QVariantMap m;
                        m.insert(QStringLiteral("id"), static_cast<int>(nodeInt(t, "id")));
                        m.insert(QStringLiteral("label"), label);
                        m.insert(QStringLiteral("lang"), lang);
                        tracks.append(m);
                    }
                }
                m_audioTracks = tracks;
                emit tracksChanged();
            } else if (name == "aid") {
                m_audioTrack = prop->format == MPV_FORMAT_STRING
                    ? QByteArray(*static_cast<char **>(prop->data)).toInt() : 0;   // "no" -> 0
                emit tracksChanged();
            } else if (name == "eof-reached" && prop->format == MPV_FORMAT_FLAG
                       && *static_cast<int *>(prop->data) != 0) {
                emit endOfMedia();
            }
            break;
        }
        case MPV_EVENT_FILE_LOADED:
            m_loaded = true;
            emit playingChanged();
            break;
        case MPV_EVENT_END_FILE: {
            const auto *end = static_cast<mpv_event_end_file *>(event->data);
            m_loaded = false;
            emit playingChanged();
            if (end->reason == MPV_END_FILE_REASON_ERROR)
                emit failed(QString::fromUtf8(mpv_error_string(end->error)));
            break;
        }
        default:
            break;
        }
    }
}
