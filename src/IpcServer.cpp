#include "Ipc.h"
#include "MainWindow.h"

#include <QDir>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QRegularExpression>
#include <QStandardPaths>
#include <cerrno>
#include <sys/stat.h>
#include <sys/un.h>

namespace Ipc
{
QString socketPath(const QString &name, QString &error) {
        static const QRegularExpression valid(R"(\A[a-zA-Z0-9_-][a-zA-Z0-9_.-]{0,63}\z)");
        if (!valid.match(name).hasMatch()) {
                error = "无效的实例名称";
                return {};
        }
        const QString runtime = QStandardPaths::writableLocation(QStandardPaths::RuntimeLocation);
        const QString path = runtime + "/markread/" + name + ".sock";
        if (!QDir::isAbsolutePath(runtime) ||
            QFile::encodeName(path).size() >= qsizetype(sizeof(sockaddr_un::sun_path))) {
                error = "运行目录不可用或套接字路径过长";
                return {};
        }
        error.clear();
        return path;
}

static bool clearStaleSocket(const QString &path) {
        struct stat existing;
        if (::lstat(QFile::encodeName(path).constData(), &existing) != 0) {
                return errno == ENOENT;
        }
        if (!S_ISSOCK(existing.st_mode)) {
                return false;
        }

        // Do not replace a live listener, even one that doesn't use our lock.
        QLocalSocket probe;
        probe.connectToServer(path);
        if (probe.waitForConnected(100) || probe.error() != QLocalSocket::ConnectionRefusedError) {
                return false;
        }
        return QLocalServer::removeServer(path);
}

static void reply(QLocalSocket *socket, const QString &error = {}) {
        if (!socket || socket->state() != QLocalSocket::ConnectedState) {
                return;
        }
        QJsonObject result{ { "ok", error.isEmpty() } };
        if (!error.isEmpty()) {
                result.insert("error", error);
        }
        socket->write(QJsonDocument(result).toJson(QJsonDocument::Compact) + '\n');
}

Server::Server(MainWindow &reader)
    : window(reader) {
        connect(&server, &QLocalServer::newConnection, this, &Server::acceptConnections);
        connect(&window, &MainWindow::loadFinished, this, [this](bool success, bool reload) {
                if (!pendingReload) {
                        return;
                }
                if (!reload) {
                        reply(pendingReload, "superseded");
                } else if (!success) {
                        reply(pendingReload, "reload_failed");
                } else {
                        reply(pendingReload);
                }
                pendingReload.clear();
        });
}

bool Server::listen(const QString &name, QString &error) {
        const QString path = socketPath(name, error);
        if (path.isEmpty()) {
                return false;
        }
        const QString dir = QFileInfo(path).absolutePath();
        QDir().mkdir(dir, QFile::ReadOwner | QFile::WriteOwner | QFile::ExeOwner);
        const QFileInfo info(dir);
        if (info.isSymLink() || !info.isDir()) {
                error = "无法创建运行目录：" + dir;
                return false;
        }

        // Serialize stale-socket cleanup and keep the name until the server closes.
        lock = std::make_unique<QLockFile>(path + ".lock");
        lock->setStaleLockTime(0);
        if (!lock->tryLock(0)) {
                error = "实例已存在或无法锁定：" + name;
                return false;
        }
        if (!clearStaleSocket(path)) {
                error = "套接字路径已被占用：" + path;
                return false;
        }
        server.setSocketOptions(QLocalServer::UserAccessOption);
        if (server.listen(path)) {
                return true;
        }
        error = server.errorString();
        return false;
}

void Server::acceptConnections() {
        while (auto *socket = server.nextPendingConnection()) {
                socket->setReadBufferSize(MaxMessage);
                connect(socket, &QLocalSocket::disconnected, socket, &QObject::deleteLater);
                connect(socket, &QLocalSocket::readyRead, this,
                        [this, socket] { process(socket); });
                // Leave pipelined messages in the bounded socket buffer until the
                // initial open/reload has committed and the previous reply was sent.
                connect(
                    &window, &MainWindow::loadFinished, socket, [this, socket] { process(socket); },
                    Qt::QueuedConnection);
                process(socket);
        }
}

void Server::process(QLocalSocket *socket) {
        while (!window.isLoading() && socket->state() == QLocalSocket::ConnectedState) {
                if (socket->bytesToWrite() > 16 * MaxMessage) {
                        socket->abort();
                        return;
                }
                if (!socket->canReadLine()) {
                        if (socket->bytesAvailable() >= MaxMessage) {
                                reply(socket, "request_too_large");
                                socket->disconnectFromServer();
                        }
                        return;
                }
                const auto json = QJsonDocument::fromJson(socket->readLine());
                if (!json.isObject()) {
                        reply(socket, "invalid_json");
                        continue;
                }
                const auto request = json.object();
                const auto cmd = request.value("cmd").toString();
                if (cmd != "goto" && cmd != "reload") {
                        reply(socket, "unknown_command");
                        continue;
                }
                std::optional<int> line;
                if (cmd == "goto" || request.contains("line")) {
                        line = request.value("line").toInt();
                        if (*line < 1) {
                                reply(socket, "invalid_line");
                                continue;
                        }
                }
                if (cmd == "goto") {
                        if (window.goToLine(*line)) {
                                reply(socket);
                        } else {
                                reply(socket, "no_document");
                        }
                } else if (window.reloadFile(line)) {
                        pendingReload = socket;
                        return;
                } else {
                        reply(socket, "no_document");
                }
        }
}
} // namespace Ipc
