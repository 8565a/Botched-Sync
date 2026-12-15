// zunesync — takes named files out of a Microsoft .cab (the Zune firmware
// packages are LZX-compressed cabinets), using libmspack's cab reader
// (third_party/libmspack, LGPL 2.1).
// License: GPL-3.0-or-later
#pragma once

#include <QMap>
#include <QString>

// wanted: name inside the cab (matched ignoring case) -> where to write it.
// Returns "" when every wanted file was written, else what went wrong.
QString extractFromCab(const QString &cabPath, const QMap<QString, QString> &wanted);
