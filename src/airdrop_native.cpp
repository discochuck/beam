#include "airdrop_native.h"
#include "backend.h"

#include <QDBusInterface>
#include <QDBusMessage>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QNetworkInterface>
#include <QProcess>
#include <QRegularExpression>
#include <QSslConfiguration>
#include <QStandardPaths>
#include <QTemporaryFile>

static constexpr const char *kBleAdvPath = "/org/omarchy/beam/airdrop_adv";

AirDropBleAdaptor::AirDropBleAdaptor(QObject *parent)
    : QDBusAbstractAdaptor(parent) {}

QByteArray AirDropBleAdaptor::buildContinuityPayload() {
    // Apple Continuity AirDrop wake beacon (Company ID 0x004C, Type 0x05, Len 0x12 = 18 bytes):
    //   [0]     = 0x05 (AirDrop Continuity type)
    //   [1]     = 0x12 (18 bytes payload)
    //   [2..9]  = 8 zero bytes (reserved)
    //   [10]    = 0x01 (AirDrop version)
    //   [11..18]= 8 zero bytes (short contact hashes = 0 for "Everyone" mode)
    //   [19]    = 0x00 (reserved)
    QByteArray p(20, '\0');
    p[0] = static_cast<char>(0x05);
    p[1] = static_cast<char>(0x12);
    p[10] = static_cast<char>(0x01);
    return p;
}

QVariantMap AirDropBleAdaptor::manufacturerData() const {
    QVariantMap m;
    m.insert(QString::number(0x004C), QVariant::fromValue(buildContinuityPayload()));
    return m;
}

void AirDropBleAdaptor::Release() {
    // Called by BlueZ if the advertisement is released externally.
}

AirDropNativeService::AirDropNativeService(const QString &deviceName,
                                           const QString &downloadDir,
                                           bool autoAccept,
                                           quint16 httpsPort,
                                           QObject *parent)
    : QObject(parent),
      m_deviceName(deviceName),
      m_downloadDir(downloadDir),
      m_autoAccept(autoAccept),
      m_httpsPort(httpsPort),
      m_server(this) {
    m_bleAdaptor = new AirDropBleAdaptor(this);

    const QString cfgDir = QStandardPaths::writableLocation(QStandardPaths::AppConfigLocation);
    QDir().mkpath(cfgDir);
    ensureSelfSignedCert(cfgDir + "/airdrop.crt", cfgDir + "/airdrop.key", &m_cert, &m_key);
}

AirDropNativeService::~AirDropNativeService() {
    setEnabled(false);
}

bool AirDropNativeService::hasAwdlInterface() const {
    const QNetworkInterface iface = QNetworkInterface::interfaceFromName(QStringLiteral("awdl0"));
    return iface.isValid();
}

QString AirDropNativeService::awdlIpv6Address() const {
    const QNetworkInterface iface = QNetworkInterface::interfaceFromName(QStringLiteral("awdl0"));
    if (!iface.isValid())
        return {};
    for (const QNetworkAddressEntry &entry : iface.addressEntries()) {
        const QHostAddress ip = entry.ip();
        if (ip.protocol() == QAbstractSocket::IPv6Protocol && ip.isLinkLocal())
            return ip.toString();
    }
    return {};
}

bool AirDropNativeService::ensureSelfSignedCert(const QString &certPath,
                                                const QString &keyPath,
                                                QSslCertificate *outCert,
                                                QSslKey *outKey) {
    if (!QFileInfo::exists(certPath) || !QFileInfo::exists(keyPath)) {
        QProcess p;
        p.start(QStringLiteral("openssl"), {
            QStringLiteral("req"), QStringLiteral("-x509"),
            QStringLiteral("-newkey"), QStringLiteral("ec"),
            QStringLiteral("-pkeyopt"), QStringLiteral("ec_paramgen_curve:prime256v1"),
            QStringLiteral("-nodes"),
            QStringLiteral("-days"), QStringLiteral("3650"),
            QStringLiteral("-subj"), QStringLiteral("/CN=OmarchyAirDrop"),
            QStringLiteral("-keyout"), keyPath,
            QStringLiteral("-out"), certPath,
        });
        if (!p.waitForFinished(8000) || p.exitCode() != 0)
            return false;
    }

    QFile cf(certPath), kf(keyPath);
    if (!cf.open(QIODevice::ReadOnly) || !kf.open(QIODevice::ReadOnly))
        return false;

    QSslCertificate cert(cf.readAll(), QSsl::Pem);
    QSslKey key(kf.readAll(), QSsl::Ec, QSsl::Pem);
    if (key.isNull()) {
        kf.seek(0);
        key = QSslKey(kf.readAll(), QSsl::Rsa, QSsl::Pem);
    }
    if (cert.isNull() || key.isNull())
        return false;

    if (outCert) *outCert = cert;
    if (outKey) *outKey = key;
    return true;
}

QByteArray AirDropNativeService::buildDiscoverResponsePlist(const QString &deviceName) {
    QString safe = deviceName;
    safe.replace('&', QStringLiteral("&amp;"))
        .replace('<', QStringLiteral("&lt;"))
        .replace('>', QStringLiteral("&gt;"));

    const QString xml = QStringLiteral(
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" "
        "\"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n"
        "<dict>\n"
        "  <key>ReceiverComputerName</key><string>%1</string>\n"
        "  <key>ReceiverModelName</key><string>Omarchy</string>\n"
        "  <key>ReceiverMediaCapabilities</key>\n"
        "  <data>eyJWZXJzaW9uIjoxfQ==</data>\n"
        "</dict>\n"
        "</plist>\n").arg(safe);
    return xml.toUtf8();
}

AirDropNativeService::AskInfo AirDropNativeService::parseAskBody(const QByteArray &body) {
    AskInfo info;
    info.senderName = QStringLiteral("Apple Device");

    const QString text = QString::fromUtf8(body);
    // XML plist parsing (standard AirDrop /Ask and Beam loopback)
    static const QRegularExpression senderRe(
        QStringLiteral("<key>SenderComputerName</key>\\s*<string>([^<]+)</string>"));
    const auto sm = senderRe.match(text);
    if (sm.hasMatch())
        info.senderName = sm.captured(1).trimmed();

    static const QRegularExpression fileRe(
        QStringLiteral("<key>FileName</key>\\s*<string>([^<]+)</string>"));
    QStringList files;
    auto it = fileRe.globalMatch(text);
    while (it.hasNext()) {
        const QString fn = it.next().captured(1).trimmed();
        if (!fn.isEmpty())
            files.append(Backend::sanitizeFileName(fn));
    }
    info.fileCount = files.size();
    if (files.size() == 1)
        info.fileSummary = files.first();
    else if (files.size() > 1)
        info.fileSummary = QStringLiteral("%1 files").arg(files.size());
    else
        info.fileSummary = QStringLiteral("Incoming AirDrop");
    return info;
}

void AirDropNativeService::respondToAsk(bool accept) {
    if (!m_pendingAskSock)
        return;
    QSslSocket *sock = m_pendingAskSock;
    m_pendingAskSock = nullptr;
    if (accept) {
        sendReply(sock, 200, "OK", "application/octet-stream",
                  buildDiscoverResponsePlist(m_deviceName));
    } else {
        sendReply(sock, 403, "Forbidden", "text/plain", "Declined\n");
    }
}

void AirDropNativeService::setEnabled(bool enabled) {
    if (m_enabled == enabled)
        return;
    m_enabled = enabled;
    if (m_enabled) {
        startHttpsServer();
        startMdnsPublish();
        startBleBeacon();
        emit statusChanged(QStringLiteral("Native AirDrop receiver active (port %1, awdl0=%2)")
                               .arg(listenPort())
                               .arg(hasAwdlInterface() ? QStringLiteral("present") : QStringLiteral("absent")));
    } else {
        if (m_pendingAskSock)
            respondToAsk(false);
        stopBleBeacon();
        stopMdnsPublish();
        stopHttpsServer();
        emit statusChanged(QStringLiteral("Native AirDrop receiver stopped"));
    }
}

void AirDropNativeService::startBleBeacon() {
    QDBusConnection bus = QDBusConnection::systemBus();
    if (!bus.isConnected())
        return;

    bus.registerObject(QString::fromLatin1(kBleAdvPath), this, QDBusConnection::ExportAdaptors);
    m_bleAdapterPath = QStringLiteral("/org/bluez/hci0");

    QDBusInterface mgr(QStringLiteral("org.bluez"),
                       m_bleAdapterPath,
                       QStringLiteral("org.bluez.LEAdvertisingManager1"),
                       bus);
    if (!mgr.isValid())
        return;

    QDBusMessage reply = mgr.call(QStringLiteral("RegisterAdvertisement"),
                                  QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kBleAdvPath))),
                                  QVariantMap{});
    m_bleRegistered = (reply.type() != QDBusMessage::ErrorMessage);
}

void AirDropNativeService::stopBleBeacon() {
    QDBusConnection bus = QDBusConnection::systemBus();
    if (m_bleRegistered && bus.isConnected() && !m_bleAdapterPath.isEmpty()) {
        QDBusInterface mgr(QStringLiteral("org.bluez"),
                           m_bleAdapterPath,
                           QStringLiteral("org.bluez.LEAdvertisingManager1"),
                           bus);
        if (mgr.isValid()) {
            mgr.call(QStringLiteral("UnregisterAdvertisement"),
                     QVariant::fromValue(QDBusObjectPath(QString::fromLatin1(kBleAdvPath))));
        }
    }
    m_bleRegistered = false;
    if (bus.isConnected())
        bus.unregisterObject(QString::fromLatin1(kBleAdvPath));
}

void AirDropNativeService::startMdnsPublish() {
    if (m_mdnsProc.state() != QProcess::NotRunning)
        return;
    const quint16 port = listenPort() ? listenPort() : m_httpsPort;
    m_mdnsProc.start(QStringLiteral("avahi-publish-service"), {
        m_deviceName,
        QStringLiteral("_airdrop._tcp"),
        QString::number(port),
        QStringLiteral("flags=0x3fb"),
    });
}

void AirDropNativeService::stopMdnsPublish() {
    if (m_mdnsProc.state() != QProcess::NotRunning) {
        m_mdnsProc.terminate();
        if (!m_mdnsProc.waitForFinished(1000))
            m_mdnsProc.kill();
    }
}

void AirDropNativeService::startHttpsServer() {
    if (m_server.isListening() || !tlsReady())
        return;
    m_server.listen(QHostAddress::Any, m_httpsPort);
}

void AirDropNativeService::stopHttpsServer() {
    if (m_server.isListening())
        m_server.close();
}

void AirDropNativeService::TlsServer::incomingConnection(qintptr handle) {
    auto *sock = new QSslSocket(this);
    if (!sock->setSocketDescriptor(handle)) {
        sock->deleteLater();
        return;
    }
    QSslConfiguration cfg = QSslConfiguration::defaultConfiguration();
    cfg.setLocalCertificate(m_owner->m_cert);
    cfg.setPrivateKey(m_owner->m_key);
    cfg.setPeerVerifyMode(QSslSocket::VerifyNone);
    sock->setSslConfiguration(cfg);

    QObject::connect(sock, &QSslSocket::disconnected, m_owner, [this, sock]() {
        if (m_owner->m_pendingAskSock == sock)
            m_owner->m_pendingAskSock = nullptr;
        sock->deleteLater();
    });
    QObject::connect(sock, &QSslSocket::readyRead, m_owner, [this, sock]() {
        m_owner->handleTlsSocket(sock);
    });
    sock->startServerEncryption();
}

void AirDropNativeService::handleTlsSocket(QSslSocket *sock) {
    QByteArray buf = sock->property("rxBuf").toByteArray();
    buf.append(sock->readAll());
    const int hdrEnd = buf.indexOf("\r\n\r\n");
    if (hdrEnd < 0) {
        sock->setProperty("rxBuf", buf);
        return;
    }
    const QByteArray hdrs = buf.left(hdrEnd);
    qint64 contentLen = 0;
    for (const QByteArray &line : hdrs.split('\n')) {
        if (line.toLower().startsWith("content-length:"))
            contentLen = line.mid(15).trimmed().toLongLong();
    }
    if (buf.size() < hdrEnd + 4 + contentLen) {
        sock->setProperty("rxBuf", buf);
        return;
    }
    sock->setProperty("rxBuf", QByteArray{});
    handleHttpRequest(sock, buf);
}

void AirDropNativeService::sendReply(QSslSocket *sock, int code, const char *reason,
                                     const char *ctype, const QByteArray &payload) {
    QByteArray resp = "HTTP/1.1 " + QByteArray::number(code) + " " + reason + "\r\n"
                      "Content-Type: " + ctype + "\r\n"
                      "Content-Length: " + QByteArray::number(payload.size()) + "\r\n"
                      "Connection: close\r\n\r\n" + payload;
    sock->write(resp);
    sock->flush();
    sock->disconnectFromHost();
}

void AirDropNativeService::handleHttpRequest(QSslSocket *sock, const QByteArray &raw) {
    const int hdrEnd = raw.indexOf("\r\n\r\n");
    const QByteArray firstLine = raw.left(raw.indexOf("\r\n"));
    const QList<QByteArray> parts = firstLine.split(' ');
    const QByteArray path = (parts.size() >= 2) ? parts[1] : QByteArrayLiteral("/");
    const QByteArray body = raw.mid(hdrEnd + 4);

    if (path == "/Discover") {
        sendReply(sock, 200, "OK", "application/octet-stream", buildDiscoverResponsePlist(m_deviceName));
        return;
    }
    if (path == "/Ask") {
        const AskInfo ask = parseAskBody(body);
        m_lastSenderName = ask.senderName;
        if (m_autoAccept) {
            sendReply(sock, 200, "OK", "application/octet-stream", buildDiscoverResponsePlist(m_deviceName));
        } else {
            if (m_pendingAskSock)
                respondToAsk(false);
            m_pendingAskSock = sock;
            emit incomingAsk(ask.senderName, ask.fileSummary);
        }
        return;
    }
    if (path == "/Upload") {
        QDir().mkpath(m_downloadDir);
        QTemporaryFile tmp(m_downloadDir + "/.airdrop-upload-XXXXXX.cpio.gz");
        if (tmp.open()) {
            tmp.write(body);
            tmp.flush();
            QProcess extract;
            extract.setWorkingDirectory(m_downloadDir);
            extract.start(QStringLiteral("sh"), {
                QStringLiteral("-c"),
                QStringLiteral("gzip -dc \"$1\" | cpio -idmu --no-absolute-filenames 2>/dev/null"),
                QStringLiteral("sh"),
                tmp.fileName(),
            });
            extract.waitForFinished(15000);
            emit fileReceived(m_downloadDir,
                              m_lastSenderName.isEmpty() ? QStringLiteral("Apple Device") : m_lastSenderName);
        }
        sendReply(sock, 200, "OK", "application/octet-stream", QByteArray{});
        return;
    }
    sendReply(sock, 404, "Not Found", "text/plain", "Not Found\n");
}
