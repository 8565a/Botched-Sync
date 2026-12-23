// Botched Sync — see zunedrivercheck.h.
// License: GPL-3.0-or-later
#include "zunedrivercheck.h"

#include <QCoreApplication>
#include <QDir>
#include <QFileInfo>
#include <QProcess>
#ifdef Q_OS_WIN
#include <windows.h>
#endif

#include <libusb.h>

namespace {
const uint16_t kVid = 0x045E;                       // Microsoft
bool isZune(uint16_t vid, uint16_t pid) { return vid == kVid && (pid == 0x063E || pid == 0x0710); }
}

QVariantMap ZuneDriverCheck::check() const
{
    QVariantMap r;
    const QString home = qEnvironmentVariable("HOME", QDir::homePath());
    r.insert(QStringLiteral("keyOk"), QFileInfo(home + QStringLiteral("/.mtpz-data")).size() > 0);
    r.insert(QStringLiteral("plugged"), false);
    r.insert(QStringLiteral("driverOk"), false);

    libusb_context *ctx = nullptr;
    if (libusb_init(&ctx) != 0) {
        r.insert(QStringLiteral("detail"), QStringLiteral("couldn't look at USB devices"));
        return r;
    }
    libusb_device **list = nullptr;
    const ssize_t n = libusb_get_device_list(ctx, &list);
    for (ssize_t i = 0; i < n; ++i) {
        libusb_device_descriptor d{};
        if (libusb_get_device_descriptor(list[i], &d) != 0 || !isZune(d.idVendor, d.idProduct))
            continue;
        r.insert(QStringLiteral("plugged"), true);
        r.insert(QStringLiteral("model"), d.idProduct == 0x063E ? QStringLiteral("zune hd") : QStringLiteral("zune"));
        libusb_device_handle *h = nullptr;
        const int rc = libusb_open(list[i], &h);
        if (rc == 0) {
            r.insert(QStringLiteral("driverOk"), true);
            libusb_close(h);
        } else if (rc == LIBUSB_ERROR_ACCESS || rc == LIBUSB_ERROR_BUSY) {
            // already open (Botched Sync itself has it): the driver is fine
            r.insert(QStringLiteral("driverOk"), true);
        } else {
            // Windows: LIBUSB_ERROR_NOT_SUPPORTED means it's on another driver (not WinUSB)
            r.insert(QStringLiteral("detail"), QString::fromUtf8(libusb_strerror(libusb_error(rc))));
        }
        break;
    }
    if (n >= 0)
        libusb_free_device_list(list, 1);
    libusb_exit(ctx);
    return r;
}

namespace {
QString helperPath()
{
    return QCoreApplication::applicationDirPath() + QStringLiteral("/zune-driver.exe");
}
}

bool ZuneDriverCheck::canInstall() const
{
#ifdef Q_OS_WIN
    return QFileInfo::exists(helperPath());
#else
    return false;
#endif
}

void ZuneDriverCheck::installDriver()
{
    if (m_installing)
        return;
    if (!canInstall()) {
        emit installFinished(false, QStringLiteral("The driver helper isn't part of this copy. Use Zadig instead (the link below)."));
        return;
    }
    const QVariantMap now = check();
    if (!now.value(QStringLiteral("plugged")).toBool()) {
        emit installFinished(false, QStringLiteral("Plug in the Zune first."));
        return;
    }
    if (now.value(QStringLiteral("driverOk")).toBool()) {
        emit installFinished(true, QStringLiteral("The Zune already has the right driver."));
        return;
    }
    const bool hd = now.value(QStringLiteral("model")).toString() == QLatin1String("zune hd");
    auto *p = new QProcess(this);
    p->setProgram(helperPath());
    // wdi-simple: WinUSB (type 0) for this Zune; it asks Windows for permission by itself
    p->setArguments({QStringLiteral("--name"), hd ? QStringLiteral("Zune HD") : QStringLiteral("Zune"),
                     QStringLiteral("--manufacturer"), QStringLiteral("Microsoft"),
                     QStringLiteral("--vid"), QStringLiteral("0x045E"),
                     QStringLiteral("--pid"), hd ? QStringLiteral("0x063E") : QStringLiteral("0x0710"),
                     QStringLiteral("--type"), QStringLiteral("0"),
                     QStringLiteral("--stealth-cert"),   // no second "trust this?" window
                     QStringLiteral("--dest"), QDir::tempPath() + QStringLiteral("/botched-zune-driver")});
#ifdef Q_OS_WIN
    p->setCreateProcessArgumentsModifier([](QProcess::CreateProcessArguments *a) {
        a->flags |= CREATE_NO_WINDOW;   // no black console window
    });
#endif
    m_installing = true;
    emit installingChanged();
    connect(p, &QProcess::finished, this, [this, p](int code, QProcess::ExitStatus status) {
        p->deleteLater();
        m_installing = false;
        emit installingChanged();
        const QString out = QString::fromLocal8Bit(p->readAllStandardOutput() + p->readAllStandardError()).trimmed();
        if (status == QProcess::NormalExit && code == 0) {
            emit installFinished(true, QStringLiteral("Driver installed. Unplug the Zune and plug it back in."));
            return;
        }
        // libwdi error codes (libwdi.h)
        QString why = code == -14 || code == 1223 ? QStringLiteral("Windows' permission prompt was cancelled.")
                    : code == -5 ? QStringLiteral("The Zune wasn't found: unplug it, plug it back in, then try again.")
                    : QStringLiteral("It didn't finish (code %1).").arg(code);
        const QString last = out.section(QLatin1Char('\n'), -1).trimmed();
        if (!last.isEmpty())
            why += QStringLiteral(" ") + last;
        emit installFinished(false, why + QStringLiteral(" You can also do it by hand with Zadig (below)."));
    });
    connect(p, &QProcess::errorOccurred, this, [this, p](QProcess::ProcessError e) {
        if (e != QProcess::FailedToStart)
            return;
        p->deleteLater();
        m_installing = false;
        emit installingChanged();
        emit installFinished(false, QStringLiteral("The driver helper didn't start: ") + p->errorString());
    });
    p->start();
}
