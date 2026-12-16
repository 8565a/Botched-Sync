// zunesync — your audiobooks on your phone. See phonebooks.h.
// License: GPL-3.0-or-later
#include "phonebooks.h"

#include "friendsync.h"
#include "library.h"

#include <QBuffer>
#include <QCryptographicHash>
#include <QImage>
#include <QJsonArray>
#include <QJsonDocument>
#include <QUrl>

PhoneBooks::PhoneBooks(FriendSync *friends, Library *library, QObject *parent)
    : QObject(parent), m_friends(friends), m_library(library)
{
    connect(m_friends, &FriendSync::bookMessage, this, &PhoneBooks::onMessage);
    connect(m_friends, &FriendSync::peerLeft, this, [this](const QString &id) { m_phones.remove(id); });
    // Book parts can be fetched only by your own phone (one that asked for your list).
    m_friends->setExtraFiles([this](const QString &peer, const QString &key) {
        if (!key.startsWith(QLatin1String("bk")) || !m_phones.contains(peer))
            return QString();
        return m_library->partPath(key);
    });
    m_debounce.setSingleShot(true);
    m_debounce.setInterval(5000);
    connect(&m_debounce, &QTimer::timeout, this, &PhoneBooks::pushChanges);
    connect(m_library, &Library::changed, this, [this] {
        if (!m_phones.isEmpty())
            m_debounce.start();
    });
    connect(m_library, &Library::bookPositionSaved, this, [this](const QString &id, int part, double ms, qint64 at) {
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("book-pos"));
        o.insert(QStringLiteral("id"), id);
        o.insert(QStringLiteral("part"), part);
        o.insert(QStringLiteral("ms"), ms);
        o.insert(QStringLiteral("at"), double(at));
        for (const QString &p : std::as_const(m_phones))
            if (m_friends->isOnline(p))
                m_friends->sendMessage(o, p);
    });
}

QJsonObject PhoneBooks::listMessage() const
{
    QJsonObject m;
    m.insert(QStringLiteral("t"), QStringLiteral("book-list"));
    m.insert(QStringLiteral("books"), QJsonArray::fromVariantList(m_library->booksForPhone()));
    m.insert(QStringLiteral("positions"), m_library->bookPositions());
    return m;
}

void PhoneBooks::onMessage(const QJsonObject &m)
{
    const QString from = m.value(QStringLiteral("from")).toString();
    if (from.isEmpty() || !m_friends->isPhone(from)
        || m.value(QStringLiteral("owner")).toString() != m_friends->myId())
        return;   // only your own phone
    const QString t = m.value(QStringLiteral("t")).toString();
    if (t == QLatin1String("book-get")) {
        m_phones.insert(from);
        const QJsonObject list = listMessage();
        QJsonObject forHash = list;
        forHash.remove(QStringLiteral("positions"));
        m_sent = QCryptographicHash::hash(QJsonDocument(forHash).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1);
        m_friends->sendMessage(list, from);
    } else if (t == QLatin1String("book-pos")) {
        m_library->setBookPositionFrom(m.value(QStringLiteral("id")).toString(), m.value(QStringLiteral("part")).toInt(),
                                       m.value(QStringLiteral("ms")).toDouble(), qint64(m.value(QStringLiteral("at")).toDouble()));
    } else if (t == QLatin1String("book-cover-get")) {
        const QString id = m.value(QStringLiteral("id")).toString();
        QString art;
        for (const QVariant &v : m_library->audiobooks()) {
            const QVariantMap b = v.toMap();
            if (b.value(QStringLiteral("infoKey")).toString() == id) {
                art = b.value(QStringLiteral("art")).toString();
                break;
            }
        }
        if (art.isEmpty())
            return;
        art = art.section(QLatin1Char('?'), 0, 0);   // a picked cover's ?v= mark
        QImage img(art.startsWith(QLatin1String("file:")) ? QUrl(art).toLocalFile() : art);
        if (img.isNull())
            return;
        if (img.width() > 400 || img.height() > 400)
            img = img.scaled(400, 400, Qt::KeepAspectRatio, Qt::SmoothTransformation);
        QByteArray jpg;
        QBuffer buf(&jpg);
        buf.open(QIODevice::WriteOnly);
        img.convertToFormat(QImage::Format_RGB32).save(&buf, "JPG", 85);
        QJsonObject o;
        o.insert(QStringLiteral("t"), QStringLiteral("book-cover"));
        o.insert(QStringLiteral("id"), id);
        o.insert(QStringLiteral("img"), QString::fromLatin1(jpg.toBase64()));
        m_friends->sendMessage(o, from);
    }
}

void PhoneBooks::pushChanges()
{
    QStringList phones;
    for (const QString &id : std::as_const(m_phones))
        if (m_friends->isOnline(id))
            phones << id;
    if (phones.isEmpty())
        return;
    const QJsonObject list = listMessage();
    QJsonObject forHash = list;
    forHash.remove(QStringLiteral("positions"));   // spots go as book-pos
    const QByteArray h = QCryptographicHash::hash(QJsonDocument(forHash).toJson(QJsonDocument::Compact), QCryptographicHash::Sha1);
    if (h == m_sent)
        return;
    m_sent = h;
    for (const QString &p : phones)
        m_friends->sendMessage(list, p);
}
