
#include <QApplication>
#include <QDir>
#include <QFile>
#include <QFont>
#include <QFontDatabase>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QLockFile>
#include <QMenu>
#include <QQmlApplicationEngine>
#include <QQmlContext>
#include <QQuickStyle>
#include <QQuickWindow>
#include <QStandardPaths>
#include <QSystemTrayIcon>
#include <QTimer>
#include <QUrl>

#include <cstdio>

#include "autostart.h"
#include "backend.h"

int main(int argc, char *argv[]) {
    // Before anything needs a screen.
    for (int i = 1; i < argc; ++i) {
        if (QByteArray(argv[i]) == "--version") {
            std::puts("kvikk 0.3.0");
            return 0;
        }
        if (QByteArray(argv[i]) == "--help" || QByteArray(argv[i]) == "-h") {
            std::puts("Usage: kvikk [--background | --quit | --version]");
            return 0;
        }
    }
    // QApplication instead of QGuiApplication, for the tray menu.
    QApplication app(argc, argv);
    app.setApplicationName("kvikk");
    app.setApplicationVersion("0.3.0");

    // Must match kvikk.desktop for the icon to show up. The built-in icon is for running from
    // build/.
    app.setDesktopFileName("kvikk");
    app.setWindowIcon(QIcon::fromTheme("kvikk", QIcon(":/kvikk.svg")));

    // Offscreen is for testing and never touches the real macros or hotkeys.
    const bool live = app.platformName() != "offscreen";

    const bool background = app.arguments().contains("--background");
    const bool quit = app.arguments().contains("--quit");

    // Only one copy may run. A second one tells the first to show its window or quit.
    const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
    QLockFile lock(runtime + "/kvikk.lock");
    lock.setStaleLockTime(0);
    bool first = !live || lock.tryLock(100);
    if (!first && !quit) {
        // The running copy's file was replaced by a newer version, so take over from it.
        qint64 pid = 0;
        QString host, name;
        if (lock.getLockInfo(&pid, &host, &name)
            && QFile::symLinkTarget("/proc/" + QString::number(pid) + "/exe").endsWith(" (deleted)")) {
            QLocalSocket old;
            old.connectToServer(runtime + "/kvikk.sock");
            if (old.waitForConnected(1000)) {
                old.write("quit\n");
                old.waitForBytesWritten(1000);
                first = lock.tryLock(5000);
            }
        }
    }
    if (!first) {
        QLocalSocket running;
        running.connectToServer(runtime + "/kvikk.sock");
        if (!running.waitForConnected(1000)) {
            qWarning("Kvikk is already running, but does not answer");
            return 1;
        }
        // GNOME only lets a window come to the front with the launcher's token.
        running.write(quit ? "quit\n" : background ? "nothing\n" : "show " + qgetenv("XDG_ACTIVATION_TOKEN") + "\n");
        running.waitForBytesWritten(1000);
        // It disconnects when it has read the message.
        if (running.state() == QLocalSocket::ConnectedState)
            running.waitForDisconnected(2000);
        return 0;
    }
    if (quit)
        return 0;
    // Keep running when the window closes.
    app.setQuitOnLastWindowClosed(!live);

    QQuickStyle::setStyle("Material");

    QFontDatabase::addApplicationFont(":/fonts/mono-bold.woff2");
    const int mono = QFontDatabase::addApplicationFont(":/fonts/mono-regular.woff2");
    QFont font(QFontDatabase::applicationFontFamilies(mono).value(0, "monospace"));
    font.setPixelSize(14);
    app.setFont(font);

    Backend backend(live ? Backend::defaultFile() : QDir::tempPath() + "/kvikk-none", live);

    Autostart autostart(live ? QString() : QDir::tempPath() + "/kvikk-none/kvikk.service");

    QQmlApplicationEngine engine;
    engine.rootContext()->setContextProperty("backend", &backend);
    engine.rootContext()->setContextProperty("autostart", &autostart);
    engine.rootContext()->setContextProperty("startHidden", background && live);
    engine.load(QUrl("qrc:/Main.qml"));
    if (engine.rootObjects().isEmpty())
        return 1;

    auto *window = qobject_cast<QQuickWindow *>(engine.rootObjects().constFirst());
    // Free graphics memory while hidden.
    window->setPersistentGraphics(false);
    window->setPersistentSceneGraph(false);
    auto show = [&] {
        // show() would also undo a maximized window.
        window->setVisible(true);
        window->requestActivate();
        // The desktop has to focus it if it's on another workspace, and the window must exist first.
        QTimer::singleShot(150, &backend, &Backend::focusWindow);
    };

    QLocalServer server;
    // The normal icon has too much detail for the bar.
    QSystemTrayIcon tray(QIcon(":/kvikk-small.svg"));
    QMenu menu;
    if (live) {
        // We have the lock, so an existing socket is left over from a crash.
        QLocalServer::removeServer(runtime + "/kvikk.sock");
        server.setSocketOptions(QLocalServer::UserAccessOption);
        server.listen(runtime + "/kvikk.sock");
        QObject::connect(&server, &QLocalServer::newConnection, &app, [&] {
            while (QLocalSocket *socket = server.nextPendingConnection()) {
                QObject::connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                auto answer = [&, socket] {
                    if (!socket->canReadLine())
                        return;
                    const QByteArray asked = socket->readLine().trimmed();
                    socket->disconnectFromServer();
                    if (asked == "show" || asked.startsWith("show ")) {
                        // Qt uses it for the next window that asks to come to the front.
                        if (asked.size() > 5)
                            qputenv("XDG_ACTIVATION_TOKEN", asked.mid(5));
                        show();
                    } else if (asked == "quit") {
                        QCoreApplication::quit();
                    }
                };
                QObject::connect(socket, &QLocalSocket::readyRead, &app, answer);
                answer();
            }
        });

        QAction *open = menu.addAction(QString(), &app, show);
        QAction *on = menu.addAction(QString());
        on->setCheckable(true);
        QObject::connect(on, &QAction::triggered, &backend, &Backend::setOn);
        QAction *stop = menu.addAction(QString(), &backend, &Backend::stopAll);
        menu.addSeparator();
        QAction *leave = menu.addAction(QString(), &app, &QCoreApplication::quit);
        auto name = [=, &backend, &tray] {
            open->setText(Backend::tr("Open Kvikk"));
            on->setText(Backend::tr("Macros are on"));
            on->setChecked(backend.on());
            stop->setText(Backend::tr("Stop everything"));
            stop->setEnabled(backend.playing());
            leave->setText(Backend::tr("Quit"));
            tray.setToolTip(backend.on() ? QString("Kvikk") : Backend::tr("Kvikk, macros are off"));
        };
        name();
        QObject::connect(&backend, &Backend::changed, &tray, name);
        QObject::connect(&tray, &QSystemTrayIcon::activated, &app, [&](QSystemTrayIcon::ActivationReason reason) {
            if (reason == QSystemTrayIcon::Trigger)
                show();
        });
        tray.setContextMenu(&menu);
        tray.show();
    }

    return app.exec();
}
