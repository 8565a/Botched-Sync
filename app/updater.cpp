#include "updater.h"

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QStandardPaths>
#include <QSysInfo>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QProcess>
#include <QSettings>

#include <cstdio>

#ifdef Q_OS_WIN
#include <windows.h>
#include <shellapi.h>
#endif

#ifndef BOTCHED_BUILD_TIME
#define BOTCHED_BUILD_TIME ""
#endif
#ifndef BOTCHED_COMMIT
#define BOTCHED_COMMIT ""
#endif
#ifndef BOTCHED_UPDATE_REPO
#define BOTCHED_UPDATE_REPO "8565a/Botched-Sync"
#endif

namespace {
QString appImage()
{
    return qEnvironmentVariable("APPIMAGE");
}
// Mac: the Botched Sync.app this copy runs from ("" if it isn't running from one).
QString macBundle()
{
#ifdef Q_OS_MACOS
    QDir d(QCoreApplication::applicationDirPath());   // …/Botched Sync.app/Contents/MacOS
    if (d.cdUp() && d.cdUp() && d.absolutePath().endsWith(QLatin1String(".app")))
        return d.absolutePath();
#endif
    return QString();
}
// Windows: where a downloaded installer waits until "restart now".
QString windowsInstaller()
{
    return QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/BotchedSync-Setup-update.exe");
}
// The download that fits this copy: the AppImage on Linux, the Mac zip for this chip,
// the installer on Windows.
bool fitsThisCopy(const QString &assetName)
{
#ifdef Q_OS_MACOS
    const QString arch = QSysInfo::currentCpuArchitecture() == QLatin1String("arm64") ? QStringLiteral("arm64") : QStringLiteral("x86_64");
    return assetName.endsWith(QStringLiteral("-macOS-%1.zip").arg(arch));
#elif defined(Q_OS_WIN)
    return assetName.startsWith(QLatin1String("BotchedSync-Setup-")) && assetName.endsWith(QLatin1String(".exe"));
#else
    return assetName.endsWith(QLatin1String("-x86_64.AppImage"));
#endif
}
// When this copy was made: the newest AppImage we installed, or the build time.
QDateTime installedTime()
{
    const QDateTime stored = QSettings().value(QStringLiteral("update/installed")).toDateTime();
    const QDateTime built = QDateTime::fromString(QString::fromLatin1(BOTCHED_BUILD_TIME), Qt::ISODate);   // "...Z": UTC
    if (stored.isValid() && (!built.isValid() || stored > built))
        return stored;
    return built;
}
}

Updater::Updater(QObject *parent) : QObject(parent)
{
    if (!available()) {
        m_state = QStringLiteral("not an AppImage");
        return;
    }
    m_timer.setInterval(6 * 60 * 60 * 1000);
    connect(&m_timer, &QTimer::timeout, this, [this] { if (automatic()) check(); });
    m_timer.start();
    QTimer::singleShot(45 * 1000, this, [this] { if (automatic()) check(); });   // once things have settled
}

bool Updater::available() const
{
#ifdef Q_OS_MACOS
    const QString b = macBundle();
    return !b.isEmpty() && QFileInfo(QFileInfo(b).absolutePath()).isWritable();
#elif defined(Q_OS_WIN)
    // Installed with the installer (it leaves Uninstall.exe next to the app),
    // not a copy run from a build folder.
    return QFileInfo::exists(QCoreApplication::applicationDirPath() + QStringLiteral("/Uninstall.exe"));
#else
    return !appImage().isEmpty() && QFileInfo(appImage()).isFile();
#endif
}

QString Updater::build() const
{
    return QString::fromLatin1(BOTCHED_COMMIT).left(7);
}

bool Updater::automatic() const
{
    return QSettings().value(QStringLiteral("update/automatic"), true).toBool();
}

void Updater::setAutomatic(bool on)
{
    QSettings().setValue(QStringLiteral("update/automatic"), on);
    emit changed();
}

QNetworkAccessManager *Updater::net()
{
    if (!m_net)
        m_net = new QNetworkAccessManager(this);
    return m_net;
}

void Updater::set(const QString &state, const QString &detail)
{
    m_state = state;
    m_detail = detail;
    emit changed();
}

void Updater::check()
{
    if (!available() || m_reply || m_state == QLatin1String("ready"))
        return;
    set(QStringLiteral("checking"), QStringLiteral("looking for a newer version..."));
    QNetworkRequest req(QUrl(QStringLiteral("https://api.github.com/repos/" BOTCHED_UPDATE_REPO "/releases?per_page=20")));
    req.setRawHeader("Accept", "application/vnd.github+json");
    req.setRawHeader("User-Agent", "BotchedSync-updater");
    req.setTransferTimeout(20000);
    QNetworkReply *reply = net()->get(req);
    m_reply = reply;
    connect(reply, &QNetworkReply::finished, this, [this, reply] {
        reply->deleteLater();
        m_reply = nullptr;
        if (reply->error() != QNetworkReply::NoError) {
            set(QStringLiteral("problem"), QStringLiteral("couldn't check for updates (%1)").arg(reply->errorString()));
            return;
        }
        // the newest AppImage in any release (pre-releases too)
        QString url, name, label;
        QDateTime newest;
        for (const QJsonValue &rv : QJsonDocument::fromJson(reply->readAll()).array()) {
            const QJsonObject r = rv.toObject();
            if (r.value(QStringLiteral("draft")).toBool())
                continue;
            for (const QJsonValue &av : r.value(QStringLiteral("assets")).toArray()) {
                const QJsonObject a = av.toObject();
                const QString n = a.value(QStringLiteral("name")).toString();
                if (!fitsThisCopy(n))
                    continue;   // the Mac build only looks at Mac builds, the AppImage at AppImages
                const QDateTime when = QDateTime::fromString(a.value(QStringLiteral("updated_at")).toString(), Qt::ISODate);
                if (!newest.isValid() || when > newest) {
                    newest = when;
                    url = a.value(QStringLiteral("browser_download_url")).toString();
                    name = n;
                    label = a.value(QStringLiteral("label")).toString().trimmed();   // the commit it was built from
                }
            }
        }
        if (url.isEmpty()) {
            set(QStringLiteral("up to date"), QStringLiteral("there's no build for this computer on the Releases page yet"));
            return;
        }
        // Builds are labelled with the commit they're from: a different one is newer
        // (it's the newest upload). Older, unlabelled builds go by time instead.
        QString mineCommit = QString::fromLatin1(BOTCHED_COMMIT);   // this copy's own commit
        if (mineCommit.isEmpty())
            mineCommit = QSettings().value(QStringLiteral("update/commit")).toString();
        bool newer;
        if (label.size() >= 7 && !mineCommit.isEmpty())
            newer = !mineCommit.startsWith(label) && !label.startsWith(mineCommit);
        else {
            const QDateTime mine = installedTime();
            newer = !mine.isValid() || newest > mine.addSecs(5 * 60);   // an upload comes a few minutes after its build
        }
        if (!newer) {
            set(QStringLiteral("up to date"), QStringLiteral("you have the newest version"));
            return;
        }
        m_newCommit = label;
        download(url, name, newest);
    });
}

void Updater::download(const QString &url, const QString &name, const QDateTime &when)
{
#ifdef Q_OS_MACOS
    const QString target = macBundle();
    const QString part = QStandardPaths::writableLocation(QStandardPaths::TempLocation) + QStringLiteral("/botched-sync-update.zip");
#elif defined(Q_OS_WIN)
    const QString target = windowsInstaller();
    const QString part = target + QStringLiteral(".part");
#else
    const QString target = appImage();
    const QString part = target + QStringLiteral(".update");
#endif
    auto *file = new QFile(part, this);
    if (!file->open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        set(QStringLiteral("problem"), QStringLiteral("couldn't save the update next to %1").arg(target));
        delete file;
        return;
    }
    set(QStringLiteral("downloading"), QStringLiteral("getting %1...").arg(name));
    m_progress = 0;
    QNetworkRequest req{QUrl(url)};
    req.setRawHeader("User-Agent", "BotchedSync-updater");
    req.setAttribute(QNetworkRequest::RedirectPolicyAttribute, QNetworkRequest::NoLessSafeRedirectPolicy);
    QNetworkReply *reply = net()->get(req);
    m_reply = reply;
    connect(reply, &QNetworkReply::readyRead, this, [reply, file] { file->write(reply->readAll()); });
    connect(reply, &QNetworkReply::downloadProgress, this, [this](qint64 got, qint64 total) {
        m_progress = total > 0 ? double(got) / double(total) : 0;
        emit changed();
    });
    connect(reply, &QNetworkReply::finished, this, [this, reply, file, part, target, name, when] {
        reply->deleteLater();
        m_reply = nullptr;
        file->write(reply->readAll());
        file->close();
        const bool ok = reply->error() == QNetworkReply::NoError && file->size() > 10 * 1024 * 1024;
        file->deleteLater();
        if (!ok) {
            QFile::remove(part);
            set(QStringLiteral("problem"), QStringLiteral("the update didn't download (%1)").arg(reply->errorString()));
            return;
        }
#ifdef Q_OS_MACOS
        // Unpack the new Botched Sync.app and swap it in for this one. macOS lets a running
        // app's bundle be replaced: this copy keeps running, the new one starts next time.
        const QString unpack = QFileInfo(target).absolutePath() + QStringLiteral("/.botched-sync-update");
        QDir(unpack).removeRecursively();
        QDir().mkpath(unpack);
        const int unzipped = QProcess::execute(QStringLiteral("/usr/bin/ditto"), {QStringLiteral("-x"), QStringLiteral("-k"), part, unpack});
        QFile::remove(part);
        QString fresh;
        for (const QString &e : QDir(unpack).entryList({QStringLiteral("*.app")}, QDir::Dirs))
            fresh = unpack + QLatin1Char('/') + e;
        const QString old = target + QStringLiteral(".old");
        QDir(old).removeRecursively();
        if (unzipped != 0 || fresh.isEmpty() || !QDir().rename(target, old)) {
            QDir(unpack).removeRecursively();
            set(QStringLiteral("problem"), QStringLiteral("couldn't unpack the update"));
            return;
        }
        if (!QDir().rename(fresh, target)) {
            QDir().rename(old, target);   // put this one back
            QDir(unpack).removeRecursively();
            set(QStringLiteral("problem"), QStringLiteral("couldn't replace %1").arg(target));
            return;
        }
        QDir(old).removeRecursively();
        QDir(unpack).removeRecursively();
#elif defined(Q_OS_WIN)
        // The installer runs when "restart now" is clicked (it needs this copy closed).
        QFile::remove(target);
        if (!QFile::rename(part, target)) {
            QFile::remove(part);
            set(QStringLiteral("problem"), QStringLiteral("couldn't save the update in %1").arg(QFileInfo(target).absolutePath()));
            return;
        }
#else
        QFile::setPermissions(part, QFile::permissions(target) | QFileDevice::ExeOwner | QFileDevice::ExeUser
                                        | QFileDevice::ExeGroup | QFileDevice::ExeOther);
        // Linux lets a running program's file be replaced: this copy keeps running,
        // the new one starts next time (from the same place, so the app menu still works).
        if (::rename(QFile::encodeName(part).constData(), QFile::encodeName(target).constData()) != 0) {
            QFile::remove(part);
            set(QStringLiteral("problem"), QStringLiteral("couldn't replace %1").arg(target));
            return;
        }
#endif
        QSettings().setValue(QStringLiteral("update/installed"), when);
        if (!m_newCommit.isEmpty())
            QSettings().setValue(QStringLiteral("update/commit"), m_newCommit);
        m_progress = 1;
#ifdef Q_OS_WIN
        set(QStringLiteral("ready"), QStringLiteral("%1 is downloaded: click \"restart now\" to install it").arg(name));
#else
        set(QStringLiteral("ready"), QStringLiteral("updated to %1: it starts the next time you open Botched Sync").arg(name));
#endif
    });
}

void Updater::restart()
{
    if (m_state != QLatin1String("ready"))
        return;
    // Start the new one a moment after this one has quit: while this one runs, a new
    // copy would just hand over to it (one copy at a time) and close.
#ifdef Q_OS_MACOS
    QProcess::startDetached(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("sleep 3; exec /usr/bin/open -n \"$0\""), macBundle()});
#elif defined(Q_OS_WIN)
    // Run the downloaded installer (Windows asks for permission, as it did the first
    // time); it installs over this copy, and its last page can start the new one.
    const std::wstring exe = QDir::toNativeSeparators(windowsInstaller()).toStdWString();
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", exe.c_str(), nullptr, nullptr, SW_SHOWNORMAL);
    if (reinterpret_cast<INT_PTR>(r) <= 32) {
        set(QStringLiteral("problem"), QStringLiteral("couldn't start the installer (%1)").arg(windowsInstaller()));
        return;
    }
#else
    QProcess::startDetached(QStringLiteral("/bin/sh"), {QStringLiteral("-c"), QStringLiteral("sleep 3; exec \"$0\""), appImage()});
#endif
    QCoreApplication::quit();
}
