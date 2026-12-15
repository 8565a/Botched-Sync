// zunesync — firmware files for a Zune restore.
//
// The firmware list (firmwarecatalog.h) covers the Zune 30 (keel: every
// release 1.0 to 3.30 plus two TEST builds, from ZuneFirmwareTransfer, MIT)
// and the Zune 4/8/16 (scorpius: 3.30). Each file has its size, SHA-256 and
// download mirrors, and the Microsoft package (.cab) it comes in. Files are
// downloaded on demand; when a file has no working direct download, the
// package is downloaded and the file taken out of it (cabfiles.h). Every file
// is checked against the list and kept in the app's data folder. Your own
// nk.bin (custom firmware) can be used instead. Which files may go together
// is decided by firmwareplan.h.
// License: GPL-3.0-or-later
#pragma once

#include <QCryptographicHash>
#include <QFutureWatcher>
#include <QJsonArray>
#include <QJsonObject>
#include <QObject>
#include <QString>
#include <QStringList>
#include <QVariantList>
#include <QVariantMap>

#include <functional>

class QFile;
class QNetworkAccessManager;
class QNetworkReply;

class Firmware : public QObject
{
    Q_OBJECT
    // Which Zune the list is for: "keel" (Zune 30) or "scorpius" (Zune 4/8/16).
    Q_PROPERTY(QString model READ model WRITE setModel NOTIFY changed)
    Q_PROPERTY(QString modelName READ modelName NOTIFY changed)
    // This model's versions: [{ version, retail, label }], newest first.
    Q_PROPERTY(QVariantList versions READ versions NOTIFY changed)
    Q_PROPERTY(QString latest READ latest CONSTANT)
    // True when the model has TEST builds (the way to custom firmware).
    Q_PROPERTY(bool hasTestBuilds READ hasTestBuilds NOTIFY changed)
    // idle | working | ready | error
    Q_PROPERTY(QString state READ state NOTIFY changed)
    Q_PROPERTY(QString message READ message NOTIFY changed)
    // 0..1 while downloading
    Q_PROPERTY(double progress READ progress NOTIFY changed)
    // Once ready: [{ name, path, verified }] in install order, for device.restoreFirmware.
    Q_PROPERTY(QVariantList files READ files NOTIFY changed)
    // Your own nk.bin, if you picked one.
    Q_PROPERTY(QString customPath READ customPath NOTIFY changed)

public:
    explicit Firmware(QObject *parent = nullptr);
    ~Firmware() override;

    QString model() const { return m_model; }
    void setModel(const QString &model);
    QString modelName() const;
    QVariantList versions() const;
    QString latest() const { return QStringLiteral("3.30"); }
    bool hasTestBuilds() const;
    QString state() const { return m_state; }
    QString message() const { return m_message; }
    double progress() const { return m_progress; }
    QVariantList files() const { return m_files; }
    QString customPath() const { return m_customPath; }

    // What a restore would send and what to say first. request:
    //   { version, nk: "catalog" | "custom" | "none", recovery: bool, eboot: bool }
    // device: device.info (firmware, recovery, battery).
    // Returns { ok, send: [names], refusals, confirmations, notes,
    //           expectNk: "03.30.00039.00" or "", expectBuild: 435 or 0, label }
    Q_INVOKABLE QVariantMap plan(const QVariantMap &request, const QVariantMap &device) const;
    // Downloads (or finds in the cache) the plan's files; then state is ready
    // and files is filled. Bad or missing files are fetched again.
    Q_INVOKABLE void prepare(const QVariantMap &request, const QStringList &send);
    // Use your own nk.bin; checked as a Zune image first. "" if fine, else why not.
    Q_INVOKABLE QString useCustom(const QString &path);
    Q_INVOKABLE void clearCustom();
    Q_INVOKABLE void cancel();
    // Drop every downloaded file.
    Q_INVOKABLE void forgetDownloads();

signals:
    void changed();
    void prepared();

private:
    struct Job {
        QString name;          // eboot.bin / nk.bin / recovery.bin
        QString inPackage;     // its name inside the package
        QString target;        // cache path
        qint64 size = 0;
        QByteArray sha256;     // hex, lower case
        QStringList urls;
    };
    struct Fetch {             // one download, tried mirror by mirror
        QStringList urls;
        int index = 0;
        qint64 size = 0;
        QByteArray sha256;
        QString target;
        QString label;
        std::function<void(bool)> done;
    };
    QJsonObject modelEntry() const;
    QJsonObject entry(const QString &version) const;
    QString cachePath(const QString &version, const QString &name) const;
    bool cachedOk(const QString &path, qint64 size, const QByteArray &sha) const;
    void set(const QString &state, const QString &message, double progress = 0);
    void next();               // the next job, or finish
    void viaPackage();         // the remaining jobs, from the version's package
    void fetch(const Fetch &f);
    void tryMirror();
    void markReady(const Job &j);

    QJsonObject m_catalog;     // models
    QString m_model = QStringLiteral("keel");
    QString m_state = QStringLiteral("idle");
    QString m_message;
    double m_progress = 0;
    QVariantList m_files;
    QString m_customPath;

    QNetworkAccessManager *m_net = nullptr;
    QNetworkReply *m_reply = nullptr;
    QFile *m_part = nullptr;
    QCryptographicHash m_hash{ QCryptographicHash::Sha256 };
    Fetch m_fetch;
    QStringList m_failures;    // per mirror, for the error message
    QString m_version;         // the version being prepared
    QList<Job> m_jobs;
    int m_job = 0;
    QStringList m_order;       // install order of the files being prepared
    QVariantMap m_ready;       // name -> { name, path, verified }
    qint64 m_totalBytes = 0, m_doneBytes = 0;
    QFutureWatcher<QString> m_unpack;
    int m_generation = 0;
};
