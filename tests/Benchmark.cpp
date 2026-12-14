#include "DesignSystem.h"
#include "MainWindow.h"
#include "MarkdownView.h"

#include <QApplication>
#include <QElapsedTimer>
#include <QFile>
#include <QFileInfo>
#include <QScrollBar>
#include <QTemporaryDir>
#include <QTextStream>
#include <algorithm>
#include <sys/resource.h>

// Exercise the same asynchronous open, scroll bar and native paint path as
// the application. With no argument the fixture is created outside the repo.
int main(int argc, char **argv) {
        QElapsedTimer timer;
        timer.start();
        QApplication app(argc, argv);
        Design::apply(app);
        MainWindow window;
        auto *view = window.findChild<MarkdownView *>();
        window.show();
        app.processEvents();
        const auto init = timer.elapsed();

        QTemporaryDir tmp;
        QString path = app.arguments().value(1);
        if (path.isEmpty()) {
                path = tmp.filePath("10MiB.md");
                QFile file(path);
                if (!tmp.isValid() || !file.open(QIODevice::WriteOnly)) {
                        return 1;
                }
                const QByteArray part = "## 阅读器测试\n\n"
                                        "Local Markdown with **strong**, *emphasis*, "
                                        "[links](#title) and 中文排版。\n\n"
                                        "> 引用，换行和本地渲染：$x_n=\\frac{1}{n}$。\n\n"
                                        "1. First list item\n2. 一个包含 `code` 的列表项\n\n"
                                        "| Key | Value |\n| --- | ---: |\n| alpha | 123 |\n\n"
                                        "```c\nint square(int x) { return x * x; }\n```\n\n";
                const auto batch = part.repeated(128);
                while (file.pos() < 10 * 1024 * 1024) {
                        if (file.write(batch) != batch.size()) {
                                return 1;
                        }
                }
        }
        QFileInfo file(path);
        if (!file.isFile() || !file.isReadable() || !LinkHandler::isMarkdown(path)) {
                return 1;
        }
        QEventLoop loaded;
        QObject::connect(view, &MarkdownView::positionChanged, &loaded, [&] {
                if (!view->document().path.isEmpty()) {
                        loaded.quit();
                }
        });
        QTimer::singleShot(60000, &loaded, &QEventLoop::quit);
        timer.restart();
        window.openFile(path);
        loaded.exec();
        const auto firstPaint = timer.elapsed();
        if (view->document().path.isEmpty()) {
                return 2;
        }
        auto *bar = view->verticalScrollBar();
        auto scroll = [&](bool jump) {
                QVector<qint64> frames;
                int step = 135;
                for (int i = 1; i <= 120; ++i) {
                        timer.restart();
                        if (bar->value() + step > bar->maximum() || bar->value() + step < 0) {
                                step = -step;
                        }
                        const int top = jump ? int(qint64(i) * bar->maximum() / 120) :
                                               bar->value() + step;
                        bar->setValue(top);
                        app.processEvents();
                        frames.append(timer.nsecsElapsed());
                }
                std::sort(frames.begin(), frames.end());
                return frames[113] / 1e6;
        };
        const double normal = scroll(false), jumps = scroll(true);
        rusage usage{};
        getrusage(RUSAGE_SELF, &usage);
        QTextStream(stdout)
            << app.platformName() << ' ' << file.fileName() << ' ' << file.size() << " bytes, "
            << view->document().model.count() << " blocks; init " << init
            << " ms, open -> first paint " << firstPaint << " ms, scroll p95 " << normal
            << " ms, jump p95 " << jumps << " ms, peak RSS " << usage.ru_maxrss / 1024 << " MiB\n";
        return 0;
}
