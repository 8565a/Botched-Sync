// zunesync — firmware files for a Zune restore. See firmware.h.
// License: GPL-3.0-or-later
#include "firmware.h"

#include "cabfiles.h"
#include "firmwarecatalog.h"
#include "firmwareplan.h"
#include "zunerestore.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QStandardPaths>
#include <QtConcurrent/QtConcurrent>

namespace {

const QStringList kOrder{ QStringLiteral("eboot.bin"), QStringLiteral("nk.bin"), QStringLiteral("recovery.bin") };

QVariantList toList(const std::vector<std::string> &v)
{
    QVariantList out;
    for (const std::string &s : v)
        out << QString::fromStdString(s);
    return out;
}

std::vector<int> ints(const QJsonValue &v)
{
    std::vector<int> out;
    for (const QJsonValue &x : v.toArray())
        out.push_back(x.toInt());
    return out;
}

} // namespace

Firmware::Firmware(QObject *parent)
    : QObject(parent)
{
    m_catalog = QJsonDocument::fromJson(QByteArray(kFirmwareCatalog)).object().value(QStringLiteral("models")).toObject();
    connect(&m_unpack, &QFutureWatcher<QString>::finished, this, [this] {
        if (m_state != QLatin1String("working"))
            return;   // cancelled meanwhile
        const QString problem = m_unpack.result();
        if (!problem.isEmpty()) {
            set(QStringLiteral("error"), QStringLiteral("Couldn't take the firmware out of its package: %1.").arg(problem));
            return;
        }
        // Every file taken out must match the list.
        for (int i = m_job; i < m_jobs.size(); ++i) {
            const Job &j = m_jobs.at(i);
            if (!cachedOk(j.target, j.size, j.sha256)) {
                QFile::remove(j.target);
                set(QStringLiteral("error"), QStringLiteral("%1 from the firmware package doesn't match the firmware "
                                                            "list, so it wasn't used.").arg(j.name));
                return;
            }
        }
        while (m_job < m_jobs.size())
            markReady(m_jobs.at(m_job++));
        next();
    });
}

Firmware::~Firmware()
{
    cancel();
    m_unpack.waitForFinished();
}

void Firmware::setModel(const QString &model)
{
    if (model == m_model || !m_catalog.contains(model) || m_state == QLatin1String("working"))
        return;
    m_model = model;
    m_files.clear();
    m_state = QStringLiteral("idle");
    m_message.clear();
    emit changed();
}

QJsonObject Firmware::modelEntry() const
{
    return m_catalog.value(m_model).toObject();
}

QString Firmware::modelName() const
{
    return modelEntry().value(QStringLiteral("name")).toString();
}

bool Firmware::hasTestBuilds() const
{
    for (const QJsonValue &v : modelEntry().value(QStringLiteral("firmware")).toArray())
        if (!v.toObject().value(QStringLiteral("retail")).toBool())
            return true;
    return false;
}

QVariantList Firmware::versions() const
{
    const QJsonArray list = modelEntry().value(QStringLiteral("firmware")).toArray();
    QVariantList out;
    for (int i = list.size() - 1; i >= 0; --i) {   // newest first
        const QJsonObject v = list.at(i).toObject();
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
    for (const QJsonValue &v : modelEntry().value(QStringLiteral("firmware")).toArray())
        if (v.toObject().value(QStringLiteral("version")).toString() == version)
            return v.toObject();
    return QJsonObject();
}

QString Firmware::cachePath(const QString &version, const QString &name) const
{
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation)
           + QStringLiteral("/firmware/") + m_model + QLatin1Char('/') + version + QLatin1Char('/') + name;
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
    const QJsonObject me = modelEntry();

    fwplan::Builds builds;
    builds.retail = ints(me.value(QStringLiteral("retailBuilds")));
    builds.test = ints(me.value(QStringLiteral("testBuilds")));
    builds.ambiguous = ints(me.value(QStringLiteral("ambiguousBuilds")));

    fwplan::Input in;
    in.running = fwplan::runningBoot(device.value(QStringLiteral("firmware")).toString().toStdString(), builds);
    in.recoveryMode = device.value(QStringLiteral("recovery")).toBool();
    in.battery = in.recoveryMode ? -1 : device.value(QStringLiteral("battery"), -1).toInt();
    if (in.battery <= 0)
        in.battery = -1;   // not read
    auto catalogPick = [&]() {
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
        { QStringLiteral("label"), what.join(QStringLiteral(", "))
                                   + (e.isEmpty() ? QString() : QStringLiteral(" from ") + modelName() + QLatin1Char(' ') + version) },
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
    m_version = request.value(QStringLiteral("version")).toString();
    const QJsonObject e = entry(m_version);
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
            set(QStringLiteral("error"), QStringLiteral("%1 isn't in the firmware list for %2.").arg(name, m_version));
            return;
        }
        Job j;
        j.name = name;
        j.inPackage = f.value(QStringLiteral("inPackage")).toString(name);
        j.target = cachePath(m_version, name);
        j.size = qint64(f.value(QStringLiteral("size")).toDouble());
        j.sha256 = f.value(QStringLiteral("sha256")).toString().toLower().toLatin1();
        for (const QJsonValue &u : f.value(QStringLiteral("urls")).toArray())
            j.urls << u.toString();
        m_jobs << j;
        m_totalBytes += j.size;
    }
    ++m_generation;
    set(QStringLiteral("working"), QStringLiteral("getting %1 firmware %2...").arg(modelName(), m_version), 0);
    next();
}

void Firmware::markReady(const Job &j)
{
    m_ready.insert(j.name, QVariantMap{ { QStringLiteral("name"), j.name },
                                        { QStringLiteral("path"), j.target },
                                        { QStringLiteral("verified"), true } });
}

void Firmware::next()
{
    while (m_job < m_jobs.size()) {
        const Job j = m_jobs.at(m_job);
        if (cachedOk(j.target, j.size, j.sha256)) {
            markReady(j);
            m_doneBytes += j.size;
            ++m_job;
            continue;
        }
        QFile::remove(j.target);   // missing or failed its check: get it again
        if (j.urls.isEmpty()) {
            viaPackage();
            return;
        }
        Fetch f;
        f.urls = j.urls;
        f.size = j.size;
        f.sha256 = j.sha256;
        f.target = j.target;
        f.label = j.name;
        f.done = [this](bool ok) {
            if (!ok) {   // no direct download worked: try the package
                viaPackage();
                return;
            }
            const Job &done = m_jobs.at(m_job);
            markReady(done);
            m_doneBytes += done.size;
            ++m_job;
            next();
        };
        fetch(f);
        return;
    }
    // All there, in install order.
    m_files.clear();
    for (const QString &name : std::as_const(m_order))
        m_files << m_ready.value(name);
    set(QStringLiteral("ready"), QString(), 1);
    emit prepared();
}

void Firmware::viaPackage()
{
    const QJsonObject pkg = entry(m_version).value(QStringLiteral("package")).toObject();
    QStringList urls;
    for (const QJsonValue &u : pkg.value(QStringLiteral("urls")).toArray())
        urls << u.toString();
    if (urls.isEmpty()) {
        set(QStringLiteral("error"),
            QStringLiteral("Couldn't download %1 (%2). Check the internet connection and try again.")
                .arg(m_jobs.at(m_job).name, m_failures.join(QStringLiteral("; "))));
        return;
    }
    const QString pkgPath = cachePath(m_version, QStringLiteral("package.cab"));
    const qint64 size = qint64(pkg.value(QStringLiteral("size")).toDouble());
    const QByteArray sha = pkg.value(QStringLiteral("sha256")).toString().toLower().toLatin1();

    auto unpack = [this, pkgPath] {
        QMap<QString, QString> wanted;
        for (int i = m_job; i < m_jobs.size(); ++i)
            wanted.insert(m_jobs.at(i).inPackage, m_jobs.at(i).target);
        m_message = QStringLiteral("taking the firmware out of its package...");
        emit changed();
        QDir().mkpath(QFileInfo(pkgPath).absolutePath());
        m_unpack.setFuture(QtConcurrent::run([pkgPath, wanted] { return extractFromCab(pkgPath, wanted); }));
    };
    if (cachedOk(pkgPath, size, sha)) {
        unpack();
        return;
    }
    QFile::remove(pkgPath);
    // The progress bar now counts the package instead of the loose files.
    m_doneBytes = 0;
    m_totalBytes = size;
    Fetch f;
    f.urls = urls;
    f.size = size;
    f.sha256 = sha;
    f.target = pkgPath;
    f.label = QStringLiteral("the %1 %2 firmware package (%3 MB)").arg(modelName(), m_version).arg(size / 1048576);
    f.done = [this, unpack](bool ok) {
        if (!ok) {
            set(QStringLiteral("error"),
                QStringLiteral("Couldn't download the firmware from any of its mirrors (%1). Check the internet "
                               "connection and try again.").arg(m_failures.join(QStringLiteral("; "))));
            return;
        }
        unpack();
    };
    fetch(f);
}

void Firmware::fetch(const Fetch &f)
{
    m_fetch = f;
    m_fetch.index = 0;
    tryMirror();
}

void Firmware::tryMirror()
{
    Fetch &f = m_fetch;
    if (f.index >= f.urls.size()) {
        const auto done = f.done;
        done(false);
        return;
    }
    QDir().mkpath(QFileInfo(f.target).absolutePath());
    delete m_part;
    m_part = new QFile(f.target + QStringLiteral(".part"), this);
    if (!m_part->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        set(QStringLiteral("error"), QStringLiteral("Couldn't save firmware in %1.").arg(QFileInfo(f.target).absolutePath()));
        return;
    }
    m_hash.reset();
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    QNetworkRequest req{ QUrl(f.urls.at(f.index)) };
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    req.setTransferTimeout(60000);
    QNetworkReply *reply = m_net->get(req);
    m_reply = reply;
    const int gen = m_generation;
    m_message = QStringLiteral("downloading %1...").arg(f.label);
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
            m_progress = qMin(1.0, double(m_doneBytes + got) / double(m_totalBytes));
            emit changed();
        }
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, gen] {
        reply->deleteLater();
        if (m_reply == reply)
            m_reply = nullptr;
        if (gen != m_generation)
            return;   // cancelled
        Fetch &f = m_fetch;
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
        else if (got != f.size)
            why = QStringLiteral("wrong size");
        else if (m_hash.result().toHex() != f.sha256)
            why = QStringLiteral("didn't match its fingerprint");
        if (!why.isEmpty()) {
            QFile::remove(part);
            m_failures << QStringLiteral("%1: %2").arg(QUrl(f.urls.at(f.index)).host(), why);
            ++f.index;
            tryMirror();
            return;
        }
        QFile::remove(f.target);
        QFile::rename(part, f.target);
        const auto done = f.done;
        done(true);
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
