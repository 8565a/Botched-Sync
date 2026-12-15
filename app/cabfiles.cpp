// zunesync — takes named files out of a .cab. See cabfiles.h.
// License: GPL-3.0-or-later
#include "cabfiles.h"

#include <QFile>
#include <QSet>

extern "C" {
#include "mspack.h"
}

QString extractFromCab(const QString &cabPath, const QMap<QString, QString> &wanted)
{
    mscab_decompressor *d = mspack_create_cab_decompressor(nullptr);
    if (!d)
        return QStringLiteral("couldn't start the cab reader");
    const QByteArray path = QFile::encodeName(cabPath);
    mscabd_cabinet *cab = d->open(d, path.constData());
    if (!cab) {
        const int e = d->last_error(d);
        mspack_destroy_cab_decompressor(d);
        return QStringLiteral("couldn't open the firmware package (error %1)").arg(e);
    }
    QSet<QString> done;
    QString problem;
    for (mscabd_file *f = cab->files; f && problem.isEmpty(); f = f->next) {
        const QString name = QString::fromLatin1(f->filename);
        for (auto it = wanted.constBegin(); it != wanted.constEnd(); ++it) {
            if (name.compare(it.key(), Qt::CaseInsensitive) != 0)
                continue;
            const QByteArray out = QFile::encodeName(it.value());
            if (d->extract(d, f, out.constData()) != MSPACK_ERR_OK)
                problem = QStringLiteral("couldn't unpack %1 from the firmware package (error %2)")
                              .arg(name).arg(d->last_error(d));
            else
                done.insert(it.key());
        }
    }
    d->close(d, cab);
    mspack_destroy_cab_decompressor(d);
    if (!problem.isEmpty())
        return problem;
    for (auto it = wanted.constBegin(); it != wanted.constEnd(); ++it)
        if (!done.contains(it.key()))
            return QStringLiteral("%1 isn't in the firmware package").arg(it.key());
    return QString();
}
