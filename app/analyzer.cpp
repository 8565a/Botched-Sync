// zunesync — Smart DJ audio analysis.
// License: GPL-3.0-or-later
#include "analyzer.h"

#include "library.h"

#include <QDir>
#include <QFile>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QRandomGenerator>
#include <QSaveFile>
#include <QStandardPaths>
#include <QThread>

#include <algorithm>
#include <cmath>
#include <complex>
#include <vector>

extern "C" {
#include <libavcodec/avcodec.h>
#include <libavformat/avformat.h>
#include <libavutil/samplefmt.h>
}

namespace {

const double kPi = 3.14159265358979323846;
const int kVersion = 1;
const int kFrame = 2048;            // FFT size
const int kHop = 1024;
const int kBands = 20;              // mel bands
const double kSeconds = 45.0;       // how much of each song to listen to
const int kDims = 8 + kBands;       // see analyzeFile() for the layout

// Feature weights for "sounds alike": tempo, then the 28 measured values.
float weightFor(int embedDim)
{
    if (embedDim == 0) return 1.2f;              // tempo
    static const float w[8] = {
        0.4f,   // pulse (how strong the beat is)
        1.0f,   // loudness
        0.4f,   // dynamics
        1.0f,   // brightness
        0.3f,   // brightness variation
        0.6f,   // rolloff
        0.5f,   // noisiness (flatness)
        0.9f};  // busyness (spectral flux)
    const int i = embedDim - 1;
    return i < 8 ? w[i] : 0.12f;                 // timbre bands
}

QString dataFile()
{
    const QString dir = QStandardPaths::writableLocation(QStandardPaths::AppDataLocation);
    QDir().mkpath(dir);
    return dir + QStringLiteral("/analysis.json");
}

void fft(std::vector<std::complex<float>> &a)
{
    const size_t n = a.size();
    for (size_t i = 1, j = 0; i < n; ++i) {
        size_t bit = n >> 1;
        for (; j & bit; bit >>= 1)
            j ^= bit;
        j ^= bit;
        if (i < j)
            std::swap(a[i], a[j]);
    }
    for (size_t len = 2; len <= n; len <<= 1) {
        const float ang = float(-2.0 * kPi / double(len));
        const std::complex<float> wl(std::cos(ang), std::sin(ang));
        for (size_t i = 0; i < n; i += len) {
            std::complex<float> w(1.0f, 0.0f);
            for (size_t j = 0; j < len / 2; ++j) {
                const std::complex<float> u = a[i + j];
                const std::complex<float> v = a[i + j + len / 2] * w;
                a[i + j] = u + v;
                a[i + j + len / 2] = u - v;
                w *= wl;
            }
        }
    }
}

// Mixes any decoded frame down to mono floats.
void appendMono(const AVFrame *fr, int channels, std::vector<float> &out)
{
    const int n = fr->nb_samples;
    const int ch = std::max(1, channels);
    const auto fmt = AVSampleFormat(fr->format);
    const bool planar = av_sample_fmt_is_planar(fmt);
    for (int i = 0; i < n; ++i) {
        double sum = 0;
        for (int c = 0; c < ch; ++c) {
            const uint8_t *base = planar ? fr->extended_data[c] : fr->extended_data[0];
            const int idx = planar ? i : i * ch + c;
            switch (av_get_packed_sample_fmt(fmt)) {
            case AV_SAMPLE_FMT_FLT: sum += reinterpret_cast<const float *>(base)[idx]; break;
            case AV_SAMPLE_FMT_DBL: sum += reinterpret_cast<const double *>(base)[idx]; break;
            case AV_SAMPLE_FMT_S16: sum += reinterpret_cast<const int16_t *>(base)[idx] / 32768.0; break;
            case AV_SAMPLE_FMT_S32: sum += reinterpret_cast<const int32_t *>(base)[idx] / 2147483648.0; break;
            case AV_SAMPLE_FMT_U8:  sum += (reinterpret_cast<const uint8_t *>(base)[idx] - 128) / 128.0; break;
            default: break;
            }
        }
        out.push_back(float(sum / ch));
    }
}

// Decodes ~45 s from about a third of the way in, then measures it.
// Result layout: [0] pulse, [1] loudness dB, [2] loudness spread, [3] brightness kHz,
// [4] brightness spread, [5] rolloff kHz, [6] flatness, [7] flux, [8..27] timbre shape.
bool analyzeFile(const QString &path, float &bpmOut, QVector<float> &out)
{
    const QByteArray native = QFile::encodeName(path);
    AVFormatContext *fmt = nullptr;
    if (avformat_open_input(&fmt, native.constData(), nullptr, nullptr) < 0)
        return false;
    bool ok = false;
    AVCodecContext *cc = nullptr;
    AVPacket *pkt = nullptr;
    AVFrame *fr = nullptr;
    std::vector<float> mono;
    int rate = 0;

    do {
        if (avformat_find_stream_info(fmt, nullptr) < 0)
            break;
        const int si = av_find_best_stream(fmt, AVMEDIA_TYPE_AUDIO, -1, -1, nullptr, 0);
        if (si < 0)
            break;
        const AVStream *st = fmt->streams[si];
        const AVCodec *codec = avcodec_find_decoder(st->codecpar->codec_id);
        if (!codec)
            break;
        cc = avcodec_alloc_context3(codec);
        if (!cc || avcodec_parameters_to_context(cc, st->codecpar) < 0 || avcodec_open2(cc, codec, nullptr) < 0)
            break;
        rate = cc->sample_rate;
        if (rate <= 0)
            break;

        const double duration = fmt->duration > 0 ? double(fmt->duration) / AV_TIME_BASE : 0;
        if (duration > 90) {
            av_seek_frame(fmt, -1, int64_t(duration * 0.3 * AV_TIME_BASE), AVSEEK_FLAG_BACKWARD);
            avcodec_flush_buffers(cc);
        }
        pkt = av_packet_alloc();
        fr = av_frame_alloc();
        const size_t want = size_t(rate * kSeconds);
        mono.reserve(want + 8192);
        while (mono.size() < want && av_read_frame(fmt, pkt) >= 0) {
            if (pkt->stream_index == si && avcodec_send_packet(cc, pkt) >= 0) {
                while (avcodec_receive_frame(cc, fr) >= 0)
                    appendMono(fr, cc->ch_layout.nb_channels, mono);
            }
            av_packet_unref(pkt);
        }
        ok = mono.size() >= size_t(rate * 5);   // need at least 5 seconds
    } while (false);

    av_frame_free(&fr);
    av_packet_free(&pkt);
    avcodec_free_context(&cc);
    avformat_close_input(&fmt);
    if (!ok)
        return false;

    // ---- measure ----
    const int bins = kFrame / 2;
    std::vector<float> window(kFrame);
    for (int i = 0; i < kFrame; ++i)
        window[i] = float(0.5 - 0.5 * std::cos(2.0 * kPi * i / (kFrame - 1)));

    // Mel filterbank, 60 Hz to 11 kHz (or the file's limit).
    auto mel = [](double f) { return 2595.0 * std::log10(1.0 + f / 700.0); };
    auto hz = [](double m) { return 700.0 * (std::pow(10.0, m / 2595.0) - 1.0); };
    const double top = std::min(11000.0, rate / 2.0 - 1.0);
    std::vector<double> edges(kBands + 2);
    for (int b = 0; b < kBands + 2; ++b)
        edges[b] = hz(mel(60.0) + (mel(top) - mel(60.0)) * b / (kBands + 1));
    std::vector<std::vector<float>> filters(kBands, std::vector<float>(bins, 0.0f));
    for (int b = 0; b < kBands; ++b) {
        for (int k = 0; k < bins; ++k) {
            const double f = double(k) * rate / kFrame;
            if (f > edges[b] && f < edges[b + 1])
                filters[b][k] = float((f - edges[b]) / (edges[b + 1] - edges[b]));
            else if (f >= edges[b + 1] && f < edges[b + 2])
                filters[b][k] = float((edges[b + 2] - f) / (edges[b + 2] - edges[b + 1]));
        }
    }

    std::vector<std::complex<float>> buf(kFrame);
    std::vector<float> power(bins);
    std::vector<double> prevMel(kBands, 0.0), melSum(kBands, 0.0);
    std::vector<double> loud, bright, flux;
    double rolloffSum = 0, flatSum = 0;
    int voiced = 0;
    bool first = true;

    for (size_t start = 0; start + kFrame <= mono.size(); start += kHop) {
        double energy = 0;
        for (int i = 0; i < kFrame; ++i) {
            const float s = mono[start + i];
            energy += double(s) * s;
            buf[i] = std::complex<float>(s * window[i], 0.0f);
        }
        const double rmsDb = 10.0 * std::log10(energy / kFrame + 1e-12);
        fft(buf);
        double total = 0, weighted = 0, logSum = 0;
        for (int k = 0; k < bins; ++k) {
            power[k] = std::norm(buf[k]);
            total += power[k];
            weighted += power[k] * (double(k) * rate / kFrame);
            logSum += std::log(power[k] + 1e-12);
        }
        std::vector<double> m(kBands);
        double fx = 0;
        for (int b = 0; b < kBands; ++b) {
            double e = 0;
            for (int k = 0; k < bins; ++k)
                e += filters[b][k] * power[k];
            m[b] = std::log10(e + 1e-10);
            if (!first)
                fx += std::max(0.0, m[b] - prevMel[b]);
        }
        prevMel = m;
        flux.push_back(first ? 0.0 : fx);
        first = false;

        if (rmsDb < -60.0)
            continue;   // near silence: skip for the spectral measures
        ++voiced;
        loud.push_back(rmsDb);
        bright.push_back(total > 0 ? weighted / total / 1000.0 : 0.0);
        double cum = 0;
        int roll = bins - 1;
        for (int k = 0; k < bins; ++k) {
            cum += power[k];
            if (cum >= 0.85 * total) { roll = k; break; }
        }
        rolloffSum += double(roll) * rate / kFrame / 1000.0;
        flatSum += std::exp(logSum / bins) / (total / bins + 1e-12);
        for (int b = 0; b < kBands; ++b)
            melSum[b] += m[b];
    }
    if (voiced < 50)
        return false;

    auto mean = [](const std::vector<double> &x) {
        double s = 0; for (double v : x) s += v; return x.empty() ? 0.0 : s / double(x.size());
    };
    auto spread = [&](const std::vector<double> &x) {
        const double mu = mean(x); double s = 0;
        for (double v : x) s += (v - mu) * (v - mu);
        return x.size() > 1 ? std::sqrt(s / double(x.size() - 1)) : 0.0;
    };

    // Tempo: autocorrelation of the onset (flux) curve, 60-200 BPM.
    const double fps = double(rate) / kHop;
    std::vector<double> f = flux;
    const double fmu = mean(f);
    for (double &v : f) v -= fmu;
    double ac0 = 0;
    for (double v : f) ac0 += v * v;
    int bestLag = 0;
    double best = 0;
    const int minLag = std::max(1, int(fps * 60.0 / 200.0));
    const int maxLag = int(fps * 60.0 / 60.0);
    for (int lag = minLag; lag <= maxLag && lag < int(f.size()); ++lag) {
        double s = 0;
        for (size_t i = lag; i < f.size(); ++i)
            s += f[i] * f[i - lag];
        // Gently prefer tempos near 120 BPM, as people do.
        const double bpm = 60.0 * fps / lag;
        const double prior = std::exp(-0.5 * std::pow(std::log2(bpm / 120.0) / 0.9, 2));
        if (s * prior > best) { best = s * prior; bestLag = lag; }
    }
    bpmOut = bestLag > 0 ? float(60.0 * fps / bestLag) : 120.0f;

    out.resize(kDims);
    out[0] = float(ac0 > 0 && bestLag > 0 ? best / ac0 : 0.0);
    out[1] = float(mean(loud));
    out[2] = float(spread(loud));
    out[3] = float(mean(bright));
    out[4] = float(spread(bright));
    out[5] = float(rolloffSum / voiced);
    out[6] = float(flatSum / voiced);
    out[7] = float(mean(flux));
    double melMu = 0;
    for (int b = 0; b < kBands; ++b)
        melMu += melSum[b] / voiced;
    melMu /= kBands;
    for (int b = 0; b < kBands; ++b)
        out[8 + b] = float(melSum[b] / voiced - melMu);   // shape, not volume
    return true;
}

} // namespace

Analyzer::Analyzer(Library *library, QObject *parent)
    : QObject(parent)
    , m_library(library)
{
    // Leave cores free for playback and the interface.
    m_pool.setMaxThreadCount(std::max(1, QThread::idealThreadCount() / 2));
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(3000);
    connect(&m_debounce, &QTimer::timeout, this, &Analyzer::queueNew);
    connect(library, &Library::changed, this, [this] { m_debounce.start(); });
}

Analyzer::~Analyzer()
{
    m_stop = true;
    m_pool.clear();
    m_pool.waitForDone();
    save();
}

void Analyzer::start()
{
    load();
    m_debounce.start();
}

int Analyzer::analyzedCount() const
{
    int n = 0;
    for (const Item &it : m_items)
        if (!it.v.isEmpty())
            ++n;
    return n;
}

bool Analyzer::has(const QString &path) const
{
    const auto it = m_items.constFind(path);
    return it != m_items.constEnd() && !it->v.isEmpty();
}

void Analyzer::queueNew()
{
    if (m_library->scanning()) {
        m_debounce.start();     // wait until the collection has finished loading
        return;
    }
    const QVector<QPair<QString, qint64>> stamps = m_library->trackStamps();
    QSet<QString> present;
    int added = 0;
    for (const auto &s : stamps) {
        present.insert(s.first);
        const auto it = m_items.constFind(s.first);
        if ((it != m_items.constEnd() && it->mtime == s.second) || m_pending.contains(s.first))
            continue;
        m_pending.insert(s.first);
        ++added;
        const QString path = s.first;
        const qint64 mtime = s.second;
        m_pool.start([this, path, mtime] {
            if (m_stop)
                return;
            QThread::currentThread()->setPriority(QThread::LowestPriority);
            float bpm = 0;
            QVector<float> v;
            if (!analyzeFile(path, bpm, v))
                v.clear();
            QMetaObject::invokeMethod(this, [this, path, mtime, bpm, v] { onResult(path, mtime, bpm, v); },
                                      Qt::QueuedConnection);
        });
    }
    // Forget songs that are no longer in the collection.
    bool removed = false;
    for (auto it = m_items.begin(); it != m_items.end();) {
        if (!present.contains(it.key())) { it = m_items.erase(it); removed = true; }
        else ++it;
    }
    if (removed) {
        m_spaceDirty = m_mixesDirty = true;
        ++m_revision;
        emit mixesChanged();
    }
    if (added > 0) {
        if (!running()) { m_done = 0; m_total = 0; }
        m_total += added;
        emit progressChanged();
    }
}

void Analyzer::onResult(const QString &path, qint64 mtime, float bpm, const QVector<float> &v)
{
    m_pending.remove(path);
    Item it;
    it.mtime = mtime;
    it.bpm = bpm;
    it.v = v;
    m_items.insert(path, it);
    ++m_done;
    m_spaceDirty = m_mixesDirty = true;
    if (++m_sinceSave >= 200 || !running()) {
        m_sinceSave = 0;
        save();
    }
    emit progressChanged();
    if (!running() || m_done % 250 == 0) {   // refresh mixes now and then, and at the end
        ++m_revision;
        emit mixesChanged();
    }
}

// ---- similarity ----

void Analyzer::prepareSpace()
{
    if (!m_spaceDirty)
        return;
    const int dims = kDims + 1;
    QVector<double> sum(dims, 0.0), sq(dims, 0.0);
    int n = 0;
    for (const Item &it : m_items) {
        if (it.v.size() != kDims)
            continue;
        ++n;
        for (int d = 0; d < dims; ++d) {
            const double x = d == 0 ? std::log2(std::max(1.0f, it.bpm)) : it.v[d - 1];
            sum[d] += x;
            sq[d] += x * x;
        }
    }
    m_mean = QVector<float>(dims, 0.0f);
    m_std = QVector<float>(dims, 1.0f);
    if (n > 1) {
        for (int d = 0; d < dims; ++d) {
            const double mu = sum[d] / n;
            m_mean[d] = float(mu);
            m_std[d] = float(std::max(1e-6, std::sqrt(std::max(0.0, sq[d] / n - mu * mu))));
        }
    }
    m_spaceDirty = false;
}

QVector<float> Analyzer::embed(const Item &it) const
{
    QVector<float> e(kDims + 1);
    for (int d = 0; d <= kDims; ++d) {
        const double x = d == 0 ? std::log2(std::max(1.0f, it.bpm)) : it.v[d - 1];
        e[d] = float((x - m_mean[d]) / m_std[d] * std::sqrt(weightFor(d)));
    }
    return e;
}

static float dist2(const QVector<float> &a, const QVector<float> &b)
{
    float s = 0;
    for (int i = 0; i < a.size(); ++i) {
        const float d = a[i] - b[i];
        s += d * d;
    }
    return s;
}

QVariantList Analyzer::similar(const QString &path, int count)
{
    const auto seedIt = m_items.constFind(path);
    if (seedIt == m_items.constEnd() || seedIt->v.size() != kDims)
        return {};
    prepareSpace();
    const QVector<float> seed = embed(*seedIt);
    QString seedArtist, seedGenre, seedTitle;
    m_library->trackInfo(path, seedTitle, seedArtist, seedGenre);

    struct Cand { float d; QString path; };
    QVector<Cand> cands;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        if (it.key() == path || it->v.size() != kDims)
            continue;
        QString t, a, g;
        if (!m_library->trackInfo(it.key(), t, a, g))
            continue;
        if (t.compare(seedTitle, Qt::CaseInsensitive) == 0 && a.compare(seedArtist, Qt::CaseInsensitive) == 0)
            continue;   // the same song again (a duplicate copy)
        float d = dist2(seed, embed(*it));
        if (!seedGenre.isEmpty() && g.compare(seedGenre, Qt::CaseInsensitive) == 0)
            d *= 0.8f;  // same genre nudges it closer
        cands.push_back({d, it.key()});
    }
    std::sort(cands.begin(), cands.end(), [](const Cand &x, const Cand &y) { return x.d < y.d; });

    QStringList picked{path};
    QHash<QString, int> perArtist;
    perArtist[seedArtist.toLower()] = 1;
    for (const Cand &c : cands) {
        if (picked.size() >= count)
            break;
        QString t, a, g;
        m_library->trackInfo(c.path, t, a, g);
        int &n = perArtist[a.toLower()];
        if (n >= 3)
            continue;   // keep it varied
        ++n;
        picked << c.path;
    }
    return m_library->songsForPaths(picked);
}

// ---- automatic mixes (k-means over the sound) ----

void Analyzer::buildMixes()
{
    if (!m_mixesDirty)
        return;
    m_mixesDirty = false;
    m_mixes.clear();
    prepareSpace();

    QStringList paths;
    QVector<QVector<float>> points;
    QVector<float> bpms, energy;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        if (it->v.size() != kDims)
            continue;
        QString t, a, g;
        if (!m_library->trackInfo(it.key(), t, a, g))
            continue;
        paths << it.key();
        points << embed(*it);
        bpms << it->bpm;
        // loudness + busyness, as z-scores
        energy << float(((it->v[1] - m_mean[2]) / m_std[2] + (it->v[7] - m_mean[8]) / m_std[8]) / 2.0);
    }
    const int n = int(points.size());
    if (n < 40)
        return;   // not enough analyzed yet
    const int k = std::clamp(n / 250, 4, 10);

    // k-means++ start, fixed seed so mixes stay stable between runs.
    QRandomGenerator rng(42);
    QVector<QVector<float>> centers;
    centers << points[int(rng.bounded(n))];
    QVector<float> nearest(n, 1e30f);
    while (centers.size() < k) {
        double total = 0;
        for (int i = 0; i < n; ++i) {
            nearest[i] = std::min(nearest[i], dist2(points[i], centers.last()));
            total += nearest[i];
        }
        double r = rng.generateDouble() * total;
        int pick = 0;
        for (; pick < n - 1; ++pick) {
            r -= nearest[pick];
            if (r <= 0) break;
        }
        centers << points[pick];
    }
    QVector<int> label(n, 0);
    for (int iter = 0; iter < 15; ++iter) {
        bool moved = false;
        for (int i = 0; i < n; ++i) {
            int best = 0;
            float bd = dist2(points[i], centers[0]);
            for (int c = 1; c < k; ++c) {
                const float d = dist2(points[i], centers[c]);
                if (d < bd) { bd = d; best = c; }
            }
            if (label[i] != best) { label[i] = best; moved = true; }
        }
        for (int c = 0; c < k; ++c) {
            QVector<float> sum(kDims + 1, 0.0f);
            int count = 0;
            for (int i = 0; i < n; ++i)
                if (label[i] == c) {
                    for (int d = 0; d <= kDims; ++d) sum[d] += points[i][d];
                    ++count;
                }
            if (count > 0) {
                for (float &v : sum) v /= count;
                centers[c] = sum;
            }
        }
        if (!moved && iter > 0)
            break;
    }

    // Name each mix by its feel and its most common genre.
    QHash<QString, int> nameUses;
    for (int c = 0; c < k; ++c) {
        QVector<int> members;
        for (int i = 0; i < n; ++i)
            if (label[i] == c) members << i;
        if (members.size() < 10)
            continue;
        QVector<float> clusterBpm;
        double e = 0;
        QHash<QString, int> genres;
        for (int i : members) {
            clusterBpm << bpms[i];
            e += energy[i];
            QString t, a, g;
            m_library->trackInfo(paths[i], t, a, g);
            if (!g.isEmpty() && g.compare(QLatin1String("Unknown"), Qt::CaseInsensitive) != 0)
                ++genres[g];
        }
        std::sort(clusterBpm.begin(), clusterBpm.end());
        const float medianBpm = clusterBpm[clusterBpm.size() / 2];
        e /= members.size();
        const bool fast = medianBpm >= 118.0f;
        const bool lively = e > 0.15;
        const QString mood = fast ? (lively ? QStringLiteral("Upbeat") : QStringLiteral("Breezy"))
                                  : (lively ? QStringLiteral("Heavy") : QStringLiteral("Mellow"));
        QString genre = QStringLiteral("Mix");
        int bestCount = 0;
        for (auto g = genres.cbegin(); g != genres.cend(); ++g)
            if (g.value() > bestCount) { bestCount = g.value(); genre = g.key(); }
        QString name = mood + QLatin1Char(' ') + genre;
        const int uses = ++nameUses[name];
        if (uses > 1)
            name += QLatin1Char(' ') + QString::number(uses);

        // Songs closest to the mix's center first, at most 4 per artist.
        std::sort(members.begin(), members.end(), [&](int x, int y) {
            return dist2(points[x], centers[c]) < dist2(points[y], centers[c]);
        });
        Mix mix;
        mix.name = name;
        QHash<QString, int> perArtist;
        for (int i : members) {
            if (mix.paths.size() >= 60)
                break;
            QString t, a, g;
            m_library->trackInfo(paths[i], t, a, g);
            int &cnt = perArtist[a.toLower()];
            if (cnt >= 4)
                continue;
            ++cnt;
            mix.paths << paths[i];
        }
        m_mixes << mix;
    }
    std::sort(m_mixes.begin(), m_mixes.end(), [](const Mix &a, const Mix &b) { return a.name < b.name; });
}

QVariantList Analyzer::mixes()
{
    buildMixes();
    QVariantList out;
    for (int i = 0; i < m_mixes.size(); ++i) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), m_mixes[i].name);
        m.insert(QStringLiteral("count"), int(m_mixes[i].paths.size()));
        m.insert(QStringLiteral("index"), i);
        out.append(m);
    }
    return out;
}

QVariantList Analyzer::mixSongs(int index)
{
    buildMixes();
    if (index < 0 || index >= m_mixes.size())
        return {};
    return m_library->songsForPaths(m_mixes[index].paths);
}

// ---- storage ----

void Analyzer::load()
{
    QFile f(dataFile());
    if (!f.open(QIODevice::ReadOnly))
        return;
    const QJsonObject root = QJsonDocument::fromJson(f.readAll()).object();
    if (root.value(QStringLiteral("version")).toInt() != kVersion)
        return;
    const QJsonObject items = root.value(QStringLiteral("items")).toObject();
    for (auto it = items.begin(); it != items.end(); ++it) {
        const QJsonObject o = it.value().toObject();
        Item item;
        item.mtime = qint64(o.value(QStringLiteral("m")).toDouble());
        item.bpm = float(o.value(QStringLiteral("b")).toDouble());
        for (const QJsonValue &x : o.value(QStringLiteral("v")).toArray())
            item.v << float(x.toDouble());
        if (!item.v.isEmpty() && item.v.size() != kDims)
            continue;
        m_items.insert(it.key(), item);
    }
}

void Analyzer::save() const
{
    QJsonObject items;
    for (auto it = m_items.cbegin(); it != m_items.cend(); ++it) {
        QJsonObject o;
        o.insert(QStringLiteral("m"), double(it->mtime));
        o.insert(QStringLiteral("b"), double(it->bpm));
        QJsonArray v;
        for (float x : it->v)
            v.append(std::round(double(x) * 10000.0) / 10000.0);
        o.insert(QStringLiteral("v"), v);
        items.insert(it.key(), o);
    }
    QJsonObject root;
    root.insert(QStringLiteral("version"), kVersion);
    root.insert(QStringLiteral("items"), items);
    QSaveFile f(dataFile());
    if (!f.open(QIODevice::WriteOnly))
        return;
    f.write(QJsonDocument(root).toJson(QJsonDocument::Compact));
    f.commit();
}
