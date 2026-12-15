#include "DesignSystem.h"
#include "Ipc.h"
#include "MainWindow.h"
#include "MarkdownView.h"
#include "math/MathRenderer.h"

#include <QBuffer>
#include <QClipboard>
#include <QJsonDocument>
#include <QJsonObject>
#include <QLocalSocket>
#include <QProcess>
#include <QLabel>
#include <QLineEdit>
#include <QToolButton>
#include <QListView>
#include <QMimeData>
#include <QPainter>
#include <QScreen>
#include <QScrollBar>
#include <QSvgRenderer>
#include <QTcpServer>
#include <QTcpSocket>
#include <QTemporaryDir>
#include <QtTest>

// Exercise the real HTTP client without depending on public hosts. A missing
// response leaves the request open so cancellation can be tested deterministically.
class ImageServer : public QTcpServer {
    public:
        QHash<QByteArray, QByteArray> responses;
        QList<QByteArray> requests;

        ImageServer() {
                connect(this, &QTcpServer::newConnection, this, [this] {
                        while (auto *socket = nextPendingConnection()) {
                                connect(socket, &QTcpSocket::disconnected, socket,
                                        &QObject::deleteLater);
                                connect(socket, &QTcpSocket::readyRead, socket,
                                        [this, socket, request = QByteArray{}]() mutable {
                                                request += socket->readAll();
                                                if (!request.contains("\r\n\r\n")) {
                                                        return;
                                                }
                                                requests.append(request);
                                                const auto response =
                                                    responses.value(request.split(' ').value(1));
                                                if (!response.isEmpty()) {
                                                        socket->write(response);
                                                        socket->disconnectFromHost();
                                                }
                                        });
                        }
                });
        }

        static QByteArray redirect(const QByteArray &location) {
                return "HTTP/1.1 302 Found\r\nConnection: close\r\nSet-Cookie: test=value\r\n"
                       "Content-Length: 0\r\nLocation: " +
                       location + "\r\n\r\n";
        }

        QString url(const QString &path) const {
                return QString("http://127.0.0.1:%1").arg(serverPort()) + path;
        }
};

class ReaderTests : public QObject {
        Q_OBJECT

        static void write(const QString &path, const QByteArray &data) {
                QFile file(path);
                QVERIFY(file.open(QIODevice::WriteOnly));
                QCOMPARE(file.write(data), data.size());
        }

    private slots:
        void initTestCase() {
                Design::apply(*qApp);
        }

        void gfm() {
                auto model = MarkdownParser::parse("# 读 Me!\n\n# 读 Me!\n\n> **bold** *italic* "
                                                   "~~gone~~ `mono` [local](a.md#h)\n\n"
                                                   "3. three\n   - sub\n\n- [x] done\n- [ ] "
                                                   "todo\n\n---\n\n"
                                                   "| a | b |\n| :- | -: |\n| **1** | two "
                                                   "|\n\n![cat](image.png)\n\n"
                                                   "```cpp\nint n = "
                                                   "23;\n```\n\n<script>alert(1)</script>\n");
                QCOMPARE(model.headings.size(), 2);
                QCOMPARE(model.anchors.value("读-me-1", -1), 1);
                QCOMPARE(model.count(), 13);
                const auto &b = model.blocks;
                QCOMPARE(b[2].quote, 1);
                QCOMPARE(b[2].text, "bold italic gone mono local");
                QCOMPARE(b[2].spans.size(), 5);
                QVERIFY(b[2].spans[0].style & Bold);
                QVERIFY(b[2].spans[1].style & Italic);
                QVERIFY(b[2].spans[2].style & Strike);
                QVERIFY(b[2].spans[3].style & Mono);
                QCOMPARE(b[2].spans[4].link, "a.md#h");
                QCOMPARE(b[3].marker, "3.");
                QCOMPARE(b[4].indent, 2);
                QCOMPARE(b[5].marker, "☑");
                QCOMPARE(b[6].marker, "☐");
                QCOMPARE(b[7].kind, Kind::Rule);
                QCOMPARE(b[8].kind, Kind::TableRow);
                QCOMPARE(b[8].alignments, "lr");
                QCOMPARE(b[9].cells.size(), 2);
                QCOMPARE(b[9].text, "1\ttwo");
                QCOMPARE(b[10].target, "image.png");
                QCOMPARE(b[11].kind, Kind::Code);
                QCOMPARE(b[11].target, "cpp");
                QCOMPARE(b[11].text, "int n = 23;");
                QCOMPARE(b[12].text, "<script>alert(1)</script>");
        }

        void autolinks() {
                const auto link = [](const QByteArray &source) {
                        const auto model = MarkdownParser::parse(source);
                        return model.blocks.front().spans.value(0).link;
                };
                QCOMPARE(link("www.example.org"), "http://www.example.org");
                QCOMPARE(link("https://example.org"), "https://example.org");
                QCOMPARE(link("name@example.org"), "mailto:name@example.org");
                QCOMPARE(link("name&commat;example.org"), "mailto:name@example.org");
        }

        void typoraInline() {
                MarkdownDocument doc;
                doc.model = MarkdownParser::parse("# ==关键标题==\n\n"
                                                  "前==重点 **加粗** [链接](note.md) "
                                                  "$x^2$==。H~2~O x^3^ ~~旧~~ X~long\\ text~\n\n"
                                                  "<u>下划线</u> <MARK>亮</MARK> <kbd>Esc</kbd><br "
                                                  "/>x<sub>n</sub> y<sup>2</sup> :smile:\n\n"
                                                  "| ==标题== | 量 |\n| --- | --- |\n| **==值==** "
                                                  "| H~2~ |\n");
                const auto &b = doc.model.blocks;
                QCOMPARE(doc.model.count(), 5);
                QCOMPARE(doc.model.headings.first().title, "关键标题");
                QCOMPARE(b[0].spans.first().style, int(Highlight));
                QCOMPARE(b[1].text, "前重点 加粗 链接 $x^2$。H2O x3 旧 Xlong text");
                const auto spanAt = [](const Block &block, const QString &word) {
                        const int offset = block.text.indexOf(word);
                        for (const auto &s : block.spans) {
                                if (s.start <= offset &&
                                    s.start + s.length >= offset + word.size()) {
                                        return s;
                                }
                        }
                        return Span{};
                };
                QCOMPARE(spanAt(b[1], "加粗").style, Highlight | Bold);
                QCOMPARE(spanAt(b[1], "链接").link, "note.md");
                QCOMPARE(spanAt(b[1], "$x^2$").style, Highlight | Math);
                QCOMPARE(spanAt(b[1], "3").style, int(Superscript));
                QCOMPARE(spanAt(b[1], "旧").style, int(Strike));
                QCOMPARE(spanAt(b[1], "long text").style, int(Subscript));
                QCOMPARE(b[2].text, "下划线 亮 Esc\nxn y2 😄");
                QCOMPARE(spanAt(b[2], "下划线").style, int(Underline));
                QCOMPARE(spanAt(b[2], "亮").style, int(Highlight));
                QCOMPARE(spanAt(b[2], "Esc").style, int(Keyboard));
                QCOMPARE(spanAt(b[2], "n").style, int(Subscript));
                QCOMPARE(spanAt(b[2], "2").style, int(Superscript));
                QCOMPARE(b[3].text, "标题\t量");
                QCOMPARE(b[4].text, "值\tH2");
                QCOMPARE(spanAt(b[4], "值").style, Highlight | Bold);
                LayoutEngine engine;
                engine.setViewportWidth(700, 0);
                engine.setDocument(&doc);
                const auto &run = *engine.layout(1).runs.front();
                QCOMPARE(run.objects.size(), 1);
                QVERIFY(run.objects.first().highlighted);
                const auto formats = run.layout.formats();
                QCOMPARE(formats.front().format.background().color(), Design::Mark);
                QCOMPARE(formats.last().format.verticalAlignment(),
                         QTextCharFormat::AlignSubScript);
        }

        void literalMarkers() {
                const auto doc = MarkdownParser::parse("\\==不着色==，==真正高亮==，`==代码==`，a "
                                                       "== b == c。\n\n"
                                                       "未闭合==abc <u>x :unknown: ^with space^ "
                                                       "~with space~\n\n"
                                                       "<u onclick='x'>unsafe</u> "
                                                       "&lt;mark&gt;literal&lt;/mark&gt;\n\n"
                                                       "[x](file==a==.md) https://example.org/\n\n"
                                                       "~~~text\n==plain== H~2~O x^2^ "
                                                       ":smile:\n~~~\n");
                QCOMPARE(doc.count(), 5);
                QCOMPARE(doc.blocks[0].text, "==不着色==，真正高亮，==代码==，a == b == c。");
                QCOMPARE(doc.blocks[0].spans.size(), 2);
                QCOMPARE(doc.blocks[0].spans.last().style, int(Mono));
                QCOMPARE(doc.blocks[1].text, "未闭合==abc <u>x :unknown: ^with space^ ~with "
                                             "space~");
                QCOMPARE(doc.blocks[2].text, "<u onclick='x'>unsafe</u> <mark>literal</mark>");
                QCOMPARE(doc.blocks[3].spans.first().link, "file==a==.md");
                QCOMPARE(doc.blocks[3].spans.last().link, "https://example.org/");
                QCOMPARE(doc.blocks[4].text, "==plain== H~2~O x^2^ :smile:");
                const auto nested = MarkdownParser::parse("前==**重点**==后，==A== 和 ==B==。");
                QCOMPARE(nested.blocks.front().text, "前重点后，A 和 B。");
                QCOMPARE(nested.blocks.front().spans.front().style, Highlight | Bold);
        }

        void htmlInline() {
                const QByteArray input = "前 <A HREF='Page.md#Title'><b>标题</b> **链接**</A> 后 "
                                         "<code>x &lt; y</code> <ins>插入</ins><!--hidden-->\n\n"
                                         "start <a href=\"#title\"><img src='a&amp;b.png' "
                                         "alt='A &amp; B'></a> end\n\n"
                                         "`<img src='code.png'>` <a href='x.md'>unclosed";
                const auto model = MarkdownParser::parse(input);
                const auto &b = model.blocks;
                QCOMPARE(model.count(), 5);
                QCOMPARE(b[0].text, "前 标题 链接 后 x < y 插入");
                QCOMPARE(b[0].spans.first().link, "Page.md#Title");
                QCOMPARE(b[0].spans.first().style, int(Bold));
                QCOMPARE(b[0].spans[2].link, "Page.md#Title");
                QCOMPARE(b[0].spans[3].style, int(Mono));
                QCOMPARE(b[0].spans.last().style, int(Underline));
                QCOMPARE(b[1].text, "start ");
                QCOMPARE(b[2].kind, Kind::Image);
                QCOMPARE(b[2].text, "A & B");
                QCOMPARE(b[2].target, "a&b.png");
                QCOMPARE(b[2].spans.first().link, "#title");
                QCOMPARE(b[3].text, " end");
                QCOMPARE(b[4].text, "<img src='code.png'> <a href='x.md'>unclosed");
        }

        void htmlBlocks() {
                MarkdownDocument doc;
                const QByteArray input = "# Before\n\n"
                                         "<div align=center>\n"
                                         "<h2 id='section'>HTML &amp; 中文</h2>\n"
                                         "<p>First  <strong>bold <em>both</em></strong><br>second\n"
                                         "line <a href='#section'>return</a> $x_n$</p>\n"
                                         "<hr></div>\n\n"
                                         "<blockquote><ol start='3'>"
                                         "<li>one<ul><li>nested</li></ul></li>"
                                         "<li>two</li></ol></blockquote>\n\n"
                                         "<pre><code class='language-c'>int a = 3;\n"
                                         "  a &lt; 4;\n"
                                         "</code></pre>\n\n"
                                         "## After";
                doc.model = MarkdownParser::parse(input);
                const auto &model = doc.model;
                const auto &b = model.blocks;
                QCOMPARE(model.count(), 9);
                QCOMPARE(model.headings.size(), 3);
                QCOMPARE(b[1].kind, Kind::Heading);
                QCOMPARE(b[1].level, 2);
                QCOMPARE(b[1].text, "HTML & 中文");
                QCOMPARE(b[1].alignment, Alignment::Center);
                QCOMPARE(model.anchors.value("section", -1), 1);
                QCOMPARE(model.anchors.value(LinkHandler::slug(b[1].text), -1), 1);
                QCOMPARE(b[2].text, "First bold both\nsecond line return $x_n$");
                QCOMPARE(b[2].spans[1].style, Bold | Italic);
                QCOMPARE(b[2].spans[2].link, "#section");
                QCOMPARE(b[2].spans.last().style, int(Math));
                QCOMPARE(b[3].kind, Kind::Rule);
                QCOMPARE(b[4].marker, "3.");
                QCOMPARE(b[4].quote, 1);
                QCOMPARE(b[5].indent, 2);
                QCOMPARE(b[6].marker, "4.");
                QCOMPARE(b[7].kind, Kind::Code);
                QCOMPARE(b[7].target, "c");
                QCOMPARE(b[7].text, "int a = 3;\n  a < 4;");
                QCOMPARE(b[8].text, "After");
                QCOMPARE(model.sourceIndex.lookup(4).block, 1);
                const int lineOffset = b[2].text.indexOf("line");
                QCOMPARE(model.sourceIndex.lookup(6), (Position{ 2, lineOffset }));
                QCOMPARE(model.sourceIndex.lookup(12), (Position{ 7, 11 }));
                LayoutEngine engine;
                engine.setViewportWidth(640, 0);
                engine.setDocument(&doc);
                QCOMPARE(engine.layout(1).runs[0]->layout.textOption().alignment(),
                         Qt::AlignHCenter);
                QCOMPARE(engine.layout(2).runs[0]->objects.size(), 1);
        }

        void htmlTable() {
                MarkdownDocument doc;
                const QByteArray input = "<table>\n"
                                         "<thead><tr><th>Key</th><th>Value</th></tr></thead>\n"
                                         "<tr><td> <b>A</b> </td><td align=right> $x$ </td></tr>\n"
                                         "<tr><td></td><td>B</td></tr></table>";
                doc.model = MarkdownParser::parse(input);
                QCOMPARE(doc.model.count(), 3);
                const auto &rows = doc.model.blocks;
                QCOMPARE(rows[0].kind, Kind::TableRow);
                QCOMPARE(rows[0].text, "Key\tValue");
                QCOMPARE(rows[1].text, "A\t$x$");
                QCOMPARE(rows[1].alignments, "lr");
                QCOMPARE(rows[1].cells[1], 2);
                QCOMPARE(rows[2].text, "\tB");
                QCOMPARE(doc.model.sourceIndex.lookup(3).block, 1);
                LayoutEngine engine;
                engine.setViewportWidth(640, 0);
                engine.setDocument(&doc);
                const auto &row = engine.layout(1);
                QCOMPARE(row.runs.size(), 2u);
                QCOMPARE(row.runs[1]->objects.size(), 1);
                QCOMPARE(row.runs[1]->layout.textOption().alignment(), Qt::AlignRight);
                const QByteArray span = "<table><tr><td colspan='2'>merged</td></tr></table>";
                const auto merged = MarkdownParser::parse(span);
                QCOMPARE(merged.blocks.front().kind, Kind::Code);
        }

        void htmlImages() {
                QTemporaryDir tmp;
                const auto path = tmp.filePath("fig.png");
                QImage pixels(300, 150, QImage::Format_RGB32);
                pixels.fill(Qt::blue);
                QVERIFY(pixels.save(path));
                MarkdownDocument doc;
                doc.path = tmp.filePath("test.md");
                doc.offline = true;
                const QByteArray input = "<p align=right><a href=\"next.md\"><img "
                                         "src=\"https://example.org/a?x=1&amp;y=2\" "
                                         "width=50%></a></p>\n\n"
                                         "<img alt='local' width='120' src='fig.png'>";
                doc.model = MarkdownParser::parse(input);
                const auto &b = doc.model.blocks;
                QCOMPARE(doc.model.count(), 2);
                QCOMPARE(b[0].target, "https://example.org/a?x=1&y=2");
                QCOMPARE(b[0].alignment, Alignment::Right);
                QCOMPARE(b[1].text, "local");
                LayoutEngine engine;
                engine.setViewportWidth(640, 0);
                engine.setDocument(&doc);
                const auto &remote = engine.layout(0);
                QVERIFY(remote.imagePath.isEmpty());
                QCOMPARE(remote.box.width(), (640 - 2 * Design::Margin) / 2.);
                QCOMPARE(remote.box.left(), remote.box.width());
                const QPointF origin(engine.left(), engine.y(0));
                QCOMPARE(engine.hitTest(origin + remote.box.center()).link, "next.md");
                QCOMPARE(engine.layout(1).imagePath, path);
                QSignalSpy ready(&engine.images, &ImageManager::ready);
                engine.images.request(path);
                QTRY_COMPARE(ready.count(), 1);
                engine.invalidateImage(path);
                QCOMPARE(engine.layout(1).box.size(), QSizeF(120, 60));
        }

        void htmlFallback() {
                const QByteArray input = "<!-- comment -->\n\n"
                                         "<div><script>fn()</script><img "
                                         "src='unused.png'></div>\n\n"
                                         "~~~html\n"
                                         "<h1>Literal</h1>\n"
                                         "~~~\n\n"
                                         "<details><summary>Example</summary><p>Visible</p></"
                                         "details>";
                const auto model = MarkdownParser::parse(input);
                const auto &b = model.blocks;
                QCOMPARE(model.count(), 4);
                QCOMPARE(b[0].kind, Kind::Code);
                QCOMPARE(b[0].target, "html");
                QVERIFY(b[0].text.startsWith("<div><script>"));
                QCOMPARE(b[1].kind, Kind::Code);
                QCOMPARE(b[1].text, "<h1>Literal</h1>");
                QCOMPARE(b[2].text, "Example");
                QCOMPARE(b[2].spans.first().style, int(Bold));
                QCOMPARE(b[3].text, "Visible");
                QVERIFY(model.headings.isEmpty());
        }

        void contentsAndNotes() {
                const auto doc = MarkdownParser::parse("# 章\n\n[TOC]\n\n$$\nx^2\n$$\n\n## "
                                                       "章\n\n文字[^a]，引用[^a]。\n\n[^a]: "
                                                       "==注释==\n");
                const auto &b = doc.blocks;
                QCOMPARE(doc.count(), 7);
                QCOMPARE(b[1].spans.first().link, "#章");
                QCOMPARE(b[2].spans.first().link, "#章-1");
                QCOMPARE(doc.headings[1].block, 4);
                QCOMPARE(doc.anchors.value("章-1"), 4);
                QCOMPARE(b[4].sourceLine, 9);
                QCOMPARE(b[5].text, "文字[1]，引用[1]。");
                QCOMPARE(b[5].spans.first().link, "#fn-1");
                QCOMPARE(b[5].spans.first().style, int(Superscript));
                QCOMPARE(doc.anchors.value("fn-1"), 6);
                QCOMPARE(doc.anchors.value("fnref-1"), 5);
                QCOMPARE(b[6].marker, "[1]");
                QCOMPARE(b[6].spans.first().style, int(Highlight));
                QCOMPARE(b[6].spans.last().link, "#fnref-1");
        }

        void mathAndOffsets() {
                MarkdownDocument doc;
                doc.model = MarkdownParser::parse(R"md(A $\{x_n\}$ **$\frac12$** B `$a_b$` \$10

$$
\frac{\sqrt{x^2}}{2}
$$

~~~latex
$\frac{1}{2}$
~~~
)md");
                QCOMPARE(doc.model.count(), 3);
                const auto &b = doc.model.blocks;
                QCOMPARE(b[0].text, R"(A $\{x_n\}$ $\frac12$ B $a_b$ $10)");
                QCOMPARE(b[0].spans.size(), 3);
                QVERIFY(b[0].spans[1].style & Math);
                QVERIFY(b[0].spans[1].style & Bold);
                QCOMPARE(b[1].kind, Kind::Formula);
                QCOMPARE(b[2].text, R"($\frac{1}{2}$)");
                LayoutEngine engine;
                engine.setViewportWidth(680, 0);
                engine.setDocument(&doc);
                const auto &run = *engine.layout(0).runs.front();
                QCOMPARE(run.objects.size(), 2);
                for (const auto &object : run.objects) {
                        QVERIFY(!object.formula.image.isNull());
                        QCOMPARE(run.toSource(object.glyph), object.start);
                        QCOMPARE(run.toSource(object.glyph + 1), object.start + object.length);
                        QCOMPARE(run.toGlyph(object.start + 1, true), object.glyph + 1);
                }
                QVERIFY(run.objects[0].rect.right() <= run.objects[1].rect.left());
                QCOMPARE(run.toSource(run.layout.text().size()), run.length);
                const auto code = run.layout.formats().last();
                QCOMPARE(run.layout.text().mid(code.start, code.length), "$a_b$");
                const auto &display = *engine.layout(1).runs[0];
                QCOMPARE(display.objects.size(), 1);
                QVERIFY(display.objects[0].rect.height() > 20);
                const auto font = Design::math(18);
                QVERIFY(renderMath("\\frac{1}", font, Design::Text, false).svg.isEmpty());
                auto svg =
                    renderMath(R"(\lim_{n\to\infty} \sum_{i=1}^n a_i)", font, Design::Text, true);
                QVERIFY(QSvgRenderer(svg.svg).isValid());
                auto cases =
                    renderMath(R"(D(x)=\begin{cases}1,& x\in\mathbb R,\\0,& x<0.\end{cases})", font,
                               Design::Text, true);
                QVERIFY(QSvgRenderer(cases.svg).isValid());
                QVERIFY(cases.size.height() > 30);
                QVERIFY(renderMath(R"(\begin{cases}x)", font, Design::Text, true).svg.isEmpty());
        }

        void localFilesOnly() {
                using namespace LinkHandler;
                const QString base = "/tmp/notes/read.md";
                for (const QString &s :
                     { "http://e/x.md", "https://example.com", "//host/a.md", "file://host/a.md",
                       "javascript:x", "data:image/png,hello", "mailto:a@b", "%2F%2Fhost/x.md" }) {
                        QVERIFY2(resolve(base, s).path.isEmpty(), qPrintable(s));
                }
                QCOMPARE(resolve(base, "../a%20b.md#中").path, "/tmp/a b.md");
                QCOMPARE(resolve(base, "#数学").path, base);
                QCOMPARE(resolve(base, "#%E4%B8%AD").fragment, "中");
                QCOMPARE(resolve(base, "file:///tmp/input.svg").path, "/tmp/input.svg");
                QVERIFY(!isMarkdown("example.html"));
                QVERIFY(isMarkdown("notes.MD"));
                MarkdownDocument doc;
                QString error;
                QVERIFY(!doc.load("missing.md", error));
                QVERIFY(!error.isEmpty());
        }

        void imageCacheAndReflow() {
                QTemporaryDir dir;
                const auto path = dir.filePath("image.png");
                const auto svg = dir.filePath("sample.svg");
                const auto blocked = dir.filePath("bad.svg");
                QImage image(100, 48, QImage::Format_RGB32);
                image.fill(Qt::green);
                QVERIFY(image.save(path));
                write(svg, "<svg xmlns='http://www.w3.org/2000/svg' width='27' height='35'><rect "
                           "width='10' height='10'/></svg>");
                write(blocked, "<svg width='40' height='40'><image "
                               "href='https://example.com/foo.png'/></svg>");
                MarkdownDocument doc{ dir.filePath("test.md"), MarkdownParser::parse("![](image."
                                                                                     "png)"
                                                                                     "\n\ntext") };
                LayoutEngine engine;
                engine.setViewportWidth(600, 0);
                engine.setDocument(&doc);
                auto &images = engine.images;
                QSignalSpy ready(&images, &ImageManager::ready);
                connect(&images, &ImageManager::ready, &images,
                        [&engine](const QString &p) { engine.invalidateImage(p); });
                const int before = engine.layout(0).height;
                const int oldY = engine.y(1);
                QVERIFY(images.request(path).isNull());
                QVERIFY(images.request(path).isNull());
                images.request(svg);
                images.request(blocked);
                QTRY_COMPARE(ready.count(), 3);
                QCOMPARE(images.size(path), QSize(100, 48));
                QCOMPARE(images.request(svg).size(), QSize(27, 35));
                QVERIFY(images.failed(blocked));
                const int after = engine.layout(0).height;
                QCOMPARE(after - before, 48 - Design::ImagePlaceholder);
                QCOMPARE(engine.y(1) - oldY, after - before);
                images.reset();
                images.request(path);
                images.reset();
                images.request(svg);
                QTRY_COMPARE(ready.count(), 4);
                QVERIFY(images.size(path).isEmpty());
        }

        void imageCacheNeverUpscales() {
                QTemporaryDir dir;
                const auto path = dir.filePath("large.png");
                QImage image(1500, 1500, QImage::Format_ARGB32);
                image.fill(Qt::blue);
                QVERIFY(image.save(path));
                ImageManager images;
                QSignalSpy ready(&images, &ImageManager::ready);
                images.request(path);
                QTRY_COMPARE(ready.count(), 1);
                QCOMPARE(images.request(path).size(), image.size());
        }

        void imageSources() {
                MarkdownDocument doc;
                doc.path = "/tmp/articles/test.md";
                const QString url = "https://example.org/photo.png@1052w_!x.avif?sig=a%2Fb+c&v=1";
                QCOMPARE(doc.imageSource(url + "#test"), url);
                const QString escaped = "http://example.org/a%20b.jpg";
                QCOMPARE(doc.imageSource(escaped), escaped);
                QCOMPARE(doc.imageSource("../local%20file.png"), "/tmp/local file.png");
                QVERIFY(LinkHandler::resolve(doc.path, url).path.isEmpty());
                for (const auto *bad :
                     { "https:///foo.png", "http://user:pass@example.org/a", "ftp://example.org/x",
                       "//example.org/a", "data:image/png,x", "file://example.org/a",
                       "javascript:x" }) {
                        QVERIFY2(doc.imageSource(bad).isEmpty(), bad);
                }
                doc.offline = true;
                QVERIFY(doc.imageSource(url).isEmpty());
                QCOMPARE(doc.imageSource("file:///tmp/local.png"), "/tmp/local.png");
        }

        void remoteImageRendering() {
                ImageServer server;
                QVERIFY(server.listen(QHostAddress::LocalHost));
                QImage pixels(97, 48, QImage::Format_RGB32);
                pixels.fill(Qt::green);
                QBuffer png;
                QVERIFY(png.open(QIODevice::WriteOnly));
                QVERIFY(pixels.save(&png, "PNG"));
                server.responses["/start?key=a%2Fb+c&v=1"] = ImageServer::redirect("/content");
                server.responses["/content"] = "HTTP/1.1 200 OK\r\nConnection: "
                                               "close\r\nContent-Type: application/octet-stream\r\n"
                                               "Transfer-Encoding: chunked\r\n\r\n" +
                                               QByteArray::number(png.data().size(), 16) + "\r\n" +
                                               png.data() + "\r\n0\r\n\r\n";

                const auto url = server.url("/start?key=a%2Fb+c&v=1");
                MarkdownDocument doc;
                doc.path = "/tmp/test.md";
                doc.model =
                    MarkdownParser::parse("![a](" + url.toUtf8() + "#x)\n\n![b](" + url.toUtf8() +
                                          ")\n\n[ordinary](" + server.url("/link").toUtf8() +
                                          ")\n\n" + QByteArray("more text\n\n").repeated(20) +
                                          "![below](" + server.url("/below").toUtf8() + ")");
                LayoutEngine engine;
                engine.setViewportWidth(600, 0);
                engine.setDocument(&doc);
                auto &images = engine.images;
                connect(&images, &ImageManager::ready, &images,
                        [&engine](const QString &path) { engine.invalidateImage(path); });
                QSignalSpy ready(&images, &ImageManager::ready);
                QCOMPARE(engine.layout(0).imagePath, url);
                QCOMPARE(engine.layout(1).imagePath, url);
                const int before = engine.y(2);
                QVERIFY(server.requests.isEmpty());
                QImage canvas(600, 420, QImage::Format_RGB32);
                auto paint = [&] {
                        QPainter painter(&canvas);
                        RenderEngine::paint(painter, canvas.rect(), engine, {});
                };
                paint();
                paint();
                QTRY_COMPARE(ready.count(), 1);
                QCOMPARE(server.requests.size(), 2);
                QVERIFY(server.requests.first().startsWith("GET /start?key=a%2Fb+c&v=1 "));
                QVERIFY(server.requests.last().startsWith("GET /content "));
                QVERIFY(!server.requests.last().toLower().contains("\r\ncookie:"));
                QVERIFY(!server.requests.first().toLower().contains("referer:"));
                QCOMPARE(images.size(url), pixels.size());
                paint();
                QCOMPARE(canvas.pixelColor(300, Design::Top + 12), QColor(Qt::green));
                QCOMPARE(engine.y(2) - before, 2 * (48 - Design::ImagePlaceholder));
                QCOMPARE(images.request(url).size(), pixels.size());
                doc.offline = true;
                engine.setDocument(&doc);
                QVERIFY(engine.layout(0).imagePath.isEmpty());
                paint();
                QCOMPARE(server.requests.size(), 2);
        }

#ifdef HAVE_LIBAVIF
        void remoteAvif() {
                // A 4x3 red AVIF. The endpoint's suffix intentionally says PNG.
                const auto avif = QByteArray::fromBase64(
                    "AAAAHGZ0eXBhdmlmAAAAAG1pZjFhdmlmbWlhZgAAANZtZXRhAAAAAAAAACFoZGxy"
                    "AAAAAAAAAABwaWN0AAAAAAAAAAAAAAAAAAAAACJpbG9jAAAAAERAAAEAAQAAAAAA"
                    "+gABAAAAAAAAACkAAAAjaWluZgAAAAAAAQAAABVpbmZlAgAAAAABAABhdjAxAAAA"
                    "AA5waXRtAAAAAAABAAAAVmlwcnAAAAA4aXBjbwAAAAxhdjFDgQAMAAAAABRpc3Bl"
                    "AAAAAAAAAAQAAAADAAAAEHBpeGkAAAAAAwgICAAAABZpcG1hAAAAAAAAAAEAAQOB"
                    "AgMAAAAxbWRhdBIACggYBHmiAhoNCDIbE4eXlmUBhhh+EAAAAEhYfTf7xwywOMzV"
                    "M0zI");
                ImageServer server;
                QVERIFY(server.listen(QHostAddress::LocalHost));
                server.responses["/banner.png"] = "HTTP/1.1 200 OK\r\nContent-Type: "
                                                  "image/avif\r\nConnection: close\r\n\r\n" +
                                                  avif;
                const auto url = server.url("/banner.png");
                ImageManager images;
                QSignalSpy ready(&images, &ImageManager::ready);
                images.request(url);
                QTRY_COMPARE(ready.count(), 1);
                QCOMPARE(server.requests.size(), 1);
                QVERIFY(server.requests.first().contains("image/avif"));
                const auto image = images.request(url);
                QCOMPARE(image.size(), QSize(4, 3));
                const auto color = image.pixelColor(1, 1);
                QVERIFY(color.red() > 180 && color.blue() < 80);
        }
#endif

        void remoteImageFailures() {
                ImageServer server;
                QVERIFY(server.listen(QHostAddress::LocalHost));
                const QByteArray svg = "<svg xmlns='http://www.w3.org/2000/svg' width='31' "
                                       "height='20'><rect width='10' height='10'/></svg>";
                const QByteArray ok = "HTTP/1.1 200 OK\r\nConnection: close\r\nContent-Type: "
                                      "image/svg+xml\r\n\r\n";
                server.responses["/icon"] = ok + svg;
                server.responses["/broken"] = ok + "<html>not an image</html>";
                server.responses["/external"] = ok + "<svg width='20' height='10'><image "
                                                     "href='file:///tmp/a.png'/></svg>";
                server.responses["/failed"] =
                    "HTTP/1.1 404 Not Found\r\nConnection: close\r\n\r\n" + svg;
                server.responses["/file"] = ImageServer::redirect("file:///tmp/a.png");
                server.responses["/large"] = "HTTP/1.1 200 OK\r\nConnection: "
                                             "close\r\nContent-Length: 33554433\r\n\r\n";
                server.responses["/loop"] = ImageServer::redirect("/loop");
                ImageManager images;
                QSignalSpy ready(&images, &ImageManager::ready);
                for (const auto &path : server.responses.keys()) {
                        images.request(server.url(path));
                }
                QTRY_COMPARE(ready.count(), server.responses.size());
                QCOMPARE(images.request(server.url("/icon")).size(), QSize(31, 20));
                for (const auto *path :
                     { "/broken", "/external", "/failed", "/file", "/large", "/loop" }) {
                        QVERIFY2(images.failed(server.url(path)), path);
                }
                QCOMPARE(server.requests.size(), server.responses.size() + 5);
        }

        void remoteImageReset() {
                ImageServer server;
                QVERIFY(server.listen(QHostAddress::LocalHost));
                ImageManager images;
                QSignalSpy ready(&images, &ImageManager::ready);
                for (int i = 0; i < 6; ++i) {
                        images.request(server.url("/wait/" + QString::number(i)));
                }
                QTRY_COMPARE(server.requests.size(), 3);
                QTemporaryDir dir;
                const auto path = dir.filePath("local.png");
                QImage local(12, 9, QImage::Format_RGB32);
                local.fill(Qt::blue);
                QVERIFY(local.save(path));
                images.request(path);
                QTRY_COMPARE(ready.count(), 1);
                QCOMPARE(images.size(path), local.size());
                images.reset();
                server.responses["/wait/0"] = "HTTP/1.1 200 OK\r\nConnection: close\r\n\r\n"
                                              "<svg xmlns='http://www.w3.org/2000/svg' width='22' "
                                              "height='21'/>";
                images.request(server.url("/wait/0"));
                QTRY_COMPARE(ready.count(), 2);
                QCOMPARE(images.size(server.url("/wait/0")), QSize(22, 21));
                QCOMPARE(server.requests.size(), 4);
                QVERIFY(images.size(server.url("/wait/1")).isEmpty());
        }

        void heightIndex() {
                HeightIndex index;
                std::vector<int> h(1003, 25);
                index.build(h);
                for (int i = 0; i < int(h.size()); i += 7) {
                        index.add(i, i % 50 - 15);
                        h[i] += i % 50 - 15;
                }
                int y = 0;
                for (int i = 0; i < int(h.size()); ++i) {
                        QCOMPARE(index.prefix(i), y);
                        QCOMPARE(index.at(y), i);
                        y += h[i];
                        QCOMPARE(index.at(y - 1), i);
                }
                QCOMPARE(index.at(y), int(h.size()) - 1);
                index.build({});
                QCOMPARE(index.at(0), -1);
        }

        void virtualViewport() {
                MarkdownDocument doc;
                doc.model = MarkdownParser::parse(
                    QByteArray("A paragraph with **formatting**.\n\n").repeated(20000));
                LayoutEngine engine;
                engine.setViewportWidth(500, 0);
                engine.setDocument(&doc);
                QCOMPARE(engine.cachedBlocks(), 0);
                const int top = engine.layoutVisibleRange(engine.y(10000), 500);
                QCOMPARE(engine.findBlockAt(top), 10000);
                QVERIFY(engine.cachedBlocks() < 100);
                const auto *layout = &engine.layout(10000);
                QCOMPARE(engine.layoutVisibleRange(top, 500), top);
                QCOMPARE(&engine.layout(10000), layout);
                const int newTop = engine.setViewportWidth(900, top);
                QCOMPARE(engine.findBlockAt(newTop), 10000);
                const int end = engine.layoutVisibleRange(engine.documentHeight() - 500, 500);
                QCOMPARE(end + 500, engine.documentHeight());
        }

        void incrementalScroll() {
                if (QGuiApplication::platformName() != "offscreen") {
                        QSKIP("Compare backing-store pixels only on the offscreen platform");
                }
                auto doc = std::make_shared<MarkdownDocument>();
                const QByteArray part = "# Title\n\n**Body** $x^2$ and text.\n\n"
                                        "~~~c\nint n;\n~~~\n\n";
                doc->model = MarkdownParser::parse(part.repeated(200));
                MarkdownView view;
                view.resize(560, 420);
                view.setDocument(doc);
                view.find("text", false);
                view.show();
                QVERIFY(QTest::qWaitForWindowExposed(&view));
                auto snapshot = [&] {
                        QCoreApplication::processEvents();
                        return view.screen()
                            ->grabWindow(view.winId(), 0, 0, view.viewport()->width(),
                                         view.viewport()->height())
                            .toImage();
                };
                auto *bar = view.verticalScrollBar();
                for (int delta : { 60, 112, -48, 8200, -120, 36 }) {
                        bar->setValue(bar->value() + delta);
                        const auto scrolled = snapshot();
                        QVERIFY(!scrolled.isNull());
                        view.viewport()->update();
                        QCOMPARE(snapshot(), scrolled);
                }
        }

        void longParagraph() {
                const QString s = QString(4095, 'a') + "🎉" + QString(12000, u'中');
                auto doc = std::make_shared<MarkdownDocument>();
                doc->model = MarkdownParser::parse("**" + s.toUtf8() + "**");
                QVERIFY(doc->model.count() >= 4);
                for (const auto &b : doc->model.blocks) {
                        QVERIFY(!b.text.front().isLowSurrogate());
                        QCOMPARE(b.spans.size(), 1);
                        QCOMPARE(b.spans.front().length, b.text.size());
                }
                MarkdownView view;
                view.setDocument(doc);
                QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
                QCOMPARE(view.selectedText(), s);
        }

        void independentCodeScroll() {
                MarkdownDocument doc;
                const QByteArray wide = QByteArray("abcd ").repeated(100) + "end";
                doc.model = MarkdownParser::parse("~~~\n" + wide + "\n" +
                                                  QByteArray("line\n").repeated(5000) +
                                                  "~~~\n\n~~~\n" + wide + "\n~~~");
                LayoutEngine engine;
                engine.setViewportWidth(500, 0);
                engine.setDocument(&doc);
                const auto &first = engine.layout(0);
                QVERIFY(first.maxOffset() > 0);
                QCOMPARE(first.code->starts.size(), 5001);
                QCOMPARE(doc.model.blocks[0].codeLines, first.code->starts.size());
                const auto *row = &engine.codeLine(0, 4000);
                QCOMPARE(row->layout.text(), "line");
                QCOMPARE(&engine.codeLine(0, 4000), row);
                engine.reveal({ 0, int(wide.size()) - 1 });
                QVERIFY(first.code->offset > 0);
                QCOMPARE(engine.layout(1).code->offset, 0);
                const auto &last = engine.codeLine(0, 5000);
                QCOMPARE(engine.reveal({ 0, last.start }),
                         engine.y(0) + Design::CodeHeader + 5000 * Design::CodeLine);
        }

        void backgroundHighlighting() {
                MarkdownDocument before, after;
                const auto body = QByteArray("int f(void) { return 1; }\n").repeated(1000);
                before.model = MarkdownParser::parse("~~~c\n" + body + "~~~");
                after.model = MarkdownParser::parse("~~~c\n// next\n" + body + "~~~");
                LayoutEngine engine;
                engine.setViewportWidth(500, 0);
                engine.setDocument(&before);
                engine.layout(0);
                QVERIFY(engine.codeLine(0, 0).layout.formats().isEmpty());

                // Replace the document before the first queued result is delivered.
                engine.setDocument(&after);
                engine.layout(0);
                QVERIFY(engine.codeLine(0, 0).layout.formats().isEmpty());
                QTRY_VERIFY(!engine.codeLine(0, 0).layout.formats().isEmpty());
                const auto comment = engine.codeLine(0, 0).layout.formats().first();
                QCOMPARE(comment.length, 7);
                QCOMPARE(comment.format.foreground().color(),
                         Design::syntax(CodeHighlighter::Token::Comment));
                QVERIFY(!engine.codeLine(0, 1).layout.formats().isEmpty());
        }

        void codeAndCopy() {
                const QString text = "// 中文 🎉\nint foo() { return 123; }";
                const auto colors = CodeHighlighter::highlight(text, "c");
                QVERIFY(colors.size() >= 4);
                QCOMPARE(colors.first().token, CodeHighlighter::Token::Comment);
                int previous = 0;
                bool number = false;
                for (auto range : colors) {
                        QVERIFY(range.start >= previous);
                        previous = range.start + range.length;
                        if (range.token == CodeHighlighter::Token::Number) {
                                QCOMPARE(text.mid(range.start, range.length), "123");
                                number = true;
                        }
                }
                QVERIFY(number);
                auto doc = std::make_shared<MarkdownDocument>();
                doc->model = MarkdownParser::parse("```c\n" + text.toUtf8() + "\n```\n\ntail");
                MarkdownView view;
                view.resize(640, 400);
                view.setDocument(doc);
                view.show();
                QVERIFY(QTest::qWaitForWindowExposed(&view));
                QTest::mouseClick(view.viewport(), Qt::LeftButton, {},
                                  { view.viewport()->width() - Design::Margin - 32,
                                    Design::Top + 18 });
                QCOMPARE(QApplication::clipboard()->text(), text);
                const QPoint start(Design::Margin + 36, Design::Top + Design::CodeHeader + 10);
                QTest::mousePress(view.viewport(), Qt::LeftButton, {}, start);
                QTest::mouseMove(view.viewport(), start + QPoint(300, 0));
                QTest::mouseRelease(view.viewport(), Qt::LeftButton, {}, start + QPoint(300, 0));
                QCOMPARE(view.selectedText(), text.section('\n', 0, 0));
                QTest::keyClick(&view, Qt::Key_A, Qt::ControlModifier);
                QTest::keyClick(&view, Qt::Key_C, Qt::ControlModifier);
                QCOMPARE(QApplication::clipboard()->text(), text + "\ntail");
        }

        void sourceIndex() {
                const auto model = MarkdownParser::parse("# 文档\n\n[toc]\n\nfirst 🎉\n**second**  "
                                                         "\nthird\n\n"
                                                         "$$\nx+1\n$$\n\n## "
                                                         "Code\n\n~~~c\n中文\n\nlast\n~~~\n\n"
                                                         "    one\n    two\n\n| a | b |\n| - | - "
                                                         "|\n| c | d |\n");
                const auto &index = model.sourceIndex;
                QCOMPARE(index.lookup(0).block, -1);
                QCOMPARE(index.lookup(1).block, 0);
                QCOMPARE(index.lookup(2).block, 0); // tie between a heading and [toc]
                QCOMPARE(index.lookup(3).block, 1);
                QCOMPARE(index.lookup(5).block, 3);
                QCOMPARE(index.lookup(6), (Position{ 3, 9 })); // UTF-16, excluding emphasis markers
                QCOMPARE(index.lookup(7), (Position{ 3, 16 }));
                QCOMPARE(index.lookup(10).block, 4);
                QCOMPARE(index.lookup(13).block, 5);
                QCOMPARE(index.lookup(15), (Position{ 6, 0 }));
                QCOMPARE(index.lookup(16), (Position{ 6, 0 }));
                QCOMPARE(index.lookup(17), (Position{ 6, 3 }));
                QCOMPARE(index.lookup(18), (Position{ 6, 4 }));
                QCOMPARE(index.lookup(19), (Position{ 6, 4 }));
                QCOMPARE(index.lookup(21), (Position{ 7, 0 }));
                QCOMPARE(index.lookup(22), (Position{ 7, 4 }));
                QCOMPARE(index.lookup(24).block, 8);
                QCOMPARE(index.lookup(26).block, 9);
                QCOMPARE(index.lookup(10000).block, 9);
                QCOMPARE(MarkdownParser::parse("\n\n").sourceIndex.lookup(1).block, -1);

                const auto toc = MarkdownParser::parse("[toc]\n\n# A\n\n[toc]\n\n"
                                                       "Notes[^b] [^a].\n\n"
                                                       "[^a]: early\n\n[^b]: late\n\n# B\n");
                QCOMPARE(toc.sourceIndex.lookup(5).block, 3);
                QCOMPARE(toc.sourceIndex.lookup(9).block, 8);
                QCOMPARE(toc.sourceIndex.lookup(11).block, 7);
                QCOMPARE(toc.sourceIndex.lookup(13).block, 6);
                QCOMPARE(toc.anchors.value("b"), 6);

                const auto notes = MarkdownParser::parse("Note[^a]\n\n[^a]: body\n\n# End\n");
                QCOMPARE(notes.sourceIndex.lookup(3).block, 2);
                QCOMPARE(notes.sourceIndex.lookup(5).block, 1);
                const auto split = MarkdownParser::parse(QByteArray(4095, 'x') + "\nnext\nlast");
                QCOMPARE(split.sourceIndex.lookup(1).block, 0);
                QCOMPARE(split.sourceIndex.lookup(2), (Position{ 1, 0 }));
                QCOMPARE(split.sourceIndex.lookup(3), (Position{ 1, 5 }));
                const auto image = MarkdownParser::parse("before\n![pic](test.png)\nafter");
                QCOMPARE(image.sourceIndex.lookup(2).block, 1);
                QCOMPARE(image.sourceIndex.lookup(3).block, 2);
        }

        void sourceNavigationAndReload() {
                QTemporaryDir dir;
                const auto path = dir.filePath("doc.md");
                const auto code =
                    QByteArray("~~~\n") + QByteArray("line\n").repeated(300) + "~~~\n";
                write(path, code);
                MainWindow window;
                window.resize(750, 460);
                window.show();
                auto *view = window.findChild<MarkdownView *>();
                auto *bar = view->verticalScrollBar();
                auto target = [view](int line) {
                        return Design::Top + Design::CodeHeader + (line - 2) * Design::CodeLine -
                               view->viewport()->height() / 3;
                };
                QSignalSpy loads(&window, &MainWindow::loadFinished);
                window.openFile(path, {}, 140);
                QTRY_COMPARE(loads.size(), 1);
                QCOMPARE(bar->value(), target(140));
                QVERIFY(window.goToLine(75));
                QCOMPARE(bar->value(), target(75));
                QVERIFY(!window.goToLine(0));
                QCOMPARE(bar->value(), target(75));

                const int oldTop = bar->value() + 7;
                bar->setValue(oldTop);
                write(path, code + "\n# Updated\n");
                QVERIFY(window.reloadFile());
                QTRY_COMPARE(loads.size(), 2);
                QCOMPARE(view->document().model.headings.first().title, "Updated");
                QCOMPARE(bar->value(), oldTop);

                write(path, QByteArray("~~~\n") + QByteArray("\n").repeated(500) + "~~~\n");
                QVERIFY(window.reloadFile(400));
                QTRY_COMPARE(loads.size(), 3);
                QCOMPARE(bar->value(), target(400));
                QVERIFY(QFile::remove(path));
                QVERIFY(window.reloadFile());
                QTRY_COMPARE(loads.size(), 4);
                QVERIFY(!loads.last().at(0).toBool());
                QCOMPARE(bar->value(), target(400));
                QCOMPARE(view->document().model.count(), 1);
        }

        void localCommands() {
                QTemporaryDir dir;
                const auto path = dir.filePath("ipc.md");
                write(path, QByteArray("old\n\n").repeated(200));
                const auto name = QString("test-%1").arg(QCoreApplication::applicationPid());
                QString error;
                QVERIFY(Ipc::socketPath("../other", error).isEmpty());
                MainWindow window;
                Ipc::Server server(window);
                QVERIFY2(server.listen(name, error), qPrintable(error));
                Ipc::Server duplicate(window);
                QVERIFY(!duplicate.listen(name, error));
                window.show();
                auto *view = window.findChild<MarkdownView *>();
                auto *bar = view->verticalScrollBar();
                QLocalSocket socket;
                socket.connectToServer(Ipc::socketPath(name, error));
                QVERIFY(socket.waitForConnected(1000));
                const auto response = [&socket] {
                        return QJsonDocument::fromJson(socket.readLine()).object();
                };
                socket.write(R"({"cmd":"goto","line":1}
not json
{"cmd":"unknown"}
{"cmd":"goto","line":0}
{"cmd":"reload","line":1.5}
)");
                for (const char *message : { "no_document", "invalid_json", "unknown_command",
                                             "invalid_line", "invalid_line" }) {
                        QTRY_VERIFY(socket.canReadLine());
                        const auto result = response();
                        QVERIFY(!result.value("ok").toBool());
                        QCOMPARE(result.value("error").toString(), message);
                }

                window.openFile(path);
                socket.write("{\"cmd\":\"goto\",");
                socket.flush();
                QTRY_VERIFY(!window.isLoading());
                QVERIFY(!socket.canReadLine());
                socket.write("\"line\":220}\n");
                QTRY_VERIFY(socket.canReadLine());
                QVERIFY(response().value("ok").toBool());
                QVERIFY(bar->value() > 0);

                // The last goto must apply to the new document, not the old one.
                write(path, QByteArray("new\n\n").repeated(500));
                socket.write(R"({"cmd":"reload","line":1}
{"cmd":"goto","line":900}
)");
                QTRY_VERIFY(socket.canReadLine());
                QVERIFY(response().value("ok").toBool());
                QCOMPARE(view->document().model.count(), 500);
                QTRY_VERIFY(socket.canReadLine());
                QVERIFY(response().value("ok").toBool());
                QVERIFY(bar->value() > bar->maximum() * 0.8);

                QProcess client;
                auto env = QProcessEnvironment::systemEnvironment();
                env.remove("DISPLAY");
                env.insert("QT_QPA_PLATFORM", "no-gui");
                client.setProcessEnvironment(env);
                client.setProgram(QCoreApplication::applicationDirPath() + "/mdr");
                client.setArguments({ "--remote", name, "--reload", "--line", "1" });
                client.start();
                QTRY_COMPARE(client.state(), QProcess::NotRunning);
                QCOMPARE(client.exitStatus(), QProcess::NormalExit);
                QCOMPARE(client.exitCode(), 0);
                QCOMPARE(client.readAllStandardOutput(), "{\"ok\":true}\n");
                QCOMPARE(bar->value(), 0);

                QVERIFY(QFile::remove(path));
                socket.write("{\"cmd\":\"reload\"}\n");
                QTRY_VERIFY(socket.canReadLine());
                QCOMPARE(response().value("error").toString(), "reload_failed");
                QCOMPARE(view->document().model.blocks.front().text, "new");
                socket.write(QByteArray(Ipc::MaxMessage, 'x'));
                QTRY_VERIFY(socket.canReadLine());
                QCOMPARE(response().value("error").toString(), "request_too_large");
        }

        void navigationAndSearch() {
                QTemporaryDir dir;
                auto file = dir.filePath("start.md");
                auto next = dir.filePath("other.md");
                write(file, "[next](other.md#target)\n");
                write(next, "# Top\n\nFirst\n\n" + QByteArray("Body\n\n").repeated(100) +
                                "# Target\n\nFIRST\n");
                MainWindow window;
                window.show();
                window.activateWindow();
                QVERIFY(QTest::qWaitForWindowActive(&window));
                window.openFile(file);
                auto *view = window.findChild<MarkdownView *>();
                auto *bar = view->verticalScrollBar();
                QTRY_COMPARE(view->document().path, file);
                QTest::mouseClick(view->viewport(), Qt::LeftButton, {},
                                  { (view->viewport()->width() - Design::MaxWidth) / 2 + 10,
                                    Design::Top + 13 });
                QTRY_COMPARE(view->document().path, next);
                QTRY_VERIFY(bar->value() > 0);
                const auto *outline = window.findChild<QListView *>();
                QCOMPARE(outline->model()->rowCount(), 2);
                QVERIFY(!outline->isVisible());
                auto *status = window.findChild<QWidget *>("statusLine");
                QVERIFY(status && status->isVisible());
                QCOMPARE(view->geometry().top(), 0);
                QCOMPARE(status->geometry().top(), view->geometry().bottom() + 1);
                auto *filename = status->findChild<QToolButton *>("fileName");
                auto *position = status->findChild<QLabel *>("position");
                QVERIFY(filename && position);
                QCOMPARE(status->findChildren<QWidget *>().size(), 2);
                QCOMPARE(filename->text(), "other.md");
                QTRY_VERIFY(position->text().startsWith("Bot "));
                QVERIFY(filename->geometry().right() < status->width() / 2);
                QVERIFY(position->geometry().left() > status->width() / 2);
                QTest::keyClick(&window, Qt::Key_B, Qt::ControlModifier);
                QTRY_VERIFY(outline->isVisible());
                QTest::mouseClick(outline->viewport(), Qt::LeftButton, {}, { 35, 15 });
                QTRY_COMPARE(bar->value(), 0);
                QTest::keyClick(&window, Qt::Key_B, Qt::ControlModifier);
                QTRY_VERIFY(!outline->isVisible());
                QTRY_COMPARE(position->text(), "Top 1:1");
                QTest::keyClick(view, Qt::Key_A, Qt::ControlModifier);
                QCOMPARE(filename->text(), "other.md");
                QCOMPARE(position->text(), "Top 1:1");
                QTest::mouseClick(view->viewport(), Qt::LeftButton, {}, { 25, 30 });
                QSignalSpy changes(view, &MarkdownView::matchesChanged);
                QTest::keyClick(&window, Qt::Key_F, Qt::ControlModifier);
                auto *query = window.findChild<QLineEdit *>("find");
                QTRY_VERIFY(query->isVisible());
                QVERIFY(!status->isAncestorOf(query));
                QVERIFY(filename->isVisible() && position->isVisible());
                QTest::keyClicks(query, "first");
                QCOMPARE(window.findChild<QLabel *>("matches")->text(), "[1/2]");
                QCOMPARE(changes.last().at(1).toInt(), 2);
                QTest::keyClick(query, Qt::Key_Return);
                QCOMPARE(changes.last().at(0).toInt(), 2);
                QVERIFY(bar->value() > 0);
                QTest::keyClick(query, Qt::Key_Return, Qt::ShiftModifier);
                QCOMPARE(changes.last().at(0).toInt(), 1);
                QTest::keyClick(query, Qt::Key_Escape);
                QVERIFY(!query->isVisible());
                QTRY_COMPARE(status->geometry().top(), view->geometry().bottom() + 1);
                QMimeData data;
                data.setUrls({ QUrl::fromLocalFile(file) });
#if QT_VERSION >= QT_VERSION_CHECK(6, 12, 0)
                const QPointF pos(20, 20);
#else
                const QPoint pos(20, 20);
#endif
                QDragEnterEvent enter(pos, Qt::CopyAction, &data, Qt::LeftButton, {});
                QApplication::sendEvent(&window, &enter);
                QVERIFY(enter.isAccepted());
                QDropEvent drop({ 20, 20 }, Qt::CopyAction, &data, Qt::LeftButton, {});
                QApplication::sendEvent(&window, &drop);
                QTRY_COMPARE(view->document().path, file);
        }
};

QTEST_MAIN(ReaderTests)
#include "ReaderTests.moc"
