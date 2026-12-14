#include "Ipc.h"

#include <QDeadlineTimer>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QTextStream>

int Ipc::sendCommand(const QString &name, bool reload, std::optional<int> line) {
        QString error;
        const auto path = socketPath(name, error);
        if (path.isEmpty()) {
                QTextStream(stderr) << error << '\n';
                return 2;
        }

        QLocalSocket socket;
        socket.setReadBufferSize(MaxMessage);
        socket.connectToServer(path);
        if (!socket.waitForConnected(2000)) {
                QTextStream(stderr)
                    << "无法连接实例 " << name << "：" << socket.errorString() << '\n';
                return 1;
        }
        QJsonObject request{ { "cmd", reload ? "reload" : "goto" } };
        if (line) {
                request.insert("line", *line);
        }
        socket.write(QJsonDocument(request).toJson(QJsonDocument::Compact) + '\n');
        QDeadlineTimer deadline(30000);
        while (!socket.canReadLine()) {
                if (deadline.hasExpired() || socket.bytesAvailable() >= MaxMessage ||
                    !socket.waitForReadyRead(deadline.remainingTime())) {
                        QTextStream(stderr) << "未收到完整响应：" << socket.errorString() << '\n';
                        return 1;
                }
        }
        const auto response = QJsonDocument::fromJson(socket.readLine());
        if (!response.object().value("ok").isBool()) {
                QTextStream(stderr) << "无效的响应\n";
                return 1;
        }
        QTextStream(stdout) << response.toJson(QJsonDocument::Compact) << '\n';
        return response.object().value("ok").toBool() ? 0 : 1;
}
