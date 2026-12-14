#include "core/MetadataStore.h"
#include "ui/MainWindow.h"
#include "ui/TrayManager.h"

#include <QApplication>
#include <QIcon>
#include <QLocalServer>
#include <QLocalSocket>
#include <QMessageBox>

int main(int argc, char *argv[]) {
    QApplication app(argc, argv);
    app.setApplicationName(QStringLiteral("Worktree Manager"));
    app.setOrganizationName(QStringLiteral("LocalTools"));
    app.setWindowIcon(QIcon(QStringLiteral(":/icons/app_icon.png")));
    app.setQuitOnLastWindowClosed(false);

    // Single-instance guard via local socket
    const QString serverName = QStringLiteral("com.local.worktree-manager.ipc");
    {
        QLocalSocket probe;
        probe.connectToServer(serverName);
        if (probe.waitForConnected(250)) {
            probe.write("SHOW");
            probe.flush();
            probe.waitForBytesWritten(250);
            return 0;
        }
    }

    QLocalServer::removeServer(serverName);
    QLocalServer ipcServer;
    ipcServer.listen(serverName);

    wt::MetadataStore store;
    if (!store.init()) {
        QMessageBox::critical(
            nullptr,
            QStringLiteral("初始化失败"),
            QStringLiteral("无法打开本地元数据数据库: ") + store.dbPath()
        );
        return 1;
    }

    wt::MainWindow mainWindow(&store);
    wt::TrayManager trayManager;

    QObject::connect(&ipcServer, &QLocalServer::newConnection, &mainWindow, [&]() {
        while (QLocalSocket *client = ipcServer.nextPendingConnection()) {
            client->readAll();
            client->deleteLater();
        }
        mainWindow.bringToFront();
    });

    QObject::connect(&mainWindow, &wt::MainWindow::projectsUpdated, &trayManager, &wt::TrayManager::updateData);
    QObject::connect(&trayManager, &wt::TrayManager::showMainWindowRequested, &mainWindow, &wt::MainWindow::bringToFront);
    QObject::connect(&trayManager, &wt::TrayManager::createWorktreeRequested, &mainWindow, &wt::MainWindow::openCreateWorktreeDialog);
    QObject::connect(&trayManager, &wt::TrayManager::refreshRequested, &mainWindow, [&]() { mainWindow.refreshAsync(false); });
    QObject::connect(&trayManager, &wt::TrayManager::openWorktreeRequested, &mainWindow, &wt::MainWindow::handleOpenInIde);
    QObject::connect(&trayManager, &wt::TrayManager::quitRequested, &app, [&]() {
        mainWindow.prepareToQuit();
        app.quit();
    });

    mainWindow.show();
    return app.exec();
}
