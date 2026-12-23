// zunesync — Linux Zune sync with the look of the original Zune software.
// License: GPL-3.0-or-later
#include "analyzer.h"
#include "artfinder.h"
#include "device.h"
#include "firmware.h"
#include "jellyfin.h"
#include "library.h"
#include "player.h"
#include "phonebooks.h"
#include "phonepodcasts.h"
#include "podcasts.h"
#include "friendsync.h"
#include "listenparty.h"
#include "watchparty.h"
#include "background.h"
#include "zunedrivercheck.h"
#include "zuneprep.h"
#include "playstats.h"
#include "updater.h"
#include "wallet.h"

#include "mpvvideo.h"

#include <QQuickWindow>
#include <QSurfaceFormat>
#include <QSGRendererInterface>
#include <QtQml/qqml.h>

#include <clocale>
#include <functional>

#include <QFont>
#include <QFontDatabase>
#include <QGuiApplication>
#include <QApplication>
#include <QIcon>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QDir>
#include <QFile>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QRegularExpression>
#include <QSaveFile>
#include <QTimer>

// The Zune only talks to software that signs in with its key (~/.mtpz-data,
// five lines of hex from the libmtp-zune project). An installed copy fetches it
// the first time it runs; libzune reads it once, so this happens before the
// Zune is looked for. Calls done() either way.
static void ensureZuneKey(QObject *parent, std::function<void()> done)
{
    const QString path = QDir::homePath() + QStringLiteral("/.mtpz-data");
    if (QFile(path).size() > 0) {
        done();
        return;
    }
    auto *net = new QNetworkAccessManager(parent);
    QNetworkRequest req(QUrl(QStringLiteral("https://raw.githubusercontent.com/kbhomes/libmtp-zune/master/src/.mtpz-data")));
    req.setTransferTimeout(15000);
    QNetworkReply *reply = net->get(req);
    QObject::connect(reply, &QNetworkReply::finished, parent, [reply, net, path, done] {
        const QByteArray data = reply->readAll();
        reply->deleteLater();
        net->deleteLater();
        const QList<QByteArray> lines = data.trimmed().split('\n');
        bool ok = reply->error() == QNetworkReply::NoError && lines.size() == 5;
        for (const QByteArray &l : lines)
            ok = ok && QRegularExpression(QStringLiteral("^[0-9A-Fa-f]+$")).match(QString::fromLatin1(l.trimmed())).hasMatch();
        if (ok) {
            QSaveFile f(path);
            if (f.open(QIODevice::WriteOnly)) {
                f.write(data);
                if (f.commit())
                    QFile::setPermissions(path, QFile::ReadOwner | QFile::WriteOwner);
            }
        } else {
            qWarning("Couldn't fetch the Zune key file; the Zune won't sign in until ~/.mtpz-data exists.");
        }
        done();
    });
}

// Fonts and tools shipped with the program (AppImage, .deb, Windows): the Zune-style
// fonts in ../share/fonts/botched-sync, ffmpeg/ffprobe next to the program.
static void useBundledFilesAndTools()
{
    const QString dir = QCoreApplication::applicationDirPath();
    QDir fonts(dir + QStringLiteral("/../share/fonts/botched-sync"));
    for (const QString &f : fonts.entryList({QStringLiteral("*.ttf"), QStringLiteral("*.otf")}, QDir::Files))
        QFontDatabase::addApplicationFont(fonts.filePath(f));
#ifndef Q_OS_WIN
    for (const char *tool : {"ffmpeg", "ffprobe"}) {
        const QString exe = dir + QLatin1Char('/') + QLatin1String(tool);
        if (QFile::exists(exe) && qEnvironmentVariableIsEmpty(QByteArray("ZUNE_") + QByteArray(tool).toUpper()))
            qputenv(QByteArray("ZUNE_") + QByteArray(tool).toUpper(), exe.toUtf8());
    }
#endif
}

// Segoe UI was the Zune font; Selawik is Microsoft's free stand-in for it.
static QString pickFont()
{
    const QStringList families = QFontDatabase::families();
    const QStringList wanted = {QStringLiteral("Segoe UI"), QStringLiteral("Selawik"),
                                QStringLiteral("Open Sans"), QStringLiteral("Noto Sans")};
    for (const QString &f : wanted)
        if (families.contains(f))
            return f;
    return QFontDatabase::systemFont(QFontDatabase::GeneralFont).family();
}

#ifdef Q_OS_WIN
// libzune was written for Linux and macOS: point it at the things it expects.
static void prepareLibzuneOnWindows()
{
    // Home folder: libzune reads the Zune key from $HOME/.mtpz-data.
    if (qEnvironmentVariableIsEmpty("HOME"))
        qputenv("HOME", QDir::homePath().toUtf8());
    // Temp folder: libzune wants one that starts with "/", so use it without
    // the drive letter (Windows then uses the current drive, C: normally).
    QString tmp = QDir::tempPath();
    if (tmp.size() > 2 && tmp.at(1) == QLatin1Char(':'))
        tmp = tmp.mid(2);
    qputenv("TMPDIR", tmp.toUtf8());
    // ffmpeg / ffprobe ship next to BotchedSync.exe (libzune uses them for video and art).
    const QString dir = QCoreApplication::applicationDirPath();
    for (const char *tool : {"ffmpeg", "ffprobe"}) {
        const QString exe = dir + QLatin1Char('/') + QLatin1String(tool) + QStringLiteral(".exe");
        if (QFile::exists(exe))
            qputenv(QByteArray("ZUNE_") + QByteArray(tool).toUpper(), exe.toUtf8());
    }
}
#endif

int main(int argc, char *argv[])
{
    // Video is drawn by mpv with OpenGL, so Qt Quick must use OpenGL too.
    QQuickWindow::setGraphicsApi(QSGRendererInterface::OpenGL);
#ifdef Q_OS_MACOS
    // macOS gives an old OpenGL 2.1 unless asked for the newer "core" kind (mpv and Qt Quick want 3.2+).
    {
        QSurfaceFormat f;
        f.setVersion(3, 2);
        f.setProfile(QSurfaceFormat::CoreProfile);
        QSurfaceFormat::setDefaultFormat(f);
    }
#endif
    // From the AppImage: draw through X11 (XWayland on Wayland desktops) first. Qt's
    // own Wayland OpenGL support depends on plugins and drivers that don't always line
    // up with the system's, and without OpenGL the app can't start at all.
    // Wayland is still the fallback when there's no X11. QT_QPA_PLATFORM overrides it.
    if (qEnvironmentVariableIsSet("APPIMAGE") && !qEnvironmentVariableIsSet("QT_QPA_PLATFORM"))
        qputenv("QT_QPA_PLATFORM", "xcb;wayland");
    QApplication app(argc, argv);   // QApplication (not QGuiApplication): the tray icon needs it
    // Already running (in the background)? Bring that one back instead of starting another.
    const bool startHidden = app.arguments().contains(QStringLiteral("--background"));
    if (Background::handOffToRunning())
        return 0;
    QGuiApplication::setQuitOnLastWindowClosed(false);   // closing the window keeps it running (see Main.qml)
    std::setlocale(LC_NUMERIC, "C");   // libmpv requires the C numeric locale
#ifdef Q_OS_WIN
    prepareLibzuneOnWindows();
#endif
    useBundledFilesAndTools();
    QGuiApplication::setOrganizationName(QStringLiteral("zunesync"));
    QGuiApplication::setApplicationName(QStringLiteral("zunesync"));
    QGuiApplication::setFont(QFont(pickFont()));
    QGuiApplication::setWindowIcon(QIcon(QStringLiteral(":/assets/botched-icon-256.png")));
    QGuiApplication::setDesktopFileName(QStringLiteral("botched-sync"));  // matches the launcher, for Wayland

    Library library;
    Device device;
    Firmware firmware;                         // firmware image for a Zune restore
    Podcasts podcasts(&library);
    Player player;
    ArtFinder artFinder(&library);
    Analyzer analyzer(&library);
    Jellyfin jellyfin(&library);
    Wallet wallet;
    FriendSync friendSync(&library);
    ListenParty party(&friendSync, &player);   // listening together
    WatchParty watchParty(&friendSync, &jellyfin);   // watching together (Jellyfin)
    PhonePodcasts phonePodcasts(&friendSync, &podcasts, &wallet);   // your phone's podcasts tab
    PhoneBooks phoneBooks(&friendSync, &library);                   // your phone's books tab
    Background background(startHidden);        // tray icon, keeps running when the window is closed
    background.listen();
    ZunePrep zunePrep(&library);               // audiobooks made Zune-ready ahead of time
    PlayStats playStats;                       // what you listened to and watched, for "your year"
    Updater updater;                           // the AppImage updates itself from GitHub Releases
    QObject::connect(&jellyfin, &Jellyfin::watchHistory, &playStats, &PlayStats::setJellyfinHistory);

    qmlRegisterType<MpvVideo>("BotchedSync", 1, 0, "MpvVideo");

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty(QStringLiteral("library"), &library);
    engine.rootContext()->setContextProperty(QStringLiteral("device"), &device);
    engine.rootContext()->setContextProperty(QStringLiteral("firmware"), &firmware);
    engine.rootContext()->setContextProperty(QStringLiteral("podcasts"), &podcasts);
    engine.rootContext()->setContextProperty(QStringLiteral("player"), &player);
    engine.rootContext()->setContextProperty(QStringLiteral("artFinder"), &artFinder);
    engine.rootContext()->setContextProperty(QStringLiteral("analyzer"), &analyzer);
    engine.rootContext()->setContextProperty(QStringLiteral("jellyfin"), &jellyfin);
    engine.rootContext()->setContextProperty(QStringLiteral("wallet"), &wallet);
    engine.rootContext()->setContextProperty(QStringLiteral("friends"), &friendSync);
    engine.rootContext()->setContextProperty(QStringLiteral("party"), &party);
    engine.rootContext()->setContextProperty(QStringLiteral("watchParty"), &watchParty);
    engine.rootContext()->setContextProperty(QStringLiteral("background"), &background);
    ZuneDriverCheck zuneDriver;   // the Windows driver walkthrough
    engine.rootContext()->setContextProperty(QStringLiteral("zuneDriver"), &zuneDriver);
    engine.rootContext()->setContextProperty(QStringLiteral("zunePrep"), &zunePrep);
    engine.rootContext()->setContextProperty(QStringLiteral("playStats"), &playStats);
    engine.rootContext()->setContextProperty(QStringLiteral("updater"), &updater);
    engine.load(QUrl(QStringLiteral("qrc:/qml/Main.qml")));
    if (engine.rootObjects().isEmpty())
        return 1;

    library.start();
    ensureZuneKey(&app, [&device] { device.start(); });
    podcasts.start();
    analyzer.start();
    return app.exec();
}
