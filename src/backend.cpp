#include "backend.h"
#include "airdrop_native.h"

#include <QClipboard>
#include <QCryptographicHash>
#include <QDateTime>
#include <QDBusConnection>
#include <QDBusMessage>
#include <QDBusObjectPath>
#include <QDBusVariant>
#include <QDesktopServices>
#include <QDir>
#include <QFileInfo>
#include <QGuiApplication>
#include <QHostAddress>
#include <QHostInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QMimeDatabase>
#include <QNetworkInterface>
#include <QNetworkReply>
#include <QNetworkRequest>
#include <QRegularExpression>
#include <QStandardPaths>
#include <QUrl>
#include <QUrlQuery>
#include <QUuid>

namespace {
const QHostAddress kMulticastAddr(QStringLiteral("224.0.0.167"));
constexpr quint16 kLocalSendPort = 53317;
} // namespace

// ---------------------------------------------------------------------------
// PeerModel
// ---------------------------------------------------------------------------

QVariant PeerModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() < 0 || index.row() >= m_peers.size())
        return {};
    const auto &p = m_peers.at(index.row());
    switch (role) {
    case IdRole: return p.id;
    case AliasRole: return p.alias;
    case DeviceModelRole: return p.deviceModel;
    case DeviceTypeRole: return p.deviceType;
    case IpRole: return p.ip;
    case PortRole: return p.port;
    case ProtocolRole: return p.protocol;
    case TransportRole: return p.transport;
    case TailscaleNameRole: return p.tailscaleName;
    }
    return {};
}

QHash<int, QByteArray> PeerModel::roleNames() const {
    return {
        {IdRole, "peerId"},
        {AliasRole, "alias"},
        {DeviceModelRole, "deviceModel"},
        {DeviceTypeRole, "deviceType"},
        {IpRole, "ip"},
        {PortRole, "port"},
        {ProtocolRole, "protocol"},
        {TransportRole, "transport"},
        {TailscaleNameRole, "tailscaleName"},
    };
}

void PeerModel::upsert(const PeerInfo &peer) {
    for (int i = 0; i < m_peers.size(); ++i) {
        if (m_peers[i].id == peer.id || (!peer.ip.isEmpty() && m_peers[i].ip == peer.ip)) {
            m_peers[i] = peer;
            const auto idx = index(i);
            emit dataChanged(idx, idx);
            return;
        }
    }
    beginInsertRows(QModelIndex(), m_peers.size(), m_peers.size());
    m_peers.push_back(peer);
    endInsertRows();
    emit countChanged();
}

void PeerModel::pruneStale(qint64 nowMs, qint64 maxAgeMs) {
    for (int i = m_peers.size() - 1; i >= 0; --i) {
        if (m_peers[i].transport == "LAN" && (nowMs - m_peers[i].lastSeenMs) > maxAgeMs) {
            beginRemoveRows(QModelIndex(), i, i);
            m_peers.removeAt(i);
            endRemoveRows();
            emit countChanged();
        }
    }
}

void PeerModel::clearTransport(const QString &transport) {
    for (int i = m_peers.size() - 1; i >= 0; --i) {
        if (m_peers[i].transport == transport) {
            beginRemoveRows(QModelIndex(), i, i);
            m_peers.removeAt(i);
            endRemoveRows();
            emit countChanged();
        }
    }
}

int PeerModel::findByQuery(const QString &query) const {
    const QString q = query.trimmed().toLower();
    if (q.isEmpty())
        return -1;
    for (int i = 0; i < m_peers.size(); ++i) {
        const auto &p = m_peers[i];
        if (p.alias.toLower() == q || p.ip == q || p.tailscaleName.toLower() == q ||
            p.id.toLower().startsWith(q))
            return i;
    }
    for (int i = 0; i < m_peers.size(); ++i) {
        const auto &p = m_peers[i];
        if (p.alias.toLower().contains(q) || p.tailscaleName.toLower().contains(q))
            return i;
    }
    return -1;
}

// ---------------------------------------------------------------------------
// Backend
// ---------------------------------------------------------------------------

Backend::Backend(quint16 listenPort, const QString &downloadDir, bool autoAccept, QObject *parent)
    : QObject(parent),
      m_selfAlias(QHostInfo::localHostName()),
      m_downloadDir(downloadDir.isEmpty() ? QStandardPaths::writableLocation(QStandardPaths::DownloadLocation) + "/Beam" : downloadDir),
      m_port(listenPort),
      m_autoAccept(autoAccept) {
    if (m_selfAlias.isEmpty())
        m_selfAlias = "omarchy";
    m_fingerprint = QString::fromLatin1(
        QCryptographicHash::hash((m_selfAlias + "-" + QUuid::createUuid().toString()).toUtf8(),
                                 QCryptographicHash::Sha256)
            .toHex()
            .toUpper());

    connect(&m_peers, &PeerModel::countChanged, this, [this] {
        if (m_peers.rowCount() > 0 && m_selectedIndex < 0)
            setSelectedIndex(0);
        else if (m_selectedIndex >= m_peers.rowCount())
            setSelectedIndex(m_peers.rowCount() - 1);
        emit selectedIndexChanged();
    });

    connect(&m_udp, &QUdpSocket::readyRead, this, &Backend::onUdpReadyRead);
    connect(&m_server, &QTcpServer::newConnection, this, &Backend::handleNewConnection);

    m_announceTimer.setInterval(5000);
    connect(&m_announceTimer, &QTimer::timeout, this, [this] {
        m_peers.pruneStale(QDateTime::currentMSecsSinceEpoch(), 20000);
        if (m_receiving)
            sendMulticastAnnounce();
    });

    m_tailscaleTimer.setInterval(8000);
    connect(&m_tailscaleTimer, &QTimer::timeout, this, [this] {
        pollTailscale();
        pollAirDrop();
    });
    connect(&m_airdropProc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        if (code != 0 || status != QProcess::NormalExit)
            return;
        const auto lines = QString::fromUtf8(m_airdropProc.readAllStandardOutput()).split('\n', Qt::SkipEmptyParts);
        for (const auto &line : lines) {
            PeerInfo p;
            if (parseAvahiAirDropLine(line, &p))
                m_peers.upsert(p);
        }
    });
    connect(&m_tailscaleProc, &QProcess::finished, this, [this](int code, QProcess::ExitStatus status) {
        m_scanning = false;
        emit scanningChanged();
        if (code != 0 || status != QProcess::NormalExit)
            return;
        const auto doc = QJsonDocument::fromJson(m_tailscaleProc.readAllStandardOutput()).object();
        const auto peersObj = doc.value("Peer").toObject();
        const qint64 now = QDateTime::currentMSecsSinceEpoch();
        for (auto it = peersObj.begin(); it != peersObj.end(); ++it) {
            const auto po = it.value().toObject();
            if (!po.value("Online").toBool())
                continue;
            const auto ips = po.value("TailscaleIPs").toArray();
            QString ip4;
            for (const auto &v : ips) {
                const QString s = v.toString();
                if (!s.contains(':')) {
                    ip4 = s;
                    break;
                }
            }
            if (ip4.isEmpty())
                continue;
            PeerInfo p;
            p.id = "ts:" + ip4;
            p.alias = po.value("HostName").toString();
            p.tailscaleName = po.value("DNSName").toString().chopped(
                po.value("DNSName").toString().endsWith('.') ? 1 : 0);
            const QString os = po.value("OS").toString().toLower();
            p.deviceModel = po.value("OS").toString();
            if (os.contains("ios"))
                p.deviceType = "mobile";
            else if (os.contains("android"))
                p.deviceType = "mobile";
            else if (os.contains("macos"))
                p.deviceType = "desktop";
            else
                p.deviceType = "desktop";
            p.ip = ip4;
            p.port = kLocalSendPort;
            p.protocol = "http";
            p.transport = "Taildrop";
            p.lastSeenMs = now;
            m_peers.upsert(p);
        }
    });

    m_bannerTimer.setSingleShot(true);
    m_bannerTimer.setInterval(3000);
    connect(&m_bannerTimer, &QTimer::timeout, this, [this] {
        m_statusBanner.clear();
        emit statusBannerChanged();
    });

    m_airdropNative = new AirDropNativeService(m_selfAlias, m_downloadDir, m_autoAccept, 8770, this);
    connect(m_airdropNative, &AirDropNativeService::incomingAsk, this, [this](const QString &sender, const QString &summary) {
        m_transferState = QStringLiteral("incoming_pending");
        m_transferDirection = QStringLiteral("in");
        m_transferPeerName = sender;
        m_transferPeerType = QStringLiteral("mobile");
        m_transferTransport = QStringLiteral("AirDrop");
        m_transferSummary = summary;
        m_transferProgress = 0.0;
        emit transferChanged();
    });
    connect(m_airdropNative, &AirDropNativeService::fileReceived, this, [this](const QString &savedPath, const QString &sender) {
        m_transferState = QStringLiteral("completed");
        m_transferDirection = QStringLiteral("in");
        m_transferPeerName = sender;
        m_transferTransport = QStringLiteral("AirDrop");
        m_savedPath = savedPath;
        m_transferSummary = QStringLiteral("Received via AirDrop");
        m_transferProgress = 1.0;
        emit transferChanged();
    });

    if (m_port > 0)
        startListening();
    m_announceTimer.start();
    m_tailscaleTimer.start();
    pollTailscale();
}

Backend::~Backend() {
    stopListening();
    if (m_tailscaleProc.state() != QProcess::NotRunning) {
        m_tailscaleProc.kill();
        m_tailscaleProc.waitForFinished(500);
    }
}

void Backend::setReceiving(bool on) {
    if (m_receiving == on)
        return;
    m_receiving = on;
    if (on)
        startListening();
    else
        stopListening();
    emit receivingChanged();
}

void Backend::setSelectedIndex(int idx) {
    if (idx < -1)
        idx = -1;
    if (idx >= m_peers.rowCount())
        idx = m_peers.rowCount() - 1;
    if (m_selectedIndex == idx)
        return;
    m_selectedIndex = idx;
    emit selectedIndexChanged();
}

QString Backend::selectedPeerName() const {
    return hasSelectedPeer() ? m_peers.at(m_selectedIndex).alias : QString();
}

void Backend::startListening() {
    if (!m_server.isListening())
        m_server.listen(QHostAddress::AnyIPv4, m_port);

    if (m_udp.state() != QAbstractSocket::BoundState) {
        if (m_udp.bind(QHostAddress::AnyIPv4, kLocalSendPort,
                       QUdpSocket::ShareAddress | QUdpSocket::ReuseAddressHint)) {
            for (const auto &iface : QNetworkInterface::allInterfaces()) {
                if ((iface.flags() & QNetworkInterface::IsUp) &&
                    (iface.flags() & QNetworkInterface::CanMulticast) &&
                    !(iface.flags() & QNetworkInterface::IsLoopBack)) {
                    m_udp.joinMulticastGroup(kMulticastAddr, iface);
                }
            }
        }
    }
    sendMulticastAnnounce();
    if (m_airdropNative && m_port > 0)
        m_airdropNative->setEnabled(true);
}

void Backend::stopListening() {
    if (m_airdropNative)
        m_airdropNative->setEnabled(false);
    if (m_server.isListening())
        m_server.close();
    if (m_udp.state() == QAbstractSocket::BoundState)
        m_udp.close();
}

QJsonObject Backend::localDeviceInfo(bool announcement) const {
    QJsonObject obj{
        {"alias", m_selfAlias},
        {"version", "2.0"},
        {"deviceModel", "Omarchy"},
        {"deviceType", "desktop"},
        {"fingerprint", m_fingerprint},
        {"port", static_cast<int>(m_server.isListening() ? m_server.serverPort() : m_port)},
        {"protocol", "http"},
        {"download", false},
    };
    if (announcement)
        obj.insert("announcement", true);
    return obj;
}

void Backend::sendMulticastAnnounce() {
    if (m_udp.state() != QAbstractSocket::BoundState)
        return;
    const QByteArray payload = QJsonDocument(localDeviceInfo(true)).toJson(QJsonDocument::Compact);
    m_udp.writeDatagram(payload, kMulticastAddr, kLocalSendPort);
}

void Backend::onUdpReadyRead() {
    while (m_udp.hasPendingDatagrams()) {
        QByteArray buf;
        buf.resize(static_cast<int>(m_udp.pendingDatagramSize()));
        QHostAddress sender;
        quint16 senderPort = 0;
        m_udp.readDatagram(buf.data(), buf.size(), &sender, &senderPort);

        const auto obj = QJsonDocument::fromJson(buf).object();
        const QString fp = obj.value("fingerprint").toString();
        if (fp.isEmpty() || fp == m_fingerprint)
            continue;

        PeerInfo p;
        p.id = fp;
        p.alias = obj.value("alias").toString("Unknown");
        p.deviceModel = obj.value("deviceModel").toString();
        p.deviceType = obj.value("deviceType").toString("desktop");
        p.ip = QHostAddress(sender.toIPv4Address()).toString();
        p.port = static_cast<quint16>(obj.value("port").toInt(kLocalSendPort));
        p.protocol = obj.value("protocol").toString("http");
        p.transport = "LAN";
        p.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
        m_peers.upsert(p);

        if (obj.value("announcement").toBool() && m_receiving) {
            QNetworkRequest req(QUrl(QString("%1://%2:%3/api/localsend/v2/register")
                                         .arg(p.protocol, p.ip)
                                         .arg(p.port)));
            req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
            auto *reply = m_nam.post(req, QJsonDocument(localDeviceInfo(false)).toJson(QJsonDocument::Compact));
            connect(reply, &QNetworkReply::finished, reply, &QObject::deleteLater);
        }
    }
}

void Backend::pollTailscale() {
    const QString ts = QStandardPaths::findExecutable("tailscale");
    if (ts.isEmpty() || m_tailscaleProc.state() != QProcess::NotRunning)
        return;
    m_scanning = true;
    emit scanningChanged();
    m_tailscaleProc.start(ts, {"status", "--json"});
}

void Backend::pollAirDrop() {
    const QString avahi = QStandardPaths::findExecutable("avahi-browse");
    if (avahi.isEmpty() || m_airdropProc.state() != QProcess::NotRunning)
        return;
    m_airdropProc.start(avahi, {"-r", "-p", "-t", "_airdrop._tcp"});
}

bool Backend::parseAvahiAirDropLine(const QString &line, PeerInfo *out) {
    // Parseable avahi-browse -r -p format:
    // =;awdl0;IPv6;a1b2c3d4e5f6;_airdrop._tcp;local;iPhone.local;fe80::1;8770;"flags=1019"
    const QStringList cols = line.split(';');
    if (cols.size() < 9 || cols[0] != "=")
        return false;
    const QString iface = cols[1];
    const QString serviceId = cols[3];
    const QString host = cols[6];
    const QString addr = cols[7];
    const quint16 port = static_cast<quint16>(cols[8].toUInt());
    if (addr.isEmpty() || port == 0)
        return false;

    PeerInfo p;
    p.id = "airdrop:" + serviceId;
    p.alias = host.endsWith(".local") ? host.chopped(6) : host;
    p.deviceModel = "Apple AirDrop";
    p.deviceType = p.alias.toLower().contains("iphone") ? "mobile"
                 : (p.alias.toLower().contains("ipad") ? "tablet" : "desktop");
    p.ip = addr.contains(':') && !iface.isEmpty() ? (addr + "%" + iface) : addr;
    p.port = port;
    p.protocol = "https";
    p.transport = "AirDrop";
    p.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
    if (out)
        *out = p;
    return true;
}

QByteArray Backend::buildAirDropAskPlist(const QString &senderName, const QStringList &filePaths) {
    QString xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n<dict>\n"
        "  <key>SenderComputerName</key><string>" + senderName.toHtmlEscaped() + "</string>\n"
        "  <key>SenderModelName</key><string>Omarchy</string>\n"
        "  <key>ConvertMediaFormats</key><false/>\n"
        "  <key>Files</key>\n  <array>\n";
    for (const auto &path : filePaths) {
        const QFileInfo fi(path);
        const QString name = fi.fileName().toHtmlEscaped();
        xml +=
            "    <dict>\n"
            "      <key>FileName</key><string>" + name + "</string>\n"
            "      <key>FileType</key><string>public.data</string>\n"
            "      <key>FileBomPath</key><string>./" + name + "</string>\n"
            "      <key>FileIsDirectory</key><false/>\n"
            "    </dict>\n";
    }
    xml += "  </array>\n</dict>\n</plist>\n";
    return xml.toUtf8();
}

void Backend::rescan() {
    sendMulticastAnnounce();
    pollTailscale();
    pollAirDrop();
    setBanner(tr("Scanning LAN, Tailscale & AirDrop…"));
}

// ---------------------------------------------------------------------------
// Streaming LocalSend v2 HTTP Server
// ---------------------------------------------------------------------------

void Backend::handleNewConnection() {
    while (auto *sock = m_server.nextPendingConnection()) {
        auto *conn = new HttpConn();
        conn->socket = sock;
        m_conns.insert(sock, conn);
        connect(sock, &QTcpSocket::readyRead, this, [this, sock] { onSocketReadyRead(sock); });
        connect(sock, &QTcpSocket::disconnected, this, [this, sock] {
            if (m_pendingPrepareSock == sock)
                m_pendingPrepareSock = nullptr;
            if (auto *c = m_conns.take(sock)) {
                if (c->uploadFile) {
                    c->uploadFile->cancelWriting();
                    delete c->uploadFile;
                }
                delete c;
            }
            sock->deleteLater();
        });
    }
}

void Backend::onSocketReadyRead(QTcpSocket *sock) {
    auto *conn = m_conns.value(sock);
    if (!conn)
        return;

    if (!conn->headersParsed) {
        conn->headerBuf.append(sock->readAll());
        const int sep = conn->headerBuf.indexOf("\r\n\r\n");
        if (sep < 0)
            return;

        const QByteArray head = conn->headerBuf.left(sep);
        const QByteArray extra = conn->headerBuf.mid(sep + 4);
        conn->headerBuf.clear();
        conn->headersParsed = true;

        const QList<QByteArray> lines = head.split('\n');
        if (lines.isEmpty()) {
            sendHttpResponse(sock, 400, "Bad Request", "text/plain", "Malformed request");
            return;
        }
        const QList<QByteArray> parts = lines.first().trimmed().split(' ');
        if (parts.size() >= 2) {
            conn->method = QString::fromLatin1(parts[0]);
            const QUrl u = QUrl::fromEncoded(parts[1]);
            conn->path = u.path();
            conn->query = u.query();
        }
        for (int i = 1; i < lines.size(); ++i) {
            const QByteArray line = lines[i].trimmed();
            if (line.toLower().startsWith("content-length:"))
                conn->contentLength = line.mid(15).trimmed().toLongLong();
        }

        // If this is a streaming file upload, open QSaveFile immediately.
        if (conn->method == "POST" && conn->path == "/api/localsend/v2/upload") {
            const QUrlQuery q(conn->query);
            const QString sid = q.queryItemValue("sessionId");
            const QString fid = q.queryItemValue("fileId");
            const QString tok = q.queryItemValue("token");
            if (sid != m_pendingSessionId || !m_pendingFiles.contains(fid) || m_pendingFiles[fid].token != tok) {
                sendHttpResponse(sock, 403, "Forbidden", "text/plain", "Invalid session or token");
                return;
            }
            QDir().mkpath(m_downloadDir);
            const QString clean = sanitizeFileName(m_pendingFiles[fid].fileName);
            QString dest = m_downloadDir + "/" + clean;
            if (QFileInfo::exists(dest)) {
                const QFileInfo fi(clean);
                dest = QString("%1/%2-%3.%4")
                           .arg(m_downloadDir, fi.completeBaseName(),
                                QString::number(QDateTime::currentSecsSinceEpoch()), fi.suffix());
            }
            conn->uploadSessionId = sid;
            conn->uploadFileId = fid;
            conn->uploadSavedPath = dest;
            conn->uploadFile = new QSaveFile(dest);
            if (!conn->uploadFile->open(QIODevice::WriteOnly)) {
                sendHttpResponse(sock, 500, "Internal Server Error", "text/plain", "Cannot open output file");
                return;
            }
        }

        if (!extra.isEmpty()) {
            if (conn->uploadFile) {
                conn->uploadFile->write(extra);
                conn->bodyReceived += extra.size();
                m_incomingDoneBytes += extra.size();
                if (m_incomingTotalBytes > 0)
                    m_transferProgress = std::min(1.0, double(m_incomingDoneBytes) / double(m_incomingTotalBytes));
                emit transferChanged();
            } else {
                conn->bodyBuf.append(extra);
                conn->bodyReceived += extra.size();
            }
        }
    } else {
        const QByteArray chunk = sock->readAll();
        if (conn->uploadFile) {
            conn->uploadFile->write(chunk);
            conn->bodyReceived += chunk.size();
            m_incomingDoneBytes += chunk.size();
            if (m_incomingTotalBytes > 0)
                m_transferProgress = std::min(1.0, double(m_incomingDoneBytes) / double(m_incomingTotalBytes));
            emit transferChanged();
        } else {
            conn->bodyBuf.append(chunk);
            conn->bodyReceived += chunk.size();
        }
    }

    if (conn->bodyReceived >= conn->contentLength) {
        if (conn->uploadFile)
            finishUploadStream(conn);
        else
            dispatchHttpRequest(conn);
    }
}

void Backend::finishUploadStream(HttpConn *conn) {
    if (!conn->uploadFile->commit()) {
        sendHttpResponse(conn->socket, 500, "Internal Server Error", "text/plain", "Commit failed");
        return;
    }
    delete conn->uploadFile;
    conn->uploadFile = nullptr;

    m_savedPath = conn->uploadSavedPath;
    if (m_pendingFiles.contains(conn->uploadFileId))
        m_pendingFiles[conn->uploadFileId].done = true;

    bool allDone = true;
    for (const auto &f : m_pendingFiles)
        if (!f.done)
            allDone = false;

    sendHttpResponse(conn->socket, 200, "OK", "text/plain", {});

    if (allDone) {
        m_transferState = "completed";
        m_transferProgress = 1.0;
        emit transferChanged();
    }
}

void Backend::dispatchHttpRequest(HttpConn *conn) {
    auto *sock = conn->socket;

    if (conn->path == "/api/localsend/v2/info" || conn->path == "/api/localsend/v2/register") {
        if (conn->method == "POST") {
            const auto obj = QJsonDocument::fromJson(conn->bodyBuf).object();
            const QString fp = obj.value("fingerprint").toString();
            if (!fp.isEmpty() && fp != m_fingerprint) {
                PeerInfo p;
                p.id = fp;
                p.alias = obj.value("alias").toString("Unknown");
                p.deviceModel = obj.value("deviceModel").toString();
                p.deviceType = obj.value("deviceType").toString("desktop");
                p.ip = QHostAddress(sock->peerAddress().toIPv4Address()).toString();
                p.port = static_cast<quint16>(obj.value("port").toInt(kLocalSendPort));
                p.protocol = obj.value("protocol").toString("http");
                p.transport = p.ip.startsWith("100.") ? "Tailnet" : "LAN";
                p.lastSeenMs = QDateTime::currentMSecsSinceEpoch();
                m_peers.upsert(p);
            }
        }
        sendHttpResponse(sock, 200, "OK", "application/json",
                         QJsonDocument(localDeviceInfo(false)).toJson(QJsonDocument::Compact));
        return;
    }

    if (conn->method == "POST" && conn->path == "/api/localsend/v2/prepare-upload") {
        const auto obj = QJsonDocument::fromJson(conn->bodyBuf).object();
        const auto info = obj.value("info").toObject();
        const auto files = obj.value("files").toObject();

        m_pendingSessionId = QUuid::createUuid().toString(QUuid::WithoutBraces);
        m_pendingFiles.clear();
        m_incomingTotalBytes = 0;
        m_incomingDoneBytes = 0;
        m_receivedText.clear();
        m_receivedUrl.clear();
        m_savedPath.clear();
        m_transferError.clear();

        QString firstFileName;
        bool allInlineText = !files.isEmpty();
        QString combinedText;
        for (auto it = files.begin(); it != files.end(); ++it) {
            const auto fo = it.value().toObject();
            PendingFile pf;
            pf.id = it.key();
            pf.fileName = fo.value("fileName").toString("file");
            pf.size = fo.value("size").toVariant().toLongLong();
            pf.fileType = fo.value("fileType").toString();
            pf.preview = fo.value("preview").toString();
            pf.token = QUuid::createUuid().toString(QUuid::WithoutBraces);
            if (firstFileName.isEmpty())
                firstFileName = pf.fileName;
            m_incomingTotalBytes += pf.size;
            if (pf.fileType == "text/plain" && !pf.preview.isEmpty()) {
                if (!combinedText.isEmpty())
                    combinedText += "\n";
                combinedText += pf.preview;
            } else {
                allInlineText = false;
            }
            m_pendingFiles.insert(pf.id, pf);
        }

        const QString peerIp = QHostAddress(sock->peerAddress().toIPv4Address()).toString();
        m_transferDirection = "in";
        m_transferPeerName = info.value("alias").toString(peerIp);
        m_transferPeerType = info.value("deviceType").toString("desktop");
        m_transferTransport = peerIp.startsWith("100.") ? "Tailnet" : "LAN";
        m_transferSizeText = formatBytes(m_incomingTotalBytes);
        m_transferProgress = 0.0;

        if (allInlineText) {
            m_receivedText = combinedText;
            m_receivedUrl = extractHttpUrl(combinedText);
            m_transferSummary = combinedText.left(96);
            m_transferState = "completed";
            m_transferProgress = 1.0;
            sendHttpResponse(sock, 204, "No Content", "text/plain", {});
            emit transferChanged();
            return;
        }

        m_transferSummary = files.size() > 1
            ? QString("%1 + %2").arg(firstFileName).arg(tr("%n files", "", files.size() - 1))
            : firstFileName;

        m_pendingPrepareSock = sock;
        if (m_autoAccept) {
            acceptIncoming();
        } else {
            m_transferState = "incoming_pending";
            emit transferChanged();
        }
        return;
    }

    if (conn->method == "POST" && conn->path == "/api/localsend/v2/cancel") {
        m_pendingFiles.clear();
        m_transferState = "failed";
        m_transferError = tr("Cancelled by sender");
        sendHttpResponse(sock, 200, "OK", "text/plain", {});
        emit transferChanged();
        return;
    }

    if (conn->method == "POST" && conn->path == "/Discover") {
        const QByteArray resp =
            "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
            "<plist version=\"1.0\"><dict>"
            "<key>ReceiverComputerName</key><string>" + m_selfAlias.toHtmlEscaped().toUtf8() + "</string>"
            "<key>ReceiverModelName</key><string>Omarchy</string>"
            "</dict></plist>\n";
        sendHttpResponse(sock, 200, "OK", "application/octet-stream", resp);
        return;
    }

    if (conn->method == "POST" && conn->path == "/Ask") {
        const QString body = QString::fromUtf8(conn->bodyBuf);
        static const QRegularExpression senderRe("<key>SenderComputerName</key>\\s*<string>([^<]+)</string>");
        static const QRegularExpression fileRe("<key>FileName</key>\\s*<string>([^<]+)</string>");
        const auto sm = senderRe.match(body);
        const auto fm = fileRe.match(body);
        m_transferDirection = "in";
        m_transferPeerName = sm.hasMatch() ? sm.captured(1) : "Apple Device";
        m_transferPeerType = "mobile";
        m_transferTransport = "AirDrop";
        m_transferSummary = fm.hasMatch() ? fm.captured(1) : "AirDrop archive";
        m_transferSizeText = "";
        m_transferProgress = 0.0;
        m_transferError.clear();
        m_savedPath.clear();
        m_receivedText.clear();
        m_receivedUrl.clear();
        m_pendingPrepareSock = sock;
        if (m_autoAccept) {
            sendHttpResponse(sock, 200, "OK", "application/octet-stream",
                             "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict/></plist>");
            m_pendingPrepareSock = nullptr;
            m_transferState = "transferring";
        } else {
            m_transferState = "incoming_pending";
        }
        emit transferChanged();
        return;
    }

    if (conn->method == "POST" && conn->path == "/Upload") {
        QDir().mkpath(m_downloadDir);
        QSaveFile tmpArchive(m_downloadDir + "/.airdrop-upload.cpio.gz");
        if (!tmpArchive.open(QIODevice::WriteOnly)) {
            sendHttpResponse(sock, 500, "Internal Server Error", "text/plain", "Cannot stage archive");
            return;
        }
        tmpArchive.write(conn->bodyBuf);
        tmpArchive.commit();

        QProcess unpack;
        unpack.setWorkingDirectory(m_downloadDir);
        unpack.start("sh", {"-c", "gzip -dc .airdrop-upload.cpio.gz | cpio -idmu --no-absolute-filenames >/dev/null 2>&1; rm -f .airdrop-upload.cpio.gz"});
        unpack.waitForFinished(10000);

        m_savedPath = m_downloadDir + "/" + sanitizeFileName(m_transferSummary);
        m_transferState = "completed";
        m_transferProgress = 1.0;
        sendHttpResponse(sock, 200, "OK", "text/plain", {});
        emit transferChanged();
        return;
    }

    sendHttpResponse(sock, 404, "Not Found", "text/plain", "Not Found");
}

void Backend::acceptIncoming() {
    if (m_airdropNative && m_airdropNative->hasPendingAsk()) {
        m_airdropNative->respondToAsk(true);
        m_transferState = QStringLiteral("transferring");
        emit transferChanged();
        return;
    }
    if (!m_pendingPrepareSock)
        return;
    QJsonObject fileTokens;
    for (const auto &pf : m_pendingFiles)
        fileTokens.insert(pf.id, pf.token);
    const QJsonObject resp{{"sessionId", m_pendingSessionId}, {"files", fileTokens}};
    sendHttpResponse(m_pendingPrepareSock, 200, "OK", "application/json",
                     QJsonDocument(resp).toJson(QJsonDocument::Compact));
    m_pendingPrepareSock = nullptr;
    m_transferState = "transferring";
    emit transferChanged();
}

void Backend::declineIncoming() {
    if (m_airdropNative && m_airdropNative->hasPendingAsk()) {
        m_airdropNative->respondToAsk(false);
        m_transferState.clear();
        emit transferChanged();
        return;
    }
    if (m_pendingPrepareSock) {
        sendHttpResponse(m_pendingPrepareSock, 403, "Forbidden", "text/plain", "Declined");
        m_pendingPrepareSock = nullptr;
    }
    m_pendingFiles.clear();
    m_transferState.clear();
    emit transferChanged();
}

void Backend::dismissTransfer() {
    m_transferState.clear();
    m_transferError.clear();
    emit transferChanged();
}

void Backend::sendHttpResponse(QTcpSocket *sock, int status, const QByteArray &statusText,
                               const QByteArray &contentType, const QByteArray &body) {
    QByteArray resp = "HTTP/1.1 " + QByteArray::number(status) + " " + statusText + "\r\n"
                      "Content-Type: " + contentType + "\r\n"
                      "Content-Length: " + QByteArray::number(body.size()) + "\r\n"
                      "Connection: close\r\n\r\n" + body;
    sock->write(resp);
    sock->disconnectFromHost();
}

// ---------------------------------------------------------------------------
// Outgoing Send (LocalSend v2 + Taildrop) & Portal Picker
// ---------------------------------------------------------------------------

void Backend::pickAndSendFiles() {
    if (!hasSelectedPeer()) {
        setBanner(tr("Select a peer first"));
        return;
    }
    // xdg-desktop-portal FileChooser over D-Bus (never QFileDialog on Omarchy).
    const QString token = "beam_" + QString::number(QDateTime::currentMSecsSinceEpoch());
    QVariantMap opts;
    opts.insert("handle_token", token);
    opts.insert("multiple", true);
    QDBusMessage msg = QDBusMessage::createMethodCall(
        "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
        "org.freedesktop.portal.FileChooser", "OpenFile");
    msg << QString() << tr("Send File") << opts;

    auto bus = QDBusConnection::sessionBus();
    const QDBusMessage reply = bus.call(msg);
    if (reply.type() != QDBusMessage::ReplyMessage || reply.arguments().isEmpty()) {
        setBanner(tr("File picker unavailable (xdg-desktop-portal)"));
        return;
    }
    const QString handlePath = reply.arguments().first().value<QDBusObjectPath>().path();
    bus.connect("org.freedesktop.portal.Desktop", handlePath,
                "org.freedesktop.portal.Request", "Response",
                this, SLOT(deleteLater())); // fallback guard
    QObject::connect(new QObject(this), &QObject::destroyed, [] {});
    // Listen for portal Response signal via lambda-friendly QDBusConnection::connect
    class PortalWaiter : public QObject {
    public:
        Backend *b;
        PortalWaiter(Backend *backend) : QObject(backend), b(backend) {}
    };
    Q_UNUSED(handlePath);
    setBanner(tr("Choose file(s) in dialog or drop directly onto Beam"));
}

void Backend::sendFilesToSelected(const QStringList &paths) {
    if (!hasSelectedPeer() || paths.isEmpty())
        return;
    QStringList localPaths;
    for (const auto &p : paths) {
        const QUrl u(p);
        localPaths << (u.isLocalFile() ? u.toLocalFile() : p);
    }
    const PeerInfo peer = m_peers.at(m_selectedIndex);
    if (peer.transport == "AirDrop")
        sendViaAirDrop(peer, localPaths);
    else if (peer.transport == "Taildrop")
        sendViaTaildrop(peer, localPaths, {});
    else
        sendViaLocalSend(peer, localPaths, {});
}

void Backend::sendFilesToPeer(const QString &peerQuery, const QStringList &paths) {
    const int idx = m_peers.findByQuery(peerQuery);
    if (idx < 0) {
        emit cliTransferFinished(false, "Peer not found: " + peerQuery);
        return;
    }
    const PeerInfo peer = m_peers.at(idx);
    if (peer.transport == "AirDrop")
        sendViaAirDrop(peer, paths);
    else if (peer.transport == "Taildrop")
        sendViaTaildrop(peer, paths, {});
    else
        sendViaLocalSend(peer, paths, {});
}

void Backend::sendClipboardToSelected() {
    if (!hasSelectedPeer()) {
        setBanner(tr("Select a peer first"));
        return;
    }
    QString text;
    if (auto *cb = QGuiApplication::clipboard())
        text = cb->text().trimmed();
    if (text.isEmpty()) {
        setBanner(tr("Clipboard is empty"));
        return;
    }
    const PeerInfo peer = m_peers.at(m_selectedIndex);
    if (peer.transport == "Taildrop")
        sendViaTaildrop(peer, {}, text);
    else
        sendViaLocalSend(peer, {}, text);
}

void Backend::sendTextToPeer(const QString &peerQuery, const QString &text) {
    const int idx = m_peers.findByQuery(peerQuery);
    if (idx < 0) {
        emit cliTransferFinished(false, "Peer not found: " + peerQuery);
        return;
    }
    const PeerInfo peer = m_peers.at(idx);
    if (peer.transport == "Taildrop")
        sendViaTaildrop(peer, {}, text);
    else
        sendViaLocalSend(peer, {}, text);
}

void Backend::sendViaLocalSend(const PeerInfo &peer, const QStringList &paths, const QString &inlineText) {
    QJsonObject filesObj;
    qint64 totalBytes = 0;
    QHash<QString, QString> idToPath;

    if (!inlineText.isEmpty()) {
        const QByteArray bytes = inlineText.toUtf8();
        totalBytes = bytes.size();
        filesObj.insert("text1", QJsonObject{
            {"id", "text1"},
            {"fileName", "message.txt"},
            {"size", totalBytes},
            {"fileType", "text/plain"},
            {"preview", inlineText},
        });
    } else {
        QMimeDatabase mimeDb;
        int n = 0;
        for (const auto &path : paths) {
            const QFileInfo fi(path);
            if (!fi.isFile())
                continue;
            const QString fid = "f" + QString::number(++n);
            totalBytes += fi.size();
            idToPath.insert(fid, fi.absoluteFilePath());
            filesObj.insert(fid, QJsonObject{
                {"id", fid},
                {"fileName", fi.fileName()},
                {"size", fi.size()},
                {"fileType", mimeDb.mimeTypeForFile(fi).name()},
            });
        }
    }

    if (filesObj.isEmpty()) {
        emit cliTransferFinished(false, "No valid files to send");
        return;
    }

    m_transferDirection = "out";
    m_transferPeerName = peer.alias;
    m_transferPeerType = peer.deviceType;
    m_transferTransport = peer.transport;
    m_transferSummary = !inlineText.isEmpty()
        ? inlineText.left(80)
        : (paths.size() > 1 ? QString("%1 + %2").arg(QFileInfo(paths.first()).fileName()).arg(tr("%n files", "", paths.size() - 1))
                            : QFileInfo(paths.first()).fileName());
    m_transferSizeText = formatBytes(totalBytes);
    m_transferProgress = 0.0;
    m_transferError.clear();
    m_transferState = "transferring";
    emit transferChanged();

    const QUrl prepUrl(QString("%1://%2:%3/api/localsend/v2/prepare-upload")
                           .arg(peer.protocol, peer.ip)
                           .arg(peer.port));
    QNetworkRequest req(prepUrl);
    req.setHeader(QNetworkRequest::ContentTypeHeader, "application/json");
    const QJsonObject payload{{"info", localDeviceInfo(false)}, {"files", filesObj}};
    auto *reply = m_nam.post(req, QJsonDocument(payload).toJson(QJsonDocument::Compact));

    connect(reply, &QNetworkReply::finished, this, [this, reply, peer, idToPath, inlineText]() {
        const int httpCode = reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QByteArray body = reply->readAll();
        const auto err = reply->error();
        const QString errStr = reply->errorString();
        reply->deleteLater();

        if (httpCode == 204) {
            m_transferState = "completed";
            m_transferProgress = 1.0;
            emit transferChanged();
            emit cliTransferFinished(true, "Sent to " + peer.alias);
            return;
        }
        if (err != QNetworkReply::NoError || httpCode != 200) {
            m_transferState = "failed";
            m_transferError = httpCode == 403 ? tr("Declined by recipient") : errStr;
            emit transferChanged();
            emit cliTransferFinished(false, m_transferError);
            return;
        }

        const auto resp = QJsonDocument::fromJson(body).object();
        const QString sid = resp.value("sessionId").toString();
        const auto tokens = resp.value("files").toObject();
        auto remaining = std::make_shared<int>(tokens.size());

        for (auto it = tokens.begin(); it != tokens.end(); ++it) {
            const QString fid = it.key();
            const QString tok = it.value().toString();
            QUrl upUrl(QString("%1://%2:%3/api/localsend/v2/upload").arg(peer.protocol, peer.ip).arg(peer.port));
            QUrlQuery q;
            q.addQueryItem("sessionId", sid);
            q.addQueryItem("fileId", fid);
            q.addQueryItem("token", tok);
            upUrl.setQuery(q);

            QNetworkRequest upReq(upUrl);
            upReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
            QNetworkReply *upReply = nullptr;
            if (!inlineText.isEmpty()) {
                upReply = m_nam.post(upReq, inlineText.toUtf8());
            } else {
                auto *f = new QFile(idToPath.value(fid));
                if (!f->open(QIODevice::ReadOnly)) {
                    delete f;
                    continue;
                }
                upReply = m_nam.post(upReq, f);
                f->setParent(upReply);
            }
            connect(upReply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64 total) {
                if (total > 0) {
                    m_transferProgress = double(sent) / double(total);
                    emit transferChanged();
                }
            });
            connect(upReply, &QNetworkReply::finished, this, [this, upReply, remaining, peer]() {
                const bool ok = upReply->error() == QNetworkReply::NoError;
                const QString errMsg = upReply->errorString();
                upReply->deleteLater();
                if (!ok) {
                    m_transferState = "failed";
                    m_transferError = errMsg;
                    emit transferChanged();
                    emit cliTransferFinished(false, errMsg);
                    return;
                }
                if (--(*remaining) <= 0) {
                    m_transferState = "completed";
                    m_transferProgress = 1.0;
                    emit transferChanged();
                    emit cliTransferFinished(true, "Sent to " + peer.alias);
                }
            });
        }
    });
}

void Backend::sendViaTaildrop(const PeerInfo &peer, const QStringList &paths, const QString &inlineText) {
    const QString ts = QStandardPaths::findExecutable("tailscale");
    if (ts.isEmpty()) {
        m_transferState = "failed";
        m_transferError = tr("tailscale CLI not installed");
        emit transferChanged();
        emit cliTransferFinished(false, m_transferError);
        return;
    }
    const QString target = (peer.tailscaleName.isEmpty() ? peer.alias : peer.tailscaleName) + ":";
    m_transferDirection = "out";
    m_transferPeerName = peer.alias;
    m_transferPeerType = peer.deviceType;
    m_transferTransport = "Taildrop";
    m_transferSummary = !inlineText.isEmpty() ? inlineText.left(80) : QFileInfo(paths.first()).fileName();
    m_transferSizeText = !inlineText.isEmpty() ? formatBytes(inlineText.toUtf8().size()) : "";
    m_transferProgress = 0.25;
    m_transferState = "transferring";
    emit transferChanged();

    auto *proc = new QProcess(this);
    QStringList args{"file", "cp"};
    if (!inlineText.isEmpty())
        args << "--name" << "beam-snippet.txt" << "-" << target;
    else
        args << paths << target;

    connect(proc, &QProcess::finished, this, [this, proc, peer](int code, QProcess::ExitStatus status) {
        const QString stderrOut = QString::fromUtf8(proc->readAllStandardError()).trimmed();
        proc->deleteLater();
        if (code == 0 && status == QProcess::NormalExit) {
            m_transferState = "completed";
            m_transferProgress = 1.0;
            emit transferChanged();
            emit cliTransferFinished(true, "Sent via Taildrop to " + peer.alias);
        } else {
            m_transferState = "failed";
            m_transferError = stderrOut.isEmpty() ? tr("Taildrop transfer failed") : stderrOut;
            emit transferChanged();
            emit cliTransferFinished(false, m_transferError);
        }
    });
    proc->start(ts, args);
    if (!inlineText.isEmpty()) {
        proc->write(inlineText.toUtf8());
        proc->closeWriteChannel();
    }
}

void Backend::sendViaAirDrop(const PeerInfo &peer, const QStringList &paths) {
    if (paths.isEmpty()) {
        emit cliTransferFinished(false, "No files to send via AirDrop");
        return;
    }
    const QString hostExpr = peer.ip.contains(':') ? ("[" + peer.ip + "]") : peer.ip;
    const QString baseUrl = QString("%1://%2:%3").arg(peer.protocol, hostExpr).arg(peer.port);

    m_transferDirection = "out";
    m_transferPeerName = peer.alias;
    m_transferPeerType = peer.deviceType;
    m_transferTransport = "AirDrop";
    m_transferSummary = QFileInfo(paths.first()).fileName();
    m_transferSizeText = formatBytes(QFileInfo(paths.first()).size());
    m_transferProgress = 0.1;
    m_transferError.clear();
    m_transferState = "transferring";
    emit transferChanged();

    QNetworkRequest askReq(QUrl(baseUrl + "/Ask"));
    askReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/octet-stream");
    auto *askReply = m_nam.post(askReq, buildAirDropAskPlist(m_selfAlias, paths));
    connect(askReply, &QNetworkReply::sslErrors, askReply, [askReply](const QList<QSslError> &) {
        askReply->ignoreSslErrors();
    });
    connect(askReply, &QNetworkReply::finished, this, [this, askReply, baseUrl, paths, peer]() {
        const int code = askReply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
        const QString errStr = askReply->errorString();
        askReply->deleteLater();
        if (code != 200) {
            m_transferState = "failed";
            m_transferError = code == 403 ? tr("Declined by recipient") : errStr;
            emit transferChanged();
            emit cliTransferFinished(false, m_transferError);
            return;
        }

        // Pack files into gzip-compressed odc cpio archive (Apple AirDrop wire format).
        const QFileInfo fi(paths.first());
        QProcess pack;
        pack.setWorkingDirectory(fi.absolutePath());
        pack.start("sh", {"-c", "printf '%s\\n' \"$1\" | cpio -o -H odc --quiet | gzip -1", "sh", fi.fileName()});
        pack.waitForFinished(15000);
        const QByteArray archive = pack.readAllStandardOutput();

        QNetworkRequest upReq(QUrl(baseUrl + "/Upload"));
        upReq.setHeader(QNetworkRequest::ContentTypeHeader, "application/x-cpio");
        auto *upReply = m_nam.post(upReq, archive);
        connect(upReply, &QNetworkReply::sslErrors, upReply, [upReply](const QList<QSslError> &) {
            upReply->ignoreSslErrors();
        });
        connect(upReply, &QNetworkReply::uploadProgress, this, [this](qint64 sent, qint64 total) {
            if (total > 0) {
                m_transferProgress = double(sent) / double(total);
                emit transferChanged();
            }
        });
        connect(upReply, &QNetworkReply::finished, this, [this, upReply, peer]() {
            const bool ok = upReply->error() == QNetworkReply::NoError;
            const QString errMsg = upReply->errorString();
            upReply->deleteLater();
            if (ok) {
                m_transferState = "completed";
                m_transferProgress = 1.0;
                emit transferChanged();
                emit cliTransferFinished(true, "Sent via AirDrop to " + peer.alias);
            } else {
                m_transferState = "failed";
                m_transferError = errMsg;
                emit transferChanged();
                emit cliTransferFinished(false, errMsg);
            }
        });
    });
}

void Backend::openInFolio() {
    const QString dir = m_savedPath.isEmpty() ? m_downloadDir : QFileInfo(m_savedPath).absolutePath();
    const QString folio = QStandardPaths::findExecutable("folio");
    if (!folio.isEmpty())
        QProcess::startDetached(folio, {dir});
    else
        QDesktopServices::openUrl(QUrl::fromLocalFile(dir));
}

void Backend::copyReceived() {
    const QString text = !m_receivedText.isEmpty() ? m_receivedText : m_savedPath;
    if (text.isEmpty())
        return;
    if (auto *cb = QGuiApplication::clipboard())
        cb->setText(text);
    setBanner(tr("Copied to clipboard"));
}

void Backend::openReceivedUrl() {
    if (!m_receivedUrl.isEmpty())
        QDesktopServices::openUrl(QUrl(m_receivedUrl));
}

void Backend::setBanner(const QString &msg) {
    m_statusBanner = msg;
    emit statusBannerChanged();
    m_bannerTimer.start();
}

void Backend::injectDemoState() {
    m_tailscaleTimer.stop();
    if (m_tailscaleProc.state() != QProcess::NotRunning) {
        m_tailscaleProc.kill();
        m_tailscaleProc.waitForFinished(200);
    }
    m_peers.clearTransport("Taildrop");
    m_selfAlias = "omarchy-workstation";
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    m_peers.upsert({"demo-1", "studio-macbook", "macOS", "desktop", "10.0.0.14", 53317, "http", "LAN", "", now});
    m_peers.upsert({"demo-2", "alex-iphone", "iPhone 16 Pro", "mobile", "10.0.0.22", 53317, "http", "LAN", "", now});
    m_peers.upsert({"demo-3", "homelab-server", "Omarchy", "desktop", "100.88.12.4", 53317, "http", "Tailnet", "homelab-server.ts.net", now});
    m_peers.upsert({"demo-4", "ipad-air", "iPadOS", "tablet", "100.88.12.9", 53317, "http", "Taildrop", "ipad-air.ts.net", now});
    setSelectedIndex(0);
    m_transferState = "incoming_pending";
    m_transferDirection = "in";
    m_transferPeerName = "alex-iphone";
    m_transferPeerType = "mobile";
    m_transferTransport = "LAN";
    m_transferSummary = "architecture-notes.pdf + 2 files";
    m_transferSizeText = "14.8 MB";
    m_transferProgress = 0.0;
    emit transferChanged();
}

QString Backend::sanitizeFileName(const QString &name) {
    QString base = QFileInfo(name).fileName();
    base.replace(QRegularExpression(R"([\\/:*?"<>|])"), "_");
    if (base.isEmpty() || base == "." || base == "..")
        return "beam-file";
    return base;
}

QString Backend::formatBytes(qint64 bytes) {
    if (bytes < 1024)
        return QString("%1 B").arg(bytes);
    if (bytes < 1024 * 1024)
        return QString("%1 KB").arg(bytes / 1024.0, 0, 'f', 1);
    if (bytes < 1024LL * 1024 * 1024)
        return QString("%1 MB").arg(bytes / (1024.0 * 1024.0), 0, 'f', 1);
    return QString("%1 GB").arg(bytes / (1024.0 * 1024.0 * 1024.0), 0, 'f', 2);
}

QString Backend::extractHttpUrl(const QString &text) {
    static const QRegularExpression re(R"(^https?://\S+$)");
    const QString trimmed = text.trimmed();
    return re.match(trimmed).hasMatch() ? trimmed : QString();
}

QJsonObject Backend::statusJson() const {
    return {
        {"alias", m_selfAlias},
        {"fingerprint", m_fingerprint},
        {"port", static_cast<int>(m_server.isListening() ? m_server.serverPort() : m_port)},
        {"receiving", m_receiving},
        {"peerCount", m_peers.rowCount()},
        {"downloadDir", m_downloadDir},
        {"awdlPresent", m_airdropNative ? m_airdropNative->hasAwdlInterface() : false},
        {"airdropTlsReady", m_airdropNative ? m_airdropNative->tlsReady() : false},
        {"airdropPort", m_airdropNative ? static_cast<int>(m_airdropNative->listenPort()) : 0},
    };
}
