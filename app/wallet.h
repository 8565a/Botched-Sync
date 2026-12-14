// zunesync — a Lightning wallet through Nostr Wallet Connect (NIP-47), for
// Podcasting 2.0 boosts. You paste the "nostr+walletconnect://..." code from
// your wallet (Alby Hub, Coinos, Primal...). The app signs payment requests
// with the code's secret and sends them, encrypted (NIP-04), through the
// code's relay; the wallet pays and answers the same way. Set a budget for
// this connection in your wallet: that's the hard limit on what it can spend.
//
// Boosts follow the feed's <podcast:value> splits: keysend to node addresses
// (with a boostagram record, TLV 7629169) and lightning addresses through
// LNURL-pay invoices.
// License: GPL-3.0-or-later
#pragma once

#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QPointer>
#include <QQueue>
#include <QTimer>
#include <QVariantList>
#include <QVariantMap>
#include <QWebSocket>

#include <array>
#include <functional>

class Wallet : public QObject
{
    Q_OBJECT
    Q_PROPERTY(bool connected READ connected NOTIFY walletChanged)
    Q_PROPERTY(QString alias READ alias NOTIFY walletChanged)
    Q_PROPERTY(QString relay READ relay NOTIFY walletChanged)
    Q_PROPERTY(double balance READ balance NOTIFY walletChanged)     // sats, -1 = unknown
    Q_PROPERTY(QString status READ status NOTIFY statusChanged)
    Q_PROPERTY(bool busy READ busy NOTIFY statusChanged)
    Q_PROPERTY(int defaultBoost READ defaultBoost WRITE setDefaultBoost NOTIFY settingsChanged)
    Q_PROPERTY(QString senderName READ senderName WRITE setSenderName NOTIFY settingsChanged)
    // Sats a minute streamed for podcasts you finish on your Zune (0 = off).
    Q_PROPERTY(int streamRate READ streamRate WRITE setStreamRate NOTIFY settingsChanged)

public:
    explicit Wallet(QObject *parent = nullptr);

    bool connected() const { return m_ok; }
    QString alias() const { return m_alias; }
    QString relay() const { return m_relay; }
    double balance() const { return m_balanceSats; }
    QString status() const { return m_status; }
    bool busy() const { return m_busy; }
    int defaultBoost() const { return m_defaultBoost; }
    void setDefaultBoost(int sats);
    QString senderName() const { return m_senderName; }
    int streamRate() const { return m_streamRate; }
    void setStreamRate(int sats);
    void setSenderName(const QString &name);

    // Paste the wallet's connection code. Checks it with the wallet before saving.
    Q_INVOKABLE void connectWallet(const QString &uri);
    Q_INVOKABLE void disconnectWallet();
    Q_INVOKABLE void refreshBalance();

    // Split `sats` across the episode's value recipients and pay them.
    // episode: a map from podcasts.episodes() (value, show, title, guid, feedUrl...).
    // positionSec: where you are in the episode (-1 if not playing).
    Q_INVOKABLE void boost(const QVariantMap &episode, int sats, const QString &message, double positionSec);
    // Value for value streaming: `sats` for listening to an episode (action "stream",
    // no message), split the same way. Waits its turn behind a boost or another stream.
    Q_INVOKABLE void stream(const QVariantMap &episode, int sats);
    // How a boost of `sats` would be split: [{ name, sats }]
    Q_INVOKABLE QVariantList previewSplit(const QVariantList &recipients, int sats) const;

signals:
    void walletChanged();
    void statusChanged();
    void settingsChanged();
    void boostFinished(bool ok, const QString &message);
    void streamFinished(const QString &episodeTitle, int sats, bool ok, const QString &message);

private:
    using Reply = std::function<void(const QJsonObject &result, const QString &error)>;
    struct Pending { QString method; Reply done; QTimer *timer = nullptr; };
    struct Payment { QString name, type, address, customKey, customValue; qint64 msat = 0; };

    bool parseUri(const QString &uri);
    void request(const QString &method, const QJsonObject &params, Reply done);
    void ensureSocket();
    void sendRaw(const QByteArray &json);
    void onText(const QString &text);
    void fail(const QString &eventId, const QString &error);
    void setStatus(const QString &s, bool busy);
    void payNext();
    void payLightningAddress(const Payment &p, std::function<void(const QString &error)> done);
    QString encrypt(const QByteArray &plain) const;
    QByteArray decrypt(const QString &content) const;

    QNetworkAccessManager m_net;
    QPointer<QWebSocket> m_socket;
    bool m_socketOpen = false;
    QList<QByteArray> m_outbox;                 // sent once the relay connection opens
    QHash<QString, Pending> m_pending;          // request event id -> what to do with the answer

    // connection
    QString m_uri, m_relay, m_alias;
    std::array<unsigned char, 32> m_secret{}, m_walletPub{}, m_myPub{}, m_shared{};
    bool m_ok = false;
    double m_balanceSats = -1;

    QString m_status;
    bool m_busy = false;
    int m_defaultBoost = 1000;
    int m_streamRate = 0;
    struct StreamJob { QVariantMap episode; int sats = 0; };
    QQueue<StreamJob> m_streams;     // waiting for the current payment to finish
    bool m_streaming = false;        // the payment going now is a stream
    QString m_streamTitle;
    bool startPayment(const QVariantMap &episode, int sats, const QString &message, double positionSec,
                      const QString &action, QString *error);
    void nextStream();
    QString m_senderName;

    // the boost being paid
    QQueue<Payment> m_payQueue;
    QJsonObject m_boostagram;
    int m_paidSats = 0, m_failed = 0, m_totalSats = 0;
    QString m_lastError;
};
