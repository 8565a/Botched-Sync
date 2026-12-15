// Botched Sync — keeps running in the background (see background.h).
// License: GPL-3.0-or-later
#include "background.h"

#include <QAction>
#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QFileDialog>
#include <QFileInfo>
#include <QGuiApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMenu>
#include <QSettings>
#include <QStandardPaths>
#include <QSystemTrayIcon>

namespace {
const char *kServerName = "botched-sync-running";

QString autostartFile()
{
    return QStandardPaths::writableLocation(QStandardPaths::ConfigLocation)
        + QStringLiteral("/autostart/botched-sync.desktop");
}
QString programPath()
{
    // the AppImage file itself (it moves the program into a temporary folder each run)
    const QString appImage = qEnvironmentVariable("APPIMAGE");
    return appImage.isEmpty() ? QCoreApplication::applicationFilePath() : appImage;
}
}

Background::Background(bool startHidden, QObject *parent)
    : QObject(parent)
    , m_startHidden(startHidden)
{
    makeTray();
    // keep the login entry pointing at this copy (an updated or moved AppImage)
    if (startAtLogin())
        writeAutostart(true);
}

Background::~Background()
{
    if (m_tray)
        m_tray->hide();
    delete m_menu;
}

bool Background::handOffToRunning()
{
    QLocalSocket s;
    s.connectToServer(QString::fromLatin1(kServerName));
    if (!s.waitForConnected(500))
        return false;
    s.write("show\n");
    s.waitForBytesWritten(500);
    s.disconnectFromServer();
    return true;
}

void Background::listen()
{
    m_server = new QLocalServer(this);
    QLocalServer::removeServer(QString::fromLatin1(kServerName));   // left over from a crash
    if (!m_server->listen(QString::fromLatin1(kServerName)))
        qWarning("background: can't listen for a second copy: %s", qPrintable(m_server->errorString()));
    connect(m_server, &QLocalServer::newConnection, this, [this] {
        while (QLocalSocket *c = m_server->nextPendingConnection()) {
            connect(c, &QLocalSocket::readyRead, this, [this, c] {
                if (c->readAll().startsWith("show"))
                    emit showRequested();
            });
            connect(c, &QLocalSocket::disconnected, c, &QObject::deleteLater);
        }
    });
}

bool Background::keepRunning() const
{
    return QSettings().value(QStringLiteral("ui/keepRunning"), true).toBool();
}

void Background::setKeepRunning(bool on)
{
    if (on == keepRunning())
        return;
    QSettings().setValue(QStringLiteral("ui/keepRunning"), on);
    emit settingsChanged();
}

bool Background::startAtLogin() const
{
    return QSettings().value(QStringLiteral("ui/startAtLogin"), false).toBool();
}

void Background::setStartAtLogin(bool on)
{
    QSettings().setValue(QStringLiteral("ui/startAtLogin"), on);
    writeAutostart(on);
    emit settingsChanged();
}

void Background::writeAutostart(bool on)
{
#ifdef Q_OS_LINUX
    const QString path = autostartFile();
    if (!on) {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    f.write(QStringLiteral(
        "[Desktop Entry]\n"
        "Type=Application\n"
        "Name=Botched Sync\n"
        "Comment=Keeps your music, friends and Zune in sync\n"
        "Exec=\"%1\" --background\n"
        "Icon=botched-sync\n"
        "Terminal=false\n"
        "X-GNOME-Autostart-enabled=true\n").arg(programPath()).toUtf8());
#elif defined(Q_OS_MACOS)
    // a LaunchAgent: macOS starts it when you log in
    const QString path = QDir::homePath() + QStringLiteral("/Library/LaunchAgents/app.botchedsync.plist");
    if (!on) {
        QFile::remove(path);
        return;
    }
    QDir().mkpath(QFileInfo(path).absolutePath());
    QFile f(path);
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate | QIODevice::Text))
        return;
    QString exe = QCoreApplication::applicationFilePath().toHtmlEscaped();
    f.write(QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\"><dict>\n"
        "  <key>Label</key><string>app.botchedsync</string>\n"
        "  <key>ProgramArguments</key><array><string>%1</string><string>--background</string></array>\n"
        "  <key>RunAtLoad</key><true/>\n"
        "</dict></plist>\n").arg(exe).toUtf8());
#elif defined(Q_OS_WIN)
    QSettings run(QStringLiteral("HKEY_CURRENT_USER\\Software\\Microsoft\\Windows\\CurrentVersion\\Run"),
                  QSettings::NativeFormat);
    if (on)
        run.setValue(QStringLiteral("Botched Sync"),
                     QStringLiteral("\"%1\" --background").arg(QDir::toNativeSeparators(programPath())));
    else
        run.remove(QStringLiteral("Botched Sync"));
#else
    Q_UNUSED(on)
#endif
}

bool Background::trayAvailable() const
{
    return QSystemTrayIcon::isSystemTrayAvailable();
}

void Background::makeTray()
{
    if (!QSystemTrayIcon::isSystemTrayAvailable())
        return;   // no tray (plain GNOME without the AppIndicator extension): starting the app again brings it back
    m_menu = new QMenu;
    QAction *status = m_menu->addAction(QStringLiteral("Botched Sync"));
    status->setEnabled(false);
    m_statusAction = status;
    m_menu->addSeparator();
    connect(m_menu->addAction(QStringLiteral("Open Botched Sync")), &QAction::triggered, this, &Background::showRequested);
    connect(m_menu->addAction(QStringLiteral("Quit")), &QAction::triggered, this, &Background::quitRequested);

    m_tray = new QSystemTrayIcon(QGuiApplication::windowIcon(), this);
    m_tray->setToolTip(QStringLiteral("Botched Sync"));
    m_tray->setContextMenu(m_menu);
    connect(m_tray, &QSystemTrayIcon::activated, this, [this](QSystemTrayIcon::ActivationReason r) {
        if (r == QSystemTrayIcon::Trigger || r == QSystemTrayIcon::DoubleClick)
            emit showRequested();
    });
    m_tray->show();
}

void Background::noteStillRunning()
{
    QSettings s;
    if (s.value(QStringLiteral("ui/toldStillRunning")).toBool() || !m_tray)
        return;
    s.setValue(QStringLiteral("ui/toldStillRunning"), true);
    m_tray->showMessage(QStringLiteral("Botched Sync is still running"),
                        QStringLiteral("It keeps your libraries, friends and Zune in sync. Click the icon to open it, "
                                       "or right-click it and choose Quit."),
                        QSystemTrayIcon::Information, 8000);
}

QString Background::pickFile(const QString &title, const QString &filter, const QString &startFolder)
{
    const QString start = startFolder.isEmpty()
        ? QSettings().value(QStringLiteral("ui/lastPickFolder"), QDir::homePath()).toString() : startFolder;
    const QString path = QFileDialog::getOpenFileName(nullptr, title, start, filter);
    if (!path.isEmpty())
        QSettings().setValue(QStringLiteral("ui/lastPickFolder"), QFileInfo(path).absolutePath());
    return path;
}

QString Background::pickFolder(const QString &title, const QString &startFolder)
{
    const QString start = startFolder.isEmpty() || !QFileInfo::exists(startFolder) ? QDir::homePath() : startFolder;
    return QFileDialog::getExistingDirectory(nullptr, title, start);
}

QString Background::saveFile(const QString &title, const QString &filter, const QString &suggested, const QString &suffix)
{
    QString path = QFileDialog::getSaveFileName(nullptr, title, suggested, filter);
    if (!path.isEmpty() && !suffix.isEmpty() && QFileInfo(path).suffix().isEmpty())
        path += QLatin1Char('.') + suffix;
    return path;
}

void Background::setStatus(const QString &text)
{
    const QString line = text.isEmpty() ? QStringLiteral("Botched Sync") : QStringLiteral("Botched Sync: ") + text;
    if (m_tray)
        m_tray->setToolTip(line);
    if (auto *a = qobject_cast<QAction *>(m_statusAction.data()))
        a->setText(line);
}
