// Keeps the AppImage up to date from the project's GitHub Releases, by itself:
// a little after starting (and every 6 hours) it looks for a newer
// Botched_Sync-*-x86_64.AppImage, downloads it in the background and swaps it in
// place of the running file. The new version starts the next time the app opens.
// Also the Mac app (swaps in the new Botched Sync.app) and the installed Windows app
// (downloads the new installer; "restart now" runs it). A copy built from source
// updates with git pull + setup.sh.
// License: GPL-3.0-or-later
#pragma once

#include <QDateTime>
#include <QObject>
#include <QPointer>
#include <QTimer>

class QNetworkAccessManager;
class QNetworkReply;

class Updater : public QObject
{
    Q_OBJECT
    // "" (nothing to say), "checking", "up to date", "downloading", "ready" (restart to use it),
    // "not an AppImage", or a problem.
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString detail READ detail NOTIFY changed)     // a line for Settings
    Q_PROPERTY(double progress READ progress NOTIFY changed)  // 0..1 while downloading
    Q_PROPERTY(bool available READ available CONSTANT)        // running as an AppImage
    Q_PROPERTY(bool automatic READ automatic WRITE setAutomatic NOTIFY changed)
    Q_PROPERTY(QString build READ build CONSTANT)              // short commit this copy was built from


public:
    explicit Updater(QObject *parent = nullptr);

    QString state() const { return m_state; }
    QString detail() const { return m_detail; }
    double progress() const { return m_progress; }
    bool available() const;
    bool automatic() const;
    QString build() const;
    void setAutomatic(bool on);

    Q_INVOKABLE void check();     // look now (and download if there's something newer)
    Q_INVOKABLE void restart();   // start the new version and close this one

signals:
    void changed();

private:
    void set(const QString &state, const QString &detail);
    void download(const QString &url, const QString &name, const QDateTime &when);
    QNetworkAccessManager *net();

    QNetworkAccessManager *m_net = nullptr;
    QPointer<QNetworkReply> m_reply;
    QTimer m_timer;
    QString m_state, m_detail;
    double m_progress = 0;
    QString m_newCommit;   // label (commit) of the build being downloaded
};
