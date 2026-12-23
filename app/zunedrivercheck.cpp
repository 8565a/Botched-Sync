// Botched Sync — see zunedrivercheck.h.
// License: GPL-3.0-or-later
#include "zunedrivercheck.h"

#include <QDir>
#include <QFileInfo>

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
