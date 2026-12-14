#pragma once

#include <QLocalServer>
#include <QLockFile>
#include <QPointer>
#include <memory>
#include <optional>

class MainWindow;

namespace Ipc
{
constexpr int MaxMessage = 4096;
QString socketPath(const QString &name, QString &error);
int sendCommand(const QString &name, bool reload, std::optional<int> line);

class Server : public QObject {
    public:
        explicit Server(MainWindow &window);
        bool listen(const QString &name, QString &error);

    private:
        void acceptConnections();
        void process(QLocalSocket *socket);

        MainWindow &window;
        std::unique_ptr<QLockFile> lock;
        QLocalServer server;
        QPointer<QLocalSocket> pendingReload;
};
} // namespace Ipc
