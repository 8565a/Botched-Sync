// zunesync — firmware files for a Zune 30 restore. See firmware.h.
// License: GPL-3.0-or-later
#include "firmware.h"

#include "firmwareplan.h"
#include "keelcatalog.h"
#include "zunerestore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>

namespace {

const QStringList kOrder{ QStringLiteral("eboot.bin"), QStringLiteral("nk.bin"), QStringLiteral("recovery.bin") };

QVariantList toList(const std::vector<std::string> &v)
{
    QVariantList out;
    for (const std::string &s : v)
        out << QString::fromStdString(s);
    return out;
}

} // namespace

Firmware::Firmware(QObject *parent)
    : QObject(parent)
{
    m_catalog = QJsonDocument::fromJson(QByteArray(kKeelCatalog)).object().value(QStringLiteral("firmware")).toArray();
}

Firmware::~Firmware()
{
    cancel();
}

QVariantList Firmware::versions() const
{
    QVariantList out;
    for (int i = m_catalog.size() - 1; i >= 0; --i) {   // newest first
        const QJsonObject v = m_catalog.at(i).toObject();
        const QString version = v.value(QStringLiteral("version")).toString();
        const bool retail = v.value(QStringLiteral("retail")).toBool();
        QString label = version;
        if (!retail)
            label.replace(QLatin1String("-test"), QLatin1String(" test build"));
        if (version == latest())
            label += QStringLiteral(" (latest)");
        out << QVariantMap{ { QStringLiteral("version"), version },
                            { QStringLiteral("retail"), retail },
                            { QStringLiteral("label"), label } };
    }
    return out;
}

QJsonObject Firmware::entry(const QString &version) const
{
    for (const QJsonValue &v : m_catalog)
        if (v.toObject().value(QStringLiteral("version")).toString() == version)
            return v.toObject();
    return QJsonObject();
}

QString Firmware::cachePath(const QString &version, const QString &name) const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/firmware/keel/") + version + QLatin1Char('/') + name;
}

bool Firmware::cachedOk(const QString &path, qint64 size, const QByteArray &sha) const
{
    QFile f(path);
    if (f.size() != size || !f.open(QIODevice::ReadOnly))
        return false;
    QCryptographicHash h(QCryptographicHash::Sha256);
    h.addData(&f);
    return h.result().toHex() == sha;
}

void Firmware::set(const QString &state, const QString &message, double progress)
{
    m_state = state;
    m_message = message;
    m_progress = progress;
    emit changed();
}

QVariantMap Firmware::plan(const QVariantMap &request, const QVariantMap &device) const
{
    const QString version = request.value(QStringLiteral("version")).toString();
    const QJsonObject e = entry(version);
    const bool retail = e.value(QStringLiteral("retail")).toBool();
    const QString nkMode = request.value(QStringLiteral("nk"), QStringLiteral("catalog")).toString();

    fwplan::Input in;
    in.running = fwplan::runningBoot(device.value(QStringLiteral("firmware")).toString().toStdString());
    in.recoveryMode = device.value(QStringLiteral("recovery")).toBool();
    in.battery = in.recoveryMode ? -1 : device.value(QStringLiteral("battery"), -1).toInt();
    if (in.battery <= 0)
        in.battery = -1;   // not read
    auto catalogPick = [&](void) {
        fwplan::Pick p;
        p.kind = retail ? fwplan::Retail : fwplan::Test;
        p.version = version.toStdString();
        return p;
    };
    if (e.isEmpty() && nkMode != QLatin1String("custom")) {
        return QVariantMap{ { QStringLiteral("ok"), false },
                            { QStringLiteral("refusals"), QVariantList{ QStringLiteral("Pick a firmware version.") } } };
    }
    if (request.value(QStringLiteral("eboot")).toBool()) {
        in.eboot = catalogPick();
        in.eboot.ebootBuild = e.value(QStringLiteral("ebootBuild")).toInt();
    }
    if (nkMode == QLatin1String("catalog"))
        in.nk = catalogPick();
    else if (nkMode == QLatin1String("custom") && !m_customPath.isEmpty())
        in.nk.kind = fwplan::Custom;
    if (request.value(QStringLiteral("recovery")).toBool())
        in.recovery = catalogPick();

    const fwplan::Result r = fwplan::evaluate(in);
    QVariantList send;
    for (const std::string &s : r.send)
        send << QString::fromStdString(s);
    QVariantList refusals = toList(r.refusals);
    if (nkMode == QLatin1String("custom") && m_customPath.isEmpty())
        refusals.prepend(QStringLiteral("Choose your nk.bin first."));

    // What a check after the restart should find.
    const bool nkFromList = in.nk.kind == fwplan::Retail || in.nk.kind == fwplan::Test;
    const bool ebootSent = send.contains(QStringLiteral("eboot.bin"));
    QStringList what;
    for (const QVariant &n : send)
        what << (n.toString() == QLatin1String("nk.bin") && in.nk.kind == fwplan::Custom
                     ? QStringLiteral("your nk.bin") : n.toString());
    return QVariantMap{
        { QStringLiteral("ok"), refusals.isEmpty() && r.ok() },
        { QStringLiteral("send"), send },
        { QStringLiteral("refusals"), refusals },
        { QStringLiteral("confirmations"), toList(r.confirmations) },
        { QStringLiteral("notes"), toList(r.notes) },
        { QStringLiteral("expectNk"), nkFromList ? e.value(QStringLiteral("nkPrefix")).toString() : QString() },
        { QStringLiteral("expectBuild"), ebootSent ? e.value(QStringLiteral("ebootBuild")).toInt() : 0 },
        { QStringLiteral("label"), what.join(QStringLiteral(", ")) + (e.isEmpty() ? QString() : QStringLiteral(" from ") + version) },
    };
}

QString Firmware::useCustom(const QString &path)
{
    char err[256] = { 0 };
    ZrImageInfo info;
    if (zr_check_image(QFile::encodeName(path).constData(), &info, err, sizeof(err)) != 0)
        return QString::fromUtf8(err);
    m_customPath = path;
    emit changed();
    return QString();
}

void Firmware::clearCustom()
{
    m_customPath.clear();
    emit changed();
}

void Firmware::prepare(const QVariantMap &request, const QStringList &send)
{
    if (m_state == QLatin1String("working"))
        return;
    const QString version = request.value(QStringLiteral("version")).toString();
    const QJsonObject e = entry(version);
    const QJsonObject filesObj = e.value(QStringLiteral("files")).toObject();
    const bool customNk = request.value(QStringLiteral("nk")).toString() == QLatin1String("custom");

    m_jobs.clear();
    m_ready.clear();
    m_files.clear();
    m_failures.clear();
    m_order.clear();
    m_job = 0;
    m_totalBytes = m_doneBytes = 0;
    for (const QString &name : kOrder) {
        if (!send.contains(name))
            continue;
        m_order << name;
        if (name == QLatin1String("nk.bin") && customNk) {
            m_ready.insert(name, QVariantMap{ { QStringLiteral("name"), name },
                                              { QStringLiteral("path"), m_customPath },
                                              { QStringLiteral("verified"), false } });
            continue;
        }
        const QJsonObject f = filesObj.value(name).toObject();
        if (f.isEmpty()) {
            set(QStringLiteral("error"), QStringLiteral("%1 isn't in the firmware list for %2.").arg(name, version));
            return;
        }
        Job j;
        j.name = name;
        j.target = cachePath(version, name);
        j.size = qint64(f.value(QStringLiteral("size")).toDouble());
        j.sha256 = f.value(QStringLiteral("sha256")).toString().toLower().toLatin1();
        for (const QJsonValue &u : f.value(QStringLiteral("urls")).toArray())
            j.urls << u.toString();
        m_jobs << j;
        m_totalBytes += j.size;
    }
    ++m_generation;
    set(QStringLiteral("working"), QStringLiteral("getting firmware %1...").arg(version), 0);
    next();
}

void Firmware::next()
{
    while (m_job < m_jobs.size()) {
        Job &j = m_jobs[m_job];
        if (cachedOk(j.target, j.size, j.sha256)) {
            m_ready.insert(j.name, QVariantMap{ { QStringLiteral("name"), j.name },
                                                { QStringLiteral("path"), j.target },
                                                { QStringLiteral("verified"), true } });
            m_doneBytes += j.size;
            ++m_job;
            continue;
        }
        QFile::remove(j.target);   // missing or failed its check: fetch it again
        j.urlIndex = 0;
        tryUrl();
        return;
    }
    // All there, in install order.
    m_files.clear();
    for (const QString &name : std::as_const(m_order))
        m_files << m_ready.value(name);
    set(QStringLiteral("ready"), QString(), 1);
    emit prepared();
}

void Firmware::tryUrl()
{
    Job &j = m_jobs[m_job];
    if (j.urlIndex >= j.urls.size()) {
        set(QStringLiteral("error"),
            QStringLiteral("Couldn't download %1 from any of its %2 mirrors (%3). Check the internet connection "
                           "and try again.").arg(j.name).arg(j.urls.size()).arg(m_failures.join(QStringLiteral("; "))));
        return;
    }
    QDir().mkpath(QFileInfo(j.target).absolutePath());
    delete m_part;
    m_part = new QFile(j.target + QStringLiteral(".part"), this);
    if (!m_part->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        set(QStringLiteral("error"), QStringLiteral("Couldn't save firmware in %1.").arg(QFileInfo(j.target).absolutePath()));
        return;
    }
    m_hash.reset();
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{ QUrl(j.urls.at(j.urlIndex)) };
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    QNetworkReply *reply = m_net->get(req);
    m_reply = reply;
    const int gen = m_generation;
    m_message = QStringLiteral("downloading %1...").arg(j.name);
    emit changed();

    connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
        if (m_reply != reply || !m_part)
            return;
        const QByteArray chunk = reply->readAll();
        m_part->write(chunk);
        m_hash.addData(chunk);
    });
    connect(reply, &QNetworkReply::downloadProgress, this, [this, reply](qint64 got, qint64) {
        if (m_reply == reply && m_totalBytes > 0) {
            m_progress = double(m_doneBytes + got) / double(m_totalBytes);
            emit changed();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
        reply->deleteLater();
        if (m_reply == reply)
            m_reply = nullptr;
        if (gen != m_generation)
            return;   // cancelled
        Job &j = m_jobs[m_job];
        if (m_part) {
            const QByteArray rest = reply->readAll();
            m_part->write(rest);
            m_hash.addData(rest);
        }
        const QString part = m_part ? m_part->fileName() : QString();
        const qint64 got = m_part ? m_part->size() : -1;
        delete m_part;
        m_part = nullptr;
        QString why;
        if (reply->error() != QNetworkReply::NoError)
            why = reply->errorString();
        else if (got != j.size)
            why = QStringLiteral("wrong size");
        else if (m_hash.result().toHex() != j.sha256)
            why = QStringLiteral("didn't match its fingerprint");
        if (!why.isEmpty()) {
            QFile::remove(part);
            m_failures << QStringLiteral("%1: %2").arg(QUrl(j.urls.at(j.urlIndex)).host(), why);
            ++j.urlIndex;
            tryUrl();
            return;
        }
        QFile::remove(j.target);
        QFile::rename(part, j.target);
        m_ready.insert(j.name, QVariantMap{ { QStringLiteral("name"), j.name },
                                            { QStringLiteral("path"), j.target },
                                            { QStringLiteral("verified"), true } });
        m_doneBytes += j.size;
        ++m_job;
        next();
    });
}

void Firmware::cancel()
{
    ++m_generation;
    if (m_reply) {
        QNetworkReply *r = m_reply;
        m_reply = nullptr;
        r->abort();
    }
    if (m_part) {
        const QString part = m_part->fileName();
        delete m_part;
        m_part = nullptr;
        QFile::remove(part);
    }
    if (m_state == QLatin1String("working"))
        set(QStringLiteral("idle"), QString());
}

void Firmware::forgetDownloads()
{
    if (m_state == QLatin1String("working"))
        return;
    QDir(QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + QStringLiteral("/firmware")).removeRecursively();
    m_files.clear();
    set(QStringLiteral("idle"), QString());
}
