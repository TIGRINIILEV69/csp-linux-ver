#include "instance.h"

#include <QLocalSocket>
#include <QThread>
#include <QTimer>

namespace bridge {

bool Instance::forward(const QString &action, const QString &version)
{
    const QString folder = paths().config;
    makeFolder(folder, true);
    const QString socket = folder + "/launcher.sock";
    // Only the owner of the lock may remove a stale socket after a crash.
    // A second launch may race the first between taking the lock and listen().
    for (int attempt = 0; attempt < 40; ++attempt) {
        lock = FileLock::tryLock(folder + "/launcher.lock", FileLock::Exclusive);
        if (lock)
            break;
        QLocalSocket client;
        client.connectToServer(socket);
        if (client.waitForConnected(100)) {
            client.write((action + ' ' + version + '\n').toUtf8());
            if (!client.bytesToWrite() || client.waitForBytesWritten(1000))
                return true;
        }
        QThread::msleep(25);
    }
    if (!lock)
        throw Error("The running CSP Bridge window could not be reached.");
    QLocalServer::removeServer(socket);
    server.setSocketOptions(QLocalServer::UserAccessOption);
    if (!server.listen(socket))
        throw Error("Cannot start the launcher. " + server.errorString());
    connect(&server, &QLocalServer::newConnection, this, [this] {
        while (auto *client = server.nextPendingConnection()) {
            client->setReadBufferSize(64);
            QTimer::singleShot(2000, client, &QObject::deleteLater);
            const auto read = [this, client] {
                if (!client->canReadLine())
                    return;
                const auto request = client->readLine().trimmed().split(' ');
                client->deleteLater();
                if (request.size() == 2 && (request.first() == "assets" || request.first() == "home"))
                    emit activate(request.first() == "assets", QString::fromUtf8(request.last()));
            };
            connect(client, &QLocalSocket::readyRead, client, read);
            read();
        }
    });
    return false;
}

} // namespace bridge
