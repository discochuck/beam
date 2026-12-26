// Beam — native AirDrop and Tailnet continuity for Omarchy.

#include <QCoreApplication>
#include <QDir>
#include <QFile>
#include <QGuiApplication>
#include <QIcon>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QTimer>
#include <QUrl>
#include <cstdio>

#include "backend.h"
#include "theme.h"
#include "translator.h"

namespace {
bool isCliSubcommand(const QString &arg) {
    return arg == "peers" || arg == "send" || arg == "listen" || arg == "status" ||
           arg == "skill" || arg == "--help" || arg == "-h" || arg == "--version";
}

int installSkill() {
    const QString dir = QDir::homePath() + "/.gemini/config/skills/beam";
    QDir().mkpath(dir);
    QFile f(dir + "/SKILL.md");
    if (!f.open(QIODevice::WriteOnly | QIODevice::Truncate)) {
        std::fprintf(stderr, "Failed to write %s/SKILL.md\n", qPrintable(dir));
        return 1;
    }
    f.write(
        "---\n"
        "name: beam\n"
        "description: Send files, clipboard text, or URLs to LAN LocalSend or Tailscale peers using Beam.\n"
        "---\n\n"
        "# Beam CLI\n\n"
        "- Discover peers: `beam peers --json`\n"
        "- Send file(s): `beam send <path> --to <peer> --json`\n"
        "- Send text/URL: `beam send \"https://example.com\" --text --to <peer> --json`\n"
        "- Check status: `beam status --json`\n"
        "- Listen headless: `beam listen --auto-accept`\n");
    f.close();
    std::printf("Installed Beam skill to %s/SKILL.md\n", qPrintable(dir));
    return 0;
}

int runCli(int argc, char *argv[]) {
    qputenv("QT_QPA_PLATFORM", "offscreen");
    QCoreApplication app(argc, argv);
    app.setApplicationName("beam");
    app.setApplicationVersion("0.1.0");

    const QStringList args = app.arguments();
    const QString cmd = args.value(1);

    if (cmd == "--version") {
        std::printf("beam 0.1.0\n");
        return 0;
    }
    if (cmd == "--help" || cmd == "-h") {
        std::printf(
            "Usage: beam [open|peers|send|listen|status|skill] [options]\n"
            "  beam [file...]                      Open GUI (optionally staging files)\n"
            "  beam peers [--json]                 Discover LAN LocalSend & Tailscale peers\n"
            "  beam send <file|text> --to <peer>   Send file or --text snippet to a peer\n"
            "  beam listen [--auto-accept]         Run headless receiver on port 53317\n"
            "  beam status [--json]                Print local node identity & status\n"
            "  beam skill install                  Install the Beam agent skill\n");
        return 0;
    }
    if (cmd == "skill" && args.value(2) == "install")
        return installSkill();

    const bool json = args.contains("--json");

    if (cmd == "status") {
        Backend backend(0);
        const QJsonObject st = backend.statusJson();
        if (json)
            std::printf("%s\n", QJsonDocument(st).toJson(QJsonDocument::Compact).constData());
        else
            std::printf("alias: %s\nfingerprint: %s\ndownloadDir: %s\n",
                        qPrintable(st.value("alias").toString()),
                        qPrintable(st.value("fingerprint").toString()),
                        qPrintable(st.value("downloadDir").toString()));
        return 0;
    }

    if (cmd == "peers") {
        Backend backend(0);
        QTimer::singleShot(1800, &app, [&]() {
            QJsonArray arr;
            for (const auto &p : backend.peers()->all()) {
                arr.append(QJsonObject{
                    {"id", p.id},
                    {"alias", p.alias},
                    {"deviceModel", p.deviceModel},
                    {"deviceType", p.deviceType},
                    {"ip", p.ip},
                    {"port", static_cast<int>(p.port)},
                    {"protocol", p.protocol},
                    {"transport", p.transport},
                    {"tailscaleName", p.tailscaleName},
                });
            }
            if (json) {
                std::printf("%s\n", QJsonDocument(arr).toJson(QJsonDocument::Compact).constData());
            } else {
                for (const auto &p : backend.peers()->all())
                    std::printf("%-22s %-9s %-15s %s\n", qPrintable(p.alias), qPrintable(p.transport),
                                qPrintable(p.ip), qPrintable(p.deviceModel));
            }
            app.quit();
        });
        return app.exec();
    }

    if (cmd == "listen") {
        const bool autoAccept = args.contains("--auto-accept");
        Backend backend(53317, {}, autoAccept);
        std::printf("Beam listening as %s on port 53317 (auto-accept: %s)\n",
                    qPrintable(backend.selfAlias()), autoAccept ? "on" : "off");
        std::fflush(stdout);
        return app.exec();
    }

    if (cmd == "send") {
        QString peerQuery;
        QStringList items;
        bool asText = false;
        for (int i = 2; i < args.size(); ++i) {
            if (args[i] == "--to" && i + 1 < args.size())
                peerQuery = args[++i];
            else if (args[i] == "--text")
                asText = true;
            else if (args[i] == "--json")
                continue;
            else
                items << args[i];
        }
        if (peerQuery.isEmpty() || items.isEmpty()) {
            std::fprintf(stderr, "Usage: beam send <file|text> --to <peer> [--text] [--json]\n");
            return 1;
        }
        Backend backend(0);
        int exitCode = 1;
        QObject::connect(&backend, &Backend::cliTransferFinished, &app, [&](bool ok, const QString &msg) {
            exitCode = ok ? 0 : 1;
            if (json) {
                const QJsonObject out{{"ok", ok}, {"message", msg}};
                std::printf("%s\n", QJsonDocument(out).toJson(QJsonDocument::Compact).constData());
            } else {
                std::fprintf(ok ? stdout : stderr, "%s\n", qPrintable(msg));
            }
            app.quit();
        });
        QTimer::singleShot(1800, &app, [&]() {
            if (asText)
                backend.sendTextToPeer(peerQuery, items.join(' '));
            else
                backend.sendFilesToPeer(peerQuery, items);
        });
        app.exec();
        return exitCode;
    }

    std::fprintf(stderr, "Unknown command: %s\n", qPrintable(cmd));
    return 1;
}
} // namespace

int main(int argc, char *argv[]) {
    if (argc > 1 && isCliSubcommand(QString::fromLocal8Bit(argv[1])))
        return runCli(argc, argv);

    QGuiApplication app(argc, argv);
    app.setApplicationName("beam");
    app.setApplicationVersion("0.1.0");
    app.setDesktopFileName("beam");
    app.setWindowIcon(QIcon::fromTheme("beam"));

    QQuickStyle::setStyle("Material");

    Translator translator;
    app.installTranslator(&translator);

    const QStringList args = app.arguments();
    const bool demoMode = args.contains("--demo");
    QString screenshotPath;
    for (int i = 1; i < args.size(); ++i)
        if (args[i] == "--screenshot" && i + 1 < args.size())
            screenshotPath = args[++i];

    Theme theme(demoMode ? "/nonexistent-demo-theme" : QString{});
    Backend backend(demoMode ? 0 : 53317);
    if (demoMode)
        backend.injectDemoState();

    QQmlApplicationEngine engine;
    QObject::connect(&translator, &Translator::changed, &engine, &QQmlEngine::retranslate);
    engine.rootContext()->setContextProperty("translator", &translator);
    engine.rootContext()->setContextProperty("theme", &theme);
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    if (!screenshotPath.isEmpty()) {
        if (auto *win = qobject_cast<QQuickWindow *>(engine.rootObjects().first())) {
            QTimer::singleShot(350, &app, [win, screenshotPath, &app]() {
                win->grabWindow().save(screenshotPath);
                app.quit();
            });
        }
    }

    return app.exec();
}
