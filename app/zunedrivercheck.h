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
public:
    using QObject::QObject;
    // { plugged: a Zune is on USB, driverOk: it can be opened (WinUSB on Windows),
    //   model: "zune" | "zune hd", detail: why it can't be opened, keyOk: the
    //   Zune sign-in key (~/.mtpz-data) is on this computer }
    Q_INVOKABLE QVariantMap check() const;
};
