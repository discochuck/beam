#pragma once

#include <QAbstractListModel>
#include <QFile>
#include <QHash>
#include <QJsonObject>
#include <QNetworkAccessManager>
#include <QObject>
#include <QProcess>
#include <QSaveFile>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTimer>
#include <QUdpSocket>
#include <QVector>

class AirDropNativeService;

struct PeerInfo {
    QString id;            // fingerprint or tailscale DNS/IP
    QString alias;         // display name
    QString deviceModel;   // e.g. "Omarchy", "iPhone", "macOS"
    QString deviceType;    // "desktop", "mobile", "tablet", "headless", "unknown"
    QString ip;            // IPv4 address
    quint16 port = 53317;
    QString protocol = "http";
    QString transport = "LAN"; // "LAN", "Tailnet", "Taildrop"
    QString tailscaleName;
    qint64 lastSeenMs = 0;
};

class PeerModel : public QAbstractListModel {
    Q_OBJECT
    Q_PROPERTY(int count READ rowCount NOTIFY countChanged)

public:
    enum Roles {
        IdRole = Qt::UserRole + 1,
        AliasRole,
        DeviceModelRole,
        DeviceTypeRole,
        IpRole,
        PortRole,
        ProtocolRole,
        TransportRole,
        TailscaleNameRole,
    };

    explicit PeerModel(QObject *parent = nullptr) : QAbstractListModel(parent) {}

    int rowCount(const QModelIndex &parent = QModelIndex()) const override {
        return parent.isValid() ? 0 : m_peers.size();
    }
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

    void upsert(const PeerInfo &peer);
    void pruneStale(qint64 nowMs, qint64 maxAgeMs);
    void clearTransport(const QString &transport);
    QVector<PeerInfo> all() const { return m_peers; }
    PeerInfo at(int idx) const { return (idx >= 0 && idx < m_peers.size()) ? m_peers[idx] : PeerInfo{}; }
    int findByQuery(const QString &query) const;

signals:
    void countChanged();

private:
    QVector<PeerInfo> m_peers;
};

class Backend : public QObject {
    Q_OBJECT
    Q_PROPERTY(PeerModel *peers READ peers CONSTANT)
    Q_PROPERTY(QString selfAlias READ selfAlias CONSTANT)
    Q_PROPERTY(QString fingerprint READ fingerprint CONSTANT)
    Q_PROPERTY(bool receiving READ receiving WRITE setReceiving NOTIFY receivingChanged)
    Q_PROPERTY(bool scanning READ scanning NOTIFY scanningChanged)
    Q_PROPERTY(int selectedIndex READ selectedIndex WRITE setSelectedIndex NOTIFY selectedIndexChanged)
    Q_PROPERTY(QString selectedPeerName READ selectedPeerName NOTIFY selectedIndexChanged)
    Q_PROPERTY(bool hasSelectedPeer READ hasSelectedPeer NOTIFY selectedIndexChanged)

    // Active / latest transfer card state
    Q_PROPERTY(QString transferState READ transferState NOTIFY transferChanged) // "", "incoming_pending", "transferring", "completed", "failed"
    Q_PROPERTY(QString transferDirection READ transferDirection NOTIFY transferChanged) // "in", "out"
    Q_PROPERTY(QString transferPeerName READ transferPeerName NOTIFY transferChanged)
    Q_PROPERTY(QString transferPeerType READ transferPeerType NOTIFY transferChanged)
    Q_PROPERTY(QString transferTransport READ transferTransport NOTIFY transferChanged)
    Q_PROPERTY(QString transferSummary READ transferSummary NOTIFY transferChanged)
    Q_PROPERTY(QString transferSizeText READ transferSizeText NOTIFY transferChanged)
    Q_PROPERTY(double transferProgress READ transferProgress NOTIFY transferChanged)
    Q_PROPERTY(QString transferError READ transferError NOTIFY transferChanged)
    Q_PROPERTY(QString receivedText READ receivedText NOTIFY transferChanged)
    Q_PROPERTY(QString receivedUrl READ receivedUrl NOTIFY transferChanged)
    Q_PROPERTY(QString savedPath READ savedPath NOTIFY transferChanged)
    Q_PROPERTY(QString statusBanner READ statusBanner NOTIFY statusBannerChanged)

public:
    explicit Backend(quint16 listenPort = 53317, const QString &downloadDir = {}, bool autoAccept = false, QObject *parent = nullptr);
    ~Backend() override;

    PeerModel *peers() { return &m_peers; }
    QString selfAlias() const { return m_selfAlias; }
    QString fingerprint() const { return m_fingerprint; }
    bool receiving() const { return m_receiving; }
    void setReceiving(bool on);
    bool scanning() const { return m_scanning; }
    int selectedIndex() const { return m_selectedIndex; }
    void setSelectedIndex(int idx);
    QString selectedPeerName() const;
    bool hasSelectedPeer() const { return m_selectedIndex >= 0 && m_selectedIndex < m_peers.rowCount(); }

    QString transferState() const { return m_transferState; }
    QString transferDirection() const { return m_transferDirection; }
    QString transferPeerName() const { return m_transferPeerName; }
    QString transferPeerType() const { return m_transferPeerType; }
    QString transferTransport() const { return m_transferTransport; }
    QString transferSummary() const { return m_transferSummary; }
    QString transferSizeText() const { return m_transferSizeText; }
    double transferProgress() const { return m_transferProgress; }
    QString transferError() const { return m_transferError; }
    QString receivedText() const { return m_receivedText; }
    QString receivedUrl() const { return m_receivedUrl; }
    QString savedPath() const { return m_savedPath; }
    QString statusBanner() const { return m_statusBanner; }

    // QML / CLI actions
    Q_INVOKABLE void rescan();
    Q_INVOKABLE void pickAndSendFiles();
    Q_INVOKABLE void sendFilesToSelected(const QStringList &paths);
    Q_INVOKABLE void sendFilesToPeer(const QString &peerQuery, const QStringList &paths);
    Q_INVOKABLE void sendClipboardToSelected();
    Q_INVOKABLE void sendTextToPeer(const QString &peerQuery, const QString &text);
    Q_INVOKABLE void acceptIncoming();
    Q_INVOKABLE void declineIncoming();
    Q_INVOKABLE void dismissTransfer();
    Q_INVOKABLE void openInFolio();
    Q_INVOKABLE void copyReceived();
    Q_INVOKABLE void openReceivedUrl();

    // Helpers exposed for unit tests and CLI
    void injectDemoState();
    static QString sanitizeFileName(const QString &name);
    static QString formatBytes(qint64 bytes);
    static QString extractHttpUrl(const QString &text);
    static bool parseAvahiAirDropLine(const QString &line, PeerInfo *out);
    static QByteArray buildAirDropAskPlist(const QString &senderName, const QStringList &filePaths);
    QJsonObject localDeviceInfo(bool announcement = false) const;
    QJsonObject statusJson() const;

signals:
    void receivingChanged();
    void scanningChanged();
    void selectedIndexChanged();
    void transferChanged();
    void statusBannerChanged();
    void cliTransferFinished(bool ok, const QString &message);

private:
    struct PendingFile {
        QString id;
        QString fileName;
        qint64 size = 0;
        QString fileType;
        QString preview;
        QString token;
        bool done = false;
    };

    struct HttpConn {
        QTcpSocket *socket = nullptr;
        QByteArray headerBuf;
        bool headersParsed = false;
        QString method;
        QString path;
        QString query;
        qint64 contentLength = 0;
        qint64 bodyReceived = 0;
        QByteArray bodyBuf;
        QSaveFile *uploadFile = nullptr;
        QString uploadSessionId;
        QString uploadFileId;
        QString uploadSavedPath;
    };

    void startListening();
    void stopListening();
    void sendMulticastAnnounce();
    void onUdpReadyRead();
    void pollTailscale();
    void pollAirDrop();
    void handleNewConnection();
    void onSocketReadyRead(QTcpSocket *sock);
    void dispatchHttpRequest(HttpConn *conn);
    void finishUploadStream(HttpConn *conn);
    void sendHttpResponse(QTcpSocket *sock, int status, const QByteArray &statusText,
                          const QByteArray &contentType, const QByteArray &body);
    void sendViaLocalSend(const PeerInfo &peer, const QStringList &paths, const QString &inlineText);
    void sendViaTaildrop(const PeerInfo &peer, const QStringList &paths, const QString &inlineText);
    void sendViaAirDrop(const PeerInfo &peer, const QStringList &paths);
    void setBanner(const QString &msg);

    PeerModel m_peers;
    QString m_selfAlias;
    QString m_fingerprint;
    QString m_downloadDir;
    quint16 m_port = 53317;
    bool m_receiving = true;
    bool m_autoAccept = false;
    bool m_scanning = false;
    int m_selectedIndex = -1;

    QUdpSocket m_udp;
    QTcpServer m_server;
    QHash<QTcpSocket *, HttpConn *> m_conns;
    QNetworkAccessManager m_nam;
    QProcess m_tailscaleProc;
    QProcess m_airdropProc;
    QTimer m_announceTimer;
    QTimer m_tailscaleTimer;
    QTimer m_bannerTimer;
    AirDropNativeService *m_airdropNative = nullptr;

    // Pending incoming LocalSend session
    QString m_pendingSessionId;
    QTcpSocket *m_pendingPrepareSock = nullptr;
    QHash<QString, PendingFile> m_pendingFiles;
    qint64 m_incomingTotalBytes = 0;
    qint64 m_incomingDoneBytes = 0;

    // Transfer UI state
    QString m_transferState;
    QString m_transferDirection;
    QString m_transferPeerName;
    QString m_transferPeerType;
    QString m_transferTransport;
    QString m_transferSummary;
    QString m_transferSizeText;
    double m_transferProgress = 0.0;
    QString m_transferError;
    QString m_receivedText;
    QString m_receivedUrl;
    QString m_savedPath;
    QString m_statusBanner;
};
