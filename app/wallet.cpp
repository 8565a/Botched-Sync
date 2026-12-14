// zunesync — Nostr Wallet Connect (see wallet.h).
// License: GPL-3.0-or-later
#include "wallet.h"

#include "nostrcrypto.h"

#include <QDateTime>
#include <QJsonArray>
#include <QJsonDocument>
#include <QLocale>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRandomGenerator>
#include <QSettings>
#include <QUrl>
#include <QUrlQuery>

#include <algorithm>
#include <cmath>

namespace {

const int kRequestKind = 23194;   // NIP-47 request
const int kResponseKind = 23195;  // NIP-47 response
const quint64 kBoostagramTlv = 7629169;
const int kTimeoutMs = 60000;

QString hex(const unsigned char *p, int n) { return QString::fromStdString(nostr::toHex(p, size_t(n))); }

bool unhex32(const QString &s, std::array<unsigned char, 32> &out)
{
    return nostr::fromHex(s.trimmed().toStdString(), out.data(), 32);
}

std::array<unsigned char, 32> randomBytes32()
{
    std::array<unsigned char, 32> b{};
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(b.data()), 8);
    return b;
}

// JSON string escaping as NIP-01 specifies for the event id.
QByteArray jsonString(const QString &s)
{
    QString out = QStringLiteral("\"");
    for (const QChar ch : s) {
        switch (ch.unicode()) {
        case '"': out += QStringLiteral("\\\""); break;
        case '\\': out += QStringLiteral("\\\\"); break;
        case '\n': out += QStringLiteral("\\n"); break;
        case '\r': out += QStringLiteral("\\r"); break;
        case '\t': out += QStringLiteral("\\t"); break;
        case '\b': out += QStringLiteral("\\b"); break;
        case '\f': out += QStringLiteral("\\f"); break;
        default: out += ch;   // other characters as-is (UTF-8), per NIP-01
        }
    }
    out += QLatin1Char('"');
    return out.toUtf8();
}

QString friendlyError(const QJsonObject &err)
{
    const QString code = err.value(QStringLiteral("code")).toString();
    const QString msg = err.value(QStringLiteral("message")).toString();
    if (code == QLatin1String("QUOTA_EXCEEDED"))
        return QStringLiteral("This would go over the budget you set for Botched Sync in your wallet.");
    if (code == QLatin1String("INSUFFICIENT_BALANCE"))
        return QStringLiteral("Not enough sats in the wallet.");
    if (code == QLatin1String("RESTRICTED") || code == QLatin1String("UNAUTHORIZED"))
        return QStringLiteral("Your wallet doesn't allow this connection to do that (%1).").arg(msg.isEmpty() ? code : msg);
    if (code == QLatin1String("NOT_IMPLEMENTED"))
        return QStringLiteral("Your wallet doesn't support this payment type.");
    return msg.isEmpty() ? code : msg;
}

} // namespace

Wallet::Wallet(QObject *parent)
    : QObject(parent)
{
    QSettings s;
    m_defaultBoost = s.value(QStringLiteral("wallet/defaultBoost"), 1000).toInt();
    m_streamRate = qMax(0, s.value(QStringLiteral("wallet/streamRate"), 0).toInt());
    m_senderName = s.value(QStringLiteral("wallet/senderName")).toString();
    m_alias = s.value(QStringLiteral("wallet/alias")).toString();
    const QString uri = s.value(QStringLiteral("wallet/nwc")).toString();
    if (!uri.isEmpty() && parseUri(uri)) {
        m_ok = true;
        QTimer::singleShot(1500, this, &Wallet::refreshBalance);
    }
}

void Wallet::setDefaultBoost(int sats)
{
    if (qMax(1, sats) == m_defaultBoost)
        return;
    m_defaultBoost = qMax(1, sats);
    QSettings().setValue(QStringLiteral("wallet/defaultBoost"), m_defaultBoost);
    emit settingsChanged();
}

void Wallet::setStreamRate(int sats)
{
    if (qMax(0, sats) == m_streamRate)
        return;
    m_streamRate = qMax(0, sats);
    QSettings().setValue(QStringLiteral("wallet/streamRate"), m_streamRate);
    emit settingsChanged();
}

void Wallet::setSenderName(const QString &name)
{
    if (name == m_senderName)
        return;
    m_senderName = name;   // trimmed when used, so typing a space isn't undone
    QSettings().setValue(QStringLiteral("wallet/senderName"), m_senderName);
    emit settingsChanged();
}

void Wallet::setStatus(const QString &s, bool busy)
{
    m_status = s;
    m_busy = busy;
    emit statusChanged();
}

// nostr+walletconnect://<wallet pubkey>?relay=wss://...&secret=<hex>[&lud16=...]
bool Wallet::parseUri(const QString &text)
{
    QString uri = text.trimmed();
    for (const QString &scheme : {QStringLiteral("nostr+walletconnect://"), QStringLiteral("nostrwalletconnect://"),
                                  QStringLiteral("nostr+walletconnect:")}) {
        if (uri.startsWith(scheme, Qt::CaseInsensitive)) {
            uri = uri.mid(scheme.size());
            break;
        }
    }
    const int q = uri.indexOf(QLatin1Char('?'));
    if (q < 0)
        return false;
    const QString pub = uri.left(q);
    const QUrlQuery query(uri.mid(q + 1));
    const QString relay = query.queryItemValue(QStringLiteral("relay"), QUrl::FullyDecoded);
    const QString secret = query.queryItemValue(QStringLiteral("secret"), QUrl::FullyDecoded);
    std::array<unsigned char, 32> walletPub{}, sec{}, myPub{}, shared{};
    if (!unhex32(pub, walletPub) || !unhex32(secret, sec) || relay.isEmpty())
        return false;
    if (!nostr::xonlyPublicKey(sec, myPub) || !nostr::sharedSecret(sec, walletPub, shared))
        return false;
    m_uri = text.trimmed();
    m_relay = relay;
    m_secret = sec;
    m_walletPub = walletPub;
    m_myPub = myPub;
    m_shared = shared;
    return true;
}

void Wallet::connectWallet(const QString &uri)
{
    if (!parseUri(uri)) {
        setStatus(QStringLiteral("That doesn't look like a Nostr Wallet Connect code. It starts with nostr+walletconnect://"), false);
        return;
    }
    if (m_socket) {   // a new relay: start fresh
        m_socket->abort();
        m_socket->deleteLater();
        m_socket = nullptr;
        m_socketOpen = false;
    }
    setStatus(QStringLiteral("checking with your wallet..."), true);
    request(QStringLiteral("get_info"), QJsonObject(), [this](const QJsonObject &res, const QString &err) {
        if (!err.isEmpty()) {
            m_ok = false;
            setStatus(QStringLiteral("Couldn't connect: %1").arg(err), false);
            emit walletChanged();
            return;
        }
        m_ok = true;
        m_alias = res.value(QStringLiteral("alias")).toString();
        QSettings s;
        s.setValue(QStringLiteral("wallet/nwc"), m_uri);
        s.setValue(QStringLiteral("wallet/alias"), m_alias);
        setStatus(QString(), false);
        emit walletChanged();
        refreshBalance();
    });
}

void Wallet::disconnectWallet()
{
    QSettings s;
    s.remove(QStringLiteral("wallet/nwc"));
    s.remove(QStringLiteral("wallet/alias"));
    for (auto it = m_pending.begin(); it != m_pending.end(); ++it)
        if (it->timer) it->timer->deleteLater();
    m_pending.clear();
    m_outbox.clear();
    if (m_socket) {
        m_socket->abort();
        m_socket->deleteLater();
    }
    m_socket = nullptr;
    m_socketOpen = false;
    m_ok = false;
    m_uri.clear();
    m_alias.clear();
    m_balanceSats = -1;
    m_secret.fill(0);
    m_shared.fill(0);
    setStatus(QString(), false);
    emit walletChanged();
}

void Wallet::refreshBalance()
{
    if (!m_ok)
        return;
    request(QStringLiteral("get_balance"), QJsonObject(), [this](const QJsonObject &res, const QString &err) {
        if (!err.isEmpty())
            return;   // some connections aren't allowed to read the balance: that's fine
        m_balanceSats = std::floor(res.value(QStringLiteral("balance")).toDouble() / 1000.0);
        emit walletChanged();
    });
}

// ---- NIP-04 ----

QString Wallet::encrypt(const QByteArray &plain) const
{
    std::array<unsigned char, 16> iv{};
    QRandomGenerator::system()->fillRange(reinterpret_cast<quint32 *>(iv.data()), 4);
    nostr::Bytes out;
    if (!nostr::aes256cbcEncrypt(m_shared, iv, nostr::Bytes(plain.begin(), plain.end()), out))
        return QString();
    const QByteArray ct(reinterpret_cast<const char *>(out.data()), qsizetype(out.size()));
    const QByteArray ivb(reinterpret_cast<const char *>(iv.data()), 16);
    return QString::fromLatin1(ct.toBase64()) + QStringLiteral("?iv=") + QString::fromLatin1(ivb.toBase64());
}

QByteArray Wallet::decrypt(const QString &content) const
{
    const int at = content.indexOf(QStringLiteral("?iv="));
    if (at < 0)
        return QByteArray();
    const QByteArray ct = QByteArray::fromBase64(content.left(at).toLatin1());
    const QByteArray ivb = QByteArray::fromBase64(content.mid(at + 4).toLatin1());
    if (ivb.size() != 16)
        return QByteArray();
    std::array<unsigned char, 16> iv{};
    std::copy(ivb.begin(), ivb.end(), iv.begin());
    nostr::Bytes out;
    if (!nostr::aes256cbcDecrypt(m_shared, iv, nostr::Bytes(ct.begin(), ct.end()), out))
        return QByteArray();
    return QByteArray(reinterpret_cast<const char *>(out.data()), qsizetype(out.size()));
}

// ---- relay ----

void Wallet::ensureSocket()
{
    if (m_socket)
        return;
    m_socket = new QWebSocket(QString(), QWebSocketProtocol::VersionLatest, this);
    m_socketOpen = false;
    QWebSocket *ws = m_socket;
    connect(ws, &QWebSocket::connected, this, [this, ws] {
        if (ws != m_socket) return;
        m_socketOpen = true;
        const QList<QByteArray> out = m_outbox;
        m_outbox.clear();
        for (const QByteArray &m : out)
            ws->sendTextMessage(QString::fromUtf8(m));
    });
    connect(ws, &QWebSocket::textMessageReceived, this, &Wallet::onText);
    connect(ws, &QWebSocket::disconnected, this, [this, ws] {
        if (ws != m_socket) return;
        m_socket = nullptr;
        m_socketOpen = false;
        ws->deleteLater();
        // Anything still waiting gets its timeout; the next request reconnects.
    });
    ws->open(QUrl(m_relay));
}

void Wallet::sendRaw(const QByteArray &json)
{
    ensureSocket();
    if (m_socketOpen)
        m_socket->sendTextMessage(QString::fromUtf8(json));
    else
        m_outbox.append(json);
}

void Wallet::request(const QString &method, const QJsonObject &params, Reply done)
{
    QJsonObject body;
    body.insert(QStringLiteral("method"), method);
    body.insert(QStringLiteral("params"), params);
    const QString content = encrypt(QJsonDocument(body).toJson(QJsonDocument::Compact));
    if (content.isEmpty()) {
        done(QJsonObject(), QStringLiteral("couldn't encrypt the request"));
        return;
    }

    // NIP-01 event: id = sha256([0, pubkey, created_at, kind, tags, content])
    const QString pub = hex(m_myPub.data(), 32);
    const qint64 createdAt = QDateTime::currentSecsSinceEpoch();
    const QString walletHex = hex(m_walletPub.data(), 32);
    const QJsonArray tags{QJsonArray{QStringLiteral("p"), walletHex}};
    const QByteArray tagsJson = QJsonDocument(tags).toJson(QJsonDocument::Compact);
    const QByteArray serial = "[0," + jsonString(pub) + ',' + QByteArray::number(createdAt) + ','
                              + QByteArray::number(kRequestKind) + ',' + tagsJson + ',' + jsonString(content) + ']';
    const nostr::Bytes32 id = nostr::sha256(reinterpret_cast<const unsigned char *>(serial.constData()), size_t(serial.size()));
    std::array<unsigned char, 64> sig{};
    if (!nostr::schnorrSign(id, m_secret, randomBytes32(), sig)) {
        done(QJsonObject(), QStringLiteral("couldn't sign the request"));
        return;
    }
    const QString idHex = hex(id.data(), 32);
    const QByteArray event = "{\"id\":" + jsonString(idHex) + ",\"pubkey\":" + jsonString(pub)
                             + ",\"created_at\":" + QByteArray::number(createdAt)
                             + ",\"kind\":" + QByteArray::number(kRequestKind)
                             + ",\"tags\":" + tagsJson + ",\"content\":" + jsonString(content)
                             + ",\"sig\":" + jsonString(hex(sig.data(), 64)) + '}';

    Pending p;
    p.method = method;
    p.done = std::move(done);
    p.timer = new QTimer(this);
    p.timer->setSingleShot(true);
    connect(p.timer, &QTimer::timeout, this, [this, idHex] {
        fail(idHex, QStringLiteral("your wallet didn't answer in time"));
    });
    p.timer->start(kTimeoutMs);
    m_pending.insert(idHex, p);

    // Listen for the answer first, then send the request.
    const QString sub = idHex.left(16);
    QJsonObject filter;
    filter.insert(QStringLiteral("kinds"), QJsonArray{kResponseKind});
    filter.insert(QStringLiteral("authors"), QJsonArray{walletHex});
    filter.insert(QStringLiteral("#e"), QJsonArray{idHex});
    sendRaw(QJsonDocument(QJsonArray{QStringLiteral("REQ"), sub, filter}).toJson(QJsonDocument::Compact));
    sendRaw("[\"EVENT\"," + event + ']');
}

void Wallet::fail(const QString &eventId, const QString &error)
{
    const auto it = m_pending.find(eventId);
    if (it == m_pending.end())
        return;
    Pending p = *it;
    m_pending.erase(it);
    if (p.timer) p.timer->deleteLater();
    if (m_socketOpen)
        sendRaw(QJsonDocument(QJsonArray{QStringLiteral("CLOSE"), eventId.left(16)}).toJson(QJsonDocument::Compact));
    p.done(QJsonObject(), error);
}

void Wallet::onText(const QString &text)
{
    const QJsonArray msg = QJsonDocument::fromJson(text.toUtf8()).array();
    const QString type = msg.at(0).toString();
    if (type == QLatin1String("OK")) {
        // ["OK", id, accepted, message]: the relay refused our request
        if (!msg.at(2).toBool(true))
            fail(msg.at(1).toString(), QStringLiteral("the relay refused it: %1").arg(msg.at(3).toString()));
        return;
    }
    if (type != QLatin1String("EVENT"))
        return;
    const QJsonObject ev = msg.at(2).toObject();
    if (ev.value(QStringLiteral("kind")).toInt() != kResponseKind
        || ev.value(QStringLiteral("pubkey")).toString() != hex(m_walletPub.data(), 32))
        return;
    QString requestId;
    for (const QJsonValue &t : ev.value(QStringLiteral("tags")).toArray()) {
        const QJsonArray tag = t.toArray();
        if (tag.at(0).toString() == QLatin1String("e"))
            requestId = tag.at(1).toString();
    }
    const auto it = m_pending.find(requestId);
    if (it == m_pending.end())
        return;
    // Only trust answers really signed by the wallet.
    std::array<unsigned char, 32> evId{}, author{};
    std::array<unsigned char, 64> sig{};
    const QByteArray tagsJson = QJsonDocument(ev.value(QStringLiteral("tags")).toArray()).toJson(QJsonDocument::Compact);
    const QString content = ev.value(QStringLiteral("content")).toString();
    const QByteArray serial = "[0," + jsonString(ev.value(QStringLiteral("pubkey")).toString()) + ','
                              + QByteArray::number(qint64(ev.value(QStringLiteral("created_at")).toDouble())) + ','
                              + QByteArray::number(kResponseKind) + ',' + tagsJson + ',' + jsonString(content) + ']';
    const nostr::Bytes32 computed = nostr::sha256(reinterpret_cast<const unsigned char *>(serial.constData()), size_t(serial.size()));
    if (!unhex32(ev.value(QStringLiteral("id")).toString(), evId) || evId != computed
        || !unhex32(ev.value(QStringLiteral("pubkey")).toString(), author)
        || !nostr::fromHex(ev.value(QStringLiteral("sig")).toString().toStdString(), sig.data(), 64)
        || !nostr::schnorrVerify(computed, author, sig))
        return;

    const QJsonObject body = QJsonDocument::fromJson(decrypt(content)).object();
    Pending p = *it;
    m_pending.erase(it);
    if (p.timer) p.timer->deleteLater();
    sendRaw(QJsonDocument(QJsonArray{QStringLiteral("CLOSE"), requestId.left(16)}).toJson(QJsonDocument::Compact));
    const QJsonValue err = body.value(QStringLiteral("error"));
    if (body.isEmpty())
        p.done(QJsonObject(), QStringLiteral("couldn't read your wallet's answer"));
    else if (err.isObject() && !err.toObject().isEmpty())
        p.done(QJsonObject(), friendlyError(err.toObject()));
    else
        p.done(body.value(QStringLiteral("result")).toObject(), QString());
}

// ---- boosts ----

namespace {

struct Share { QString name, type, address, customKey, customValue; double split = 0; bool fee = false; };

QVector<Share> sharesOf(const QVariantList &recipients)
{
    QVector<Share> out;
    for (const QVariant &v : recipients) {
        const QVariantMap m = v.toMap();
        Share s;
        s.name = m.value(QStringLiteral("name")).toString();
        s.type = m.value(QStringLiteral("type")).toString().toLower();
        s.address = m.value(QStringLiteral("address")).toString().trimmed();
        s.customKey = m.value(QStringLiteral("customKey")).toString();
        s.customValue = m.value(QStringLiteral("customValue")).toString();
        s.split = m.value(QStringLiteral("split")).toDouble();
        s.fee = m.value(QStringLiteral("fee")).toBool();
        if (!s.address.isEmpty() && s.split > 0 && (s.type == QLatin1String("node") || s.type == QLatin1String("lnaddress")))
            out.push_back(s);
    }
    return out;
}

// Podcasting 2.0 splits: "fee" recipients take their percentage off the top,
// the rest share what's left in proportion to their split numbers.
// Whole sats only; anything under 1 sat is dropped.
QVector<QPair<Share, qint64>> splitSats(const QVector<Share> &shares, int sats)
{
    QVector<QPair<Share, qint64>> out;
    double normalTotal = 0;
    for (const Share &s : shares)
        if (!s.fee)
            normalTotal += s.split;
    qint64 feesPaid = 0;
    for (const Share &s : shares)
        if (s.fee) {
            const qint64 a = qint64(std::floor(sats * s.split / 100.0));
            feesPaid += a;
            if (a >= 1) out.append({s, a});
        }
    const qint64 remaining = sats - feesPaid;
    for (const Share &s : shares)
        if (!s.fee && normalTotal > 0) {
            const qint64 a = qint64(std::floor(remaining * s.split / normalTotal));
            if (a >= 1) out.append({s, a});
        }
    return out;
}

} // namespace

QVariantList Wallet::previewSplit(const QVariantList &recipients, int sats) const
{
    QVariantList out;
    for (const auto &p : splitSats(sharesOf(recipients), sats)) {
        QVariantMap m;
        m.insert(QStringLiteral("name"), p.first.name.isEmpty() ? p.first.address : p.first.name);
        m.insert(QStringLiteral("sats"), p.second);
        out.append(m);
    }
    return out;
}

void Wallet::boost(const QVariantMap &episode, int sats, const QString &message, double positionSec)
{
    if (!m_ok) {
        emit boostFinished(false, QStringLiteral("Connect a wallet in settings first."));
        return;
    }
    if (m_busy) {
        emit boostFinished(false, QStringLiteral("A payment is already on its way. Try again in a moment."));
        return;
    }
    QString error;
    if (!startPayment(episode, sats, message, positionSec, QStringLiteral("boost"), &error))
        emit boostFinished(false, error);
}

void Wallet::stream(const QVariantMap &episode, int sats)
{
    const QString title = episode.value(QStringLiteral("title")).toString();
    if (!m_ok) {
        emit streamFinished(title, sats, false, QStringLiteral("Connect a wallet in settings first."));
        return;
    }
    if (sats <= 0)
        return;
    m_streams.enqueue({episode, sats});
    if (!m_busy)
        nextStream();
}

void Wallet::nextStream()
{
    while (!m_busy && !m_streams.isEmpty()) {
        const StreamJob job = m_streams.dequeue();
        QString error;
        m_streaming = true;
        m_streamTitle = job.episode.value(QStringLiteral("title")).toString();
        if (!startPayment(job.episode, job.sats, QString(), -1, QStringLiteral("stream"), &error)) {
            m_streaming = false;
            emit streamFinished(m_streamTitle, job.sats, false, error);
        }
    }
}

bool Wallet::startPayment(const QVariantMap &episode, int sats, const QString &message, double positionSec,
                          const QString &action, QString *error)
{
    const auto parts = splitSats(sharesOf(episode.value(QStringLiteral("value")).toList()), sats);
    if (parts.isEmpty()) {
        *error = QStringLiteral("This show hasn't set up where sats go.");
        return false;
    }
    const bool streaming = action == QLatin1String("stream");

    // Boostagram (bLIP-10): what the podcaster sees with the payment.
    QJsonObject b;
    b.insert(QStringLiteral("action"), action);
    b.insert(QStringLiteral("app_name"), QStringLiteral("Botched Sync"));
    b.insert(QStringLiteral("podcast"), episode.value(QStringLiteral("show")).toString());
    b.insert(QStringLiteral("episode"), episode.value(QStringLiteral("title")).toString());
    b.insert(QStringLiteral("url"), episode.value(QStringLiteral("feedUrl")).toString());
    b.insert(QStringLiteral("episode_guid"), episode.value(QStringLiteral("guid")).toString());
    const QString podcastGuid = episode.value(QStringLiteral("podcastGuid")).toString();
    if (!podcastGuid.isEmpty())
        b.insert(QStringLiteral("guid"), podcastGuid);
    if (positionSec >= 0)
        b.insert(QStringLiteral("ts"), qint64(positionSec));
    if (!message.trimmed().isEmpty())
        b.insert(QStringLiteral("message"), message.trimmed());
    if (!m_senderName.trimmed().isEmpty())
        b.insert(QStringLiteral("sender_name"), m_senderName.trimmed());
    b.insert(QStringLiteral("value_msat_total"), qint64(sats) * 1000);
    m_boostagram = b;

    m_payQueue.clear();
    for (const auto &p : parts) {
        Payment pay;
        pay.name = p.first.name;
        pay.type = p.first.type;
        pay.address = p.first.address;
        pay.customKey = p.first.customKey;
        pay.customValue = p.first.customValue;
        pay.msat = p.second * 1000;
        m_payQueue.enqueue(pay);
    }
    m_paidSats = 0;
    m_failed = 0;
    m_totalSats = sats;
    m_lastError.clear();
    setStatus(streaming ? QStringLiteral("streaming %1 sats for \"%2\"...").arg(QLocale().toString(sats), episode.value(QStringLiteral("title")).toString())
                        : QStringLiteral("boosting %1 sats...").arg(QLocale().toString(sats)), true);
    payNext();
    return true;
}

void Wallet::payNext()
{
    if (m_payQueue.isEmpty()) {
        const bool ok = m_paidSats > 0;
        QString msg;
        if (m_streaming) {
            m_streaming = false;
            if (m_failed == 0)
                msg = QStringLiteral("⚡ streamed %1 sats").arg(QLocale().toString(m_paidSats));
            else if (ok)
                msg = QStringLiteral("⚡ streamed %1 of %2 sats; %3 part(s) didn't go through: %4")
                          .arg(QLocale().toString(m_paidSats), QLocale().toString(m_totalSats)).arg(m_failed).arg(m_lastError);
            else
                msg = QStringLiteral("The stream didn't go through: %1").arg(m_lastError);
            setStatus(QString(), false);
            emit streamFinished(m_streamTitle, m_paidSats, ok, msg);
            refreshBalance();
            QTimer::singleShot(0, this, &Wallet::nextStream);
            return;
        }
        if (m_failed == 0)
            msg = QStringLiteral("⚡ boosted %1 sats").arg(QLocale().toString(m_paidSats));
        else if (ok)
            msg = QStringLiteral("⚡ boosted %1 of %2 sats; %3 part(s) didn't go through: %4")
                      .arg(QLocale().toString(m_paidSats), QLocale().toString(m_totalSats)).arg(m_failed).arg(m_lastError);
        else
            msg = QStringLiteral("The boost didn't go through: %1").arg(m_lastError);
        setStatus(QString(), false);
        emit boostFinished(ok, msg);
        refreshBalance();
        QTimer::singleShot(0, this, &Wallet::nextStream);
        return;
    }
    const Payment p = m_payQueue.dequeue();
    auto after = [this, p](const QString &err) {
        if (err.isEmpty()) {
            m_paidSats += int(p.msat / 1000);
        } else {
            ++m_failed;
            m_lastError = err;
        }
        payNext();
    };

    if (p.type == QLatin1String("lnaddress")) {
        payLightningAddress(p, after);
        return;
    }

    // keysend to a node, with the boostagram and the show's own record
    QJsonObject b = m_boostagram;
    b.insert(QStringLiteral("name"), p.name);
    b.insert(QStringLiteral("value_msat"), p.msat);
    const QByteArray boostagram = QJsonDocument(b).toJson(QJsonDocument::Compact);
    QJsonArray tlv;
    QJsonObject rec;
    rec.insert(QStringLiteral("type"), qint64(kBoostagramTlv));
    rec.insert(QStringLiteral("value"), QString::fromLatin1(boostagram.toHex()));
    tlv.append(rec);
    bool keyOk = false;
    const qint64 customKey = p.customKey.toLongLong(&keyOk);
    if (keyOk && customKey > 0 && !p.customValue.isEmpty()) {
        QJsonObject c;
        c.insert(QStringLiteral("type"), customKey);
        c.insert(QStringLiteral("value"), QString::fromLatin1(p.customValue.toUtf8().toHex()));
        tlv.append(c);
    }
    QJsonObject params;
    params.insert(QStringLiteral("amount"), p.msat);
    params.insert(QStringLiteral("pubkey"), p.address);
    params.insert(QStringLiteral("tlv_records"), tlv);
    request(QStringLiteral("pay_keysend"), params, [after](const QJsonObject &, const QString &err) { after(err); });
}

// name@domain -> LNURL-pay invoice -> pay_invoice
void Wallet::payLightningAddress(const Payment &p, std::function<void(const QString &error)> done)
{
    const int at = p.address.indexOf(QLatin1Char('@'));
    if (at <= 0) {
        done(QStringLiteral("bad lightning address %1").arg(p.address));
        return;
    }
    const QUrl info(QStringLiteral("https://%1/.well-known/lnurlp/%2").arg(p.address.mid(at + 1), p.address.left(at)));
    QNetworkRequest req(info);
    req.setTransferTimeout(20000);
    QNetworkReply *r = m_net.get(req);
    connect(r, &QNetworkReply::finished, this, [this, r, p, done] {
        r->deleteLater();
        const QJsonObject o = QJsonDocument::fromJson(r->readAll()).object();
        const QString callback = o.value(QStringLiteral("callback")).toString();
        if (r->error() != QNetworkReply::NoError || callback.isEmpty()) {
            done(QStringLiteral("couldn't reach %1").arg(p.address));
            return;
        }
        const double minMsat = o.value(QStringLiteral("minSendable")).toDouble();
        const double maxMsat = o.value(QStringLiteral("maxSendable")).toDouble();
        if (p.msat < minMsat || (maxMsat > 0 && p.msat > maxMsat)) {
            done(QStringLiteral("%1 doesn't take that amount").arg(p.address));
            return;
        }
        QUrl cb(callback);
        QUrlQuery q(cb);
        q.addQueryItem(QStringLiteral("amount"), QString::number(p.msat));
        const int commentAllowed = o.value(QStringLiteral("commentAllowed")).toInt();
        const QString message = m_boostagram.value(QStringLiteral("message")).toString();
        if (commentAllowed > 0 && !message.isEmpty())
            q.addQueryItem(QStringLiteral("comment"), message.left(commentAllowed));
        cb.setQuery(q);
        QNetworkRequest req2(cb);
        req2.setTransferTimeout(20000);
        QNetworkReply *r2 = m_net.get(req2);
        connect(r2, &QNetworkReply::finished, this, [this, r2, p, done] {
            r2->deleteLater();
            const QString invoice = QJsonDocument::fromJson(r2->readAll()).object().value(QStringLiteral("pr")).toString();
            if (r2->error() != QNetworkReply::NoError || invoice.isEmpty()) {
                done(QStringLiteral("%1 didn't give an invoice").arg(p.address));
                return;
            }
            QJsonObject params;
            params.insert(QStringLiteral("invoice"), invoice);
            request(QStringLiteral("pay_invoice"), params, [done](const QJsonObject &, const QString &err) { done(err); });
        });
    });
}
