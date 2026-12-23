// Botched Sync — is the Zune ready to talk to? For the Windows driver walkthrough
// (ZuneDriverSteps.qml): plugged in at all, and on the WinUSB driver Botched
// Sync needs (Windows gives it its own media driver otherwise).
// License: GPL-3.0-or-later
#pragma once

#include <QObject>
#include <QVariantMap>

class ZuneDriverCheck : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool installing READ installing NOTIFY installingChanged)
    Q_PROPERTY(bool canInstall READ canInstall CONSTANT)   // zune-driver.exe came with the app
public:
    using QObject::QObject;
    bool installing() const { return m_installing; }
    bool canInstall() const;
    // Windows: put the Zune that's plugged in on WinUSB, with zune-driver.exe (libwdi's
    // wdi-simple, built into the installer). Windows asks "allow changes?" once.
    // Ends with installFinished.
    Q_INVOKABLE void installDriver();
signals:
    void installingChanged();
    void installFinished(bool ok, const QString &message);
private:
    bool m_installing = false;
public:
    // { plugged: a Zune is on USB, driverOk: it can be opened (WinUSB on Windows),
    //   model: "zune" | "zune hd", detail: why it can't be opened, keyOk: the
    //   Zune sign-in key (~/.mtpz-data) is on this computer }
    Q_INVOKABLE QVariantMap check() const;
};
