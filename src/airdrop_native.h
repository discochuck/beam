#pragma once

#include <QDBusAbstractAdaptor>
#include <QDBusConnection>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QObject>
#include <QProcess>
#include <QSslCertificate>
#include <QSslKey>
#include <QSslSocket>
#include <QTcpServer>

// BlueZ org.bluez.LEAdvertisement1 D-Bus adaptor for Apple Continuity AirDrop wake beacon.
class AirDropBleAdaptor : public QDBusAbstractAdaptor {
    Q_OBJECT
    Q_CLASSINFO("D-Bus Interface", "org.bluez.LEAdvertisement1")
    Q_PROPERTY(QString Type READ type)
    Q_PROPERTY(QVariantMap ManufacturerData READ manufacturerData)

public:
    explicit AirDropBleAdaptor(QObject *parent = nullptr);

    QString type() const { return QStringLiteral("peripheral"); }
    QVariantMap manufacturerData() const;

    // Builds the 20-byte Apple Continuity AirDrop ("Everyone" wake) payload.
    static QByteArray buildContinuityPayload();

public slots:
    void Release();
};

// Native AirDrop receiver stack:
//  1. Apple Continuity BLE wake beacon (BlueZ LEAdvertisingManager1)
//  2. _airdrop._tcp mDNS publisher (port 8770, TXT flags=0x3fb)
//  3. Self-signed TLS HTTPS server on port 8770 (/Discover, /Ask, /Upload)
//  4. Interactive /Ask Accept/Decline + on-demand awdl0 status helper
class AirDropNativeService : public QObject {
    Q_OBJECT

public:
    struct AskInfo {
        QString senderName;
        QString fileSummary;
        int fileCount = 0;
    };

    explicit AirDropNativeService(const QString &deviceName,
                                  const QString &downloadDir,
                                  bool autoAccept = false,
                                  quint16 httpsPort = 8770,
                                  QObject *parent = nullptr);
    ~AirDropNativeService() override;

    void setEnabled(bool enabled);
    bool isEnabled() const { return m_enabled; }
    bool hasAwdlInterface() const;
    QString awdlIpv6Address() const;
    bool tlsReady() const { return !m_cert.isNull() && !m_key.isNull(); }
    bool bleRegistered() const { return m_bleRegistered; }
    quint16 listenPort() const { return m_server.serverPort(); }
    bool hasPendingAsk() const { return m_pendingAskSock != nullptr; }

    void respondToAsk(bool accept);

    static bool ensureSelfSignedCert(const QString &certPath,
                                     const QString &keyPath,
                                     QSslCertificate *outCert,
                                     QSslKey *outKey);
    static QByteArray buildDiscoverResponsePlist(const QString &deviceName);
    static AskInfo parseAskBody(const QByteArray &body);

signals:
    void incomingAsk(const QString &senderName, const QString &fileSummary);
    void fileReceived(const QString &savedPath, const QString &senderName);
    void statusChanged(const QString &summary);

private:
    class TlsServer : public QTcpServer {
    public:
        explicit TlsServer(AirDropNativeService *owner) : QTcpServer(owner), m_owner(owner) {}
    protected:
        void incomingConnection(qintptr handle) override;
    private:
        AirDropNativeService *m_owner;
    };

    void startBleBeacon();
    void stopBleBeacon();
    void startMdnsPublish();
    void stopMdnsPublish();
    void startHttpsServer();
    void stopHttpsServer();
    void handleTlsSocket(QSslSocket *sock);
    void handleHttpRequest(QSslSocket *sock, const QByteArray &raw);
    static void sendReply(QSslSocket *sock, int code, const char *reason,
                          const char *ctype, const QByteArray &payload);

    QString m_deviceName;
    QString m_downloadDir;
    bool m_autoAccept = false;
    quint16 m_httpsPort = 8770;
    bool m_enabled = false;
    bool m_bleRegistered = false;
    QString m_bleAdapterPath;

    AirDropBleAdaptor *m_bleAdaptor = nullptr;
    QProcess m_mdnsProc;
    TlsServer m_server;
    QSslCertificate m_cert;
    QSslKey m_key;

    QSslSocket *m_pendingAskSock = nullptr;
    QString m_lastSenderName;
};
