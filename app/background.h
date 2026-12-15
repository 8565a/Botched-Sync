// Botched Sync — keeps running in the background.
//
// Closing the window hides it instead of quitting (when "keep running" is on), so
// friend sync, podcast downloads, the library watcher and Zune syncing keep going.
// An icon in the system tray / top bar opens it again or quits. Starting the app a
// second time just brings the running one back. Optionally starts when you log in
// (hidden, with --background).
// License: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QPointer>

class QLocalServer;
class QSystemTrayIcon;
class QMenu;

class Background : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool keepRunning READ keepRunning WRITE setKeepRunning NOTIFY settingsChanged)
    Q_PROPERTY(bool startAtLogin READ startAtLogin WRITE setStartAtLogin NOTIFY settingsChanged)
    Q_PROPERTY(bool trayAvailable READ trayAvailable CONSTANT)
    Q_PROPERTY(bool startHidden READ startHidden CONSTANT)   // started with --background

public:
    explicit Background(bool startHidden, QObject *parent = nullptr);
    ~Background() override;

    // Another copy is already running: ask it to show its window. True if one answered.
    static bool handOffToRunning();
    // Become the copy others hand off to.
    void listen();

    bool keepRunning() const;
    void setKeepRunning(bool on);
    bool startAtLogin() const;
    void setStartAtLogin(bool on);
    bool trayAvailable() const;
    bool startHidden() const { return m_startHidden; }

    // The window was closed and the app stays running: a one-time note from the tray.
    Q_INVOKABLE void noteStillRunning();
    // Status line in the tray menu / tooltip (what's happening, e.g. "syncing your zune").
    Q_INVOKABLE void setStatus(const QString &text);
    // Pick a file with the desktop's own file chooser (or Qt's when there isn't one).
    // Returns its path, or "" if you cancelled. QML's FileDialog didn't open in the AppImage.
    Q_INVOKABLE QString pickFile(const QString &title, const QString &filter, const QString &startFolder = QString());
    Q_INVOKABLE QString pickFolder(const QString &title, const QString &startFolder = QString());
    // Where to save a file (suggested: a path or a file name); "" if you cancelled.
    Q_INVOKABLE QString saveFile(const QString &title, const QString &filter, const QString &suggested,
                                 const QString &suffix = QString());

signals:
    void settingsChanged();
    void showRequested();   // bring the window back
    void quitRequested();   // quit for real

private:
    void makeTray();
    void writeAutostart(bool on);

    bool m_startHidden = false;
    QLocalServer *m_server = nullptr;
    QSystemTrayIcon *m_tray = nullptr;
    QMenu *m_menu = nullptr;
    QPointer<QObject> m_statusAction;
};
