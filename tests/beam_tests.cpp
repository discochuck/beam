#include <QDir>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>

#include "airdrop_native.h"
#include "backend.h"
#include "theme.h"
#include "translator.h"

class BeamTests : public QObject {
    Q_OBJECT

private slots:
    void sanitizeAndFormatHelpers() {
        QCOMPARE(Backend::sanitizeFileName("../../etc/passwd"), QString("passwd"));
        QCOMPARE(Backend::sanitizeFileName("a:b*c?d.txt"), QString("a_b_c_d.txt"));
        QCOMPARE(Backend::formatBytes(512), QString("512 B"));
        QCOMPARE(Backend::formatBytes(2048), QString("2.0 KB"));
        QCOMPARE(Backend::extractHttpUrl("https://omarchy.org/docs"), QString("https://omarchy.org/docs"));
        QCOMPARE(Backend::extractHttpUrl("just some text"), QString());
    }

    void themeReadsAccentAndFallsBack() {
        QTemporaryDir dir;
        Theme fallback(dir.path());
        QCOMPARE(fallback.accent(), QString("#FFD60A"));
        QCOMPARE(fallback.accentForeground(), QString("black"));

        QDir(dir.path()).mkpath("theme");
        write(dir.path() + "/theme/colors.toml", "accent = \"#112233\"\n");
        Theme themed(dir.path());
        QCOMPARE(themed.accent(), QString("#112233"));
        QCOMPARE(themed.accentForeground(), QString("white"));
    }

    void translatorFollowsLanguageAndPlurals() {
        QTemporaryDir dir;
        write(dir.path() + "/language", "da\n");
        write(dir.path() + "/en.json", R"({"%n peers": {"one": "%n peer", "other": "%n peers"}})");
        write(dir.path() + "/da.json", R"({"Send File": "Send fil", "%n peers": {"one": "%n enhed", "other": "%n enheder"}})");

        Translator tr(dir.path() + "/language", dir.path());
        QCOMPARE(tr.language(), QString("da"));
        QCOMPARE(tr.translate("Main", "Send File"), QString("Send fil"));
        QCOMPARE(tr.translate("Main", "%n peers", nullptr, 1), QString("%n enhed"));
        QCOMPARE(tr.translate("Main", "%n peers", nullptr, 4), QString("%n enheder"));
    }

    void endToEndLocalSendFileTransfer() {
        QTemporaryDir recvDir;
        QTemporaryDir sendDir;

        // Receiver on ephemeral port 53391 with auto-accept
        Backend receiver(53391, recvDir.path(), true);
        // Sender with no listener port
        Backend sender(0, sendDir.path(), false);

        PeerInfo p;
        p.id = "loopback-recv";
        p.alias = "loopback-receiver";
        p.ip = "127.0.0.1";
        p.port = 53391;
        p.protocol = "http";
        p.transport = "LAN";
        sender.peers()->upsert(p);

        const QString srcPath = sendDir.filePath("hello.txt");
        const QByteArray payload = "Hello from Beam end-to-end LocalSend v2 transfer!\n";
        write(srcPath, payload);

        QSignalSpy spy(&sender, &Backend::cliTransferFinished);
        sender.sendFilesToPeer("loopback-receiver", {srcPath});
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toBool(), true);
        QTRY_COMPARE(receiver.transferState(), QString("completed"));

        QFile received(receiver.savedPath());
        QVERIFY(received.open(QIODevice::ReadOnly));
        QCOMPARE(received.readAll(), payload);
    }

    void endToEndLocalSendUrlHandoff() {
        QTemporaryDir recvDir;
        Backend receiver(53392, recvDir.path(), true);
        Backend sender(0);

        PeerInfo p;
        p.id = "loopback-url";
        p.alias = "url-receiver";
        p.ip = "127.0.0.1";
        p.port = 53392;
        p.protocol = "http";
        p.transport = "LAN";
        sender.peers()->upsert(p);

        QSignalSpy spy(&sender, &Backend::cliTransferFinished);
        sender.sendTextToPeer("url-receiver", "https://omarchy.org");
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toBool(), true);
        QTRY_COMPARE(receiver.receivedUrl(), QString("https://omarchy.org"));
        QCOMPARE(receiver.receivedText(), QString("https://omarchy.org"));
    }

    void airDropAvahiParserAndAskPlist() {
        PeerInfo p;
        const QString line = "=;awdl0;IPv6;a1b2c3d4e5f6;_airdrop._tcp;local;Alex-iPhone.local;fe80::1234:5678;8770;\"flags=1019\"";
        QVERIFY(Backend::parseAvahiAirDropLine(line, &p));
        QCOMPARE(p.alias, QString("Alex-iPhone"));
        QCOMPARE(p.transport, QString("AirDrop"));
        QCOMPARE(p.deviceType, QString("mobile"));
        QCOMPARE(p.ip, QString("fe80::1234:5678%awdl0"));
        QCOMPARE(p.port, quint16(8770));

        const QByteArray plist = Backend::buildAirDropAskPlist("omarchy-workstation", {"/tmp/photo.jpg"});
        QVERIFY(plist.contains("<key>SenderComputerName</key><string>omarchy-workstation</string>"));
        QVERIFY(plist.contains("<key>FileName</key><string>photo.jpg</string>"));
        QVERIFY(plist.contains("<key>FileBomPath</key><string>./photo.jpg</string>"));
    }

    void endToEndAirDropLoopbackTransfer() {
        QTemporaryDir recvDir;
        QTemporaryDir sendDir;

        Backend receiver(53393, recvDir.path(), true);
        Backend sender(0, sendDir.path(), false);

        PeerInfo p;
        p.id = "airdrop:loopback";
        p.alias = "Test-iPhone";
        p.ip = "127.0.0.1";
        p.port = 53393;
        p.protocol = "http";
        p.transport = "AirDrop";
        sender.peers()->upsert(p);

        const QString srcPath = sendDir.filePath("airdrop-test.txt");
        const QByteArray payload = "AirDrop cpio+gzip loopback payload verified!\n";
        write(srcPath, payload);

        QSignalSpy spy(&sender, &Backend::cliTransferFinished);
        sender.sendFilesToPeer("Test-iPhone", {srcPath});
        QVERIFY(spy.wait(5000));
        QCOMPARE(spy.first().at(0).toBool(), true);
        QTRY_COMPARE(receiver.transferState(), QString("completed"));

        QFile extracted(recvDir.filePath("airdrop-test.txt"));
        QVERIFY(extracted.open(QIODevice::ReadOnly));
        QCOMPARE(extracted.readAll(), payload);
    }

    void testAirDropBleContinuityPayload() {
        const QByteArray p = AirDropBleAdaptor::buildContinuityPayload();
        QCOMPARE(p.size(), 20);
        QCOMPARE(static_cast<quint8>(p[0]), quint8(0x05));
        QCOMPARE(static_cast<quint8>(p[1]), quint8(0x12));
        QCOMPARE(static_cast<quint8>(p[10]), quint8(0x01));
    }

    void testAirDropAskParsing() {
        const QByteArray plist = Backend::buildAirDropAskPlist("Chuck's iPhone", {"/tmp/photo.jpg"});
        const auto info = AirDropNativeService::parseAskBody(plist);
        QCOMPARE(info.senderName, QString("Chuck's iPhone"));
        QCOMPARE(info.fileCount, 1);
        QCOMPARE(info.fileSummary, QString("photo.jpg"));
    }

    void testAirDropNativeTlsDiscoverAndAsk() {
        QTemporaryDir recvDir;
        AirDropNativeService svc("Omarchy-Test", recvDir.path(), false, 0);
        QVERIFY(svc.tlsReady());
        svc.setEnabled(true);
        QVERIFY(svc.listenPort() > 0);

        // 1. TLS /Discover
        QSslSocket c1;
        c1.setPeerVerifyMode(QSslSocket::VerifyNone);
        QSignalSpy enc1(&c1, &QSslSocket::encrypted);
        c1.connectToHostEncrypted("127.0.0.1", svc.listenPort());
        QVERIFY(enc1.wait(3000));
        QSignalSpy rx1(&c1, &QIODevice::readyRead);
        c1.write("POST /Discover HTTP/1.1\r\nHost: localhost\r\nContent-Length: 0\r\n\r\n");
        c1.flush();
        QVERIFY(rx1.wait(3000));
        const QByteArray r1 = c1.readAll();
        QVERIFY(r1.contains("200 OK"));
        QVERIFY(r1.contains("Omarchy-Test"));

        // 2. TLS /Ask with interactive Accept
        QSignalSpy askSpy(&svc, &AirDropNativeService::incomingAsk);
        QSslSocket c2;
        c2.setPeerVerifyMode(QSslSocket::VerifyNone);
        QSignalSpy enc2(&c2, &QSslSocket::encrypted);
        c2.connectToHostEncrypted("127.0.0.1", svc.listenPort());
        QVERIFY(enc2.wait(3000));
        const QByteArray askBody = Backend::buildAirDropAskPlist("iPhone-15", {"/tmp/clip.mp4"});
        const QByteArray req2 = "POST /Ask HTTP/1.1\r\nHost: localhost\r\nContent-Length: " +
                                QByteArray::number(askBody.size()) + "\r\n\r\n" + askBody;
        c2.write(req2);
        c2.flush();
        QVERIFY(askSpy.wait(3000));
        QCOMPARE(askSpy.first().at(0).toString(), QString("iPhone-15"));
        QCOMPARE(askSpy.first().at(1).toString(), QString("clip.mp4"));
        QVERIFY(svc.hasPendingAsk());

        QSignalSpy rx2(&c2, &QIODevice::readyRead);
        svc.respondToAsk(true);
        QVERIFY(rx2.wait(3000));
        const QByteArray r2 = c2.readAll();
        QVERIFY(r2.contains("200 OK"));
        svc.setEnabled(false);
    }

private:
    static void write(const QString &path, const QByteArray &contents) {
        QFile file(path);
        QVERIFY(file.open(QIODevice::WriteOnly));
        file.write(contents);
    }
};

QTEST_MAIN(BeamTests)
#include "beam_tests.moc"
