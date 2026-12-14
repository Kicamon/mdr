#include "DesignSystem.h"
#include "Ipc.h"
#include "MainWindow.h"

#include <QApplication>
#include <QCommandLineParser>
#include <QTextStream>
#include <QTimer>

static int usageError(const QString &message) {
        QTextStream(stderr) << message << "。使用 --help 查看用法。\n";
        return 2;
}

int main(int argc, char **argv) {
        // Remote invocations must work without DISPLAY or a GUI platform plugin.
        bool headless = false;
        for (int i = 1; i < argc; ++i) {
                const QByteArray arg(argv[i]);
                if (arg == "--") {
                        break;
                }
                if (arg == "--remote" || arg.startsWith("--remote=") || arg == "--reload" ||
                    arg == "--help" || arg == "--help-all" || arg == "-h") {
                        headless = true;
                        break;
                }
        }
        std::unique_ptr<QCoreApplication> app;
        if (headless) {
                app = std::make_unique<QCoreApplication>(argc, argv);
        } else {
                if (qEnvironmentVariableIsEmpty("QT_QPA_PLATFORM")) {
                        qputenv("QT_QPA_PLATFORM", "xcb");
                }
                app = std::make_unique<QApplication>(argc, argv);
        }
        app->setApplicationName("markread");
        QCommandLineParser parser;
        parser.setApplicationDescription("本地 Markdown 阅读器。使用 --remote 控制已开启 --listen "
                                         "的实例。");
        parser.addHelpOption();
        parser.addPositionalArgument("file", "本地 Markdown 文件", "[file]");
        parser.addOption({ "line", "定位到源文件行号，从 1 开始", "number" });
        parser.addOption({ "offline", "仅加载本地图片，不请求网络资源" });
        parser.addOption({ "listen", "为当前窗口启用本地控制接口", "name" });
        parser.addOption({ "remote", "向已运行的实例发送命令", "name" });
        parser.addOption({ "reload", "重新读取当前文件，可与 --line 同用" });
        parser.process(*app);

        const auto files = parser.positionalArguments();
        std::optional<int> line;
        if (parser.isSet("line")) {
                line = parser.value("line").toInt();
                if (*line < 1) {
                        return usageError("行号必须为正整数");
                }
        }
        if (parser.isSet("remote")) {
                if (!files.isEmpty() || parser.isSet("listen") || parser.isSet("offline") ||
                    (!line && !parser.isSet("reload"))) {
                        return usageError("--remote 只能与 --line 或 --reload 配合使用");
                }
                return Ipc::sendCommand(parser.value("remote"), parser.isSet("reload"), line);
        }
        if (headless || parser.isSet("reload")) {
                return usageError("--reload 需要指定 --remote");
        }
        if (files.size() > 1 || (line && files.isEmpty())) {
                return usageError("请指定一个 Markdown 文件");
        }

        Design::apply(*qApp);
        MainWindow window(nullptr, parser.isSet("offline"));
        std::optional<Ipc::Server> server;
        if (parser.isSet("listen")) {
                QString error;
                if (!server.emplace(window).listen(parser.value("listen"), error)) {
                        QTextStream(stderr) << error << '\n';
                        return 1;
                }
        }
        window.show();
        if (!files.isEmpty()) {
                window.openFile(files.first(), {}, line);
        } else {
                QTimer::singleShot(0, &window, &MainWindow::chooseFile);
        }
        return app->exec();
}
