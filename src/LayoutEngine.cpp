#include "LayoutEngine.h"

#include "DesignSystem.h"
#include "math/MathRenderer.h"
#include <QFontMetricsF>
#include <QPainter>
#include <algorithm>
#include <bit>
#include <numeric>
#include <utility>

namespace D = Design;

void HeightIndex::build(const std::vector<int> &heights) {
        tree.assign(heights.size() + 1, 0);
        for (int i = 1; i < int(tree.size()); ++i) {
                tree[i] += heights[i - 1];
                const int parent = i + (i & -i);
                if (parent < int(tree.size())) {
                        tree[parent] += tree[i];
                }
        }
}

void HeightIndex::add(int index, int delta) {
        for (int i = index + 1; i < int(tree.size()); i += i & -i) {
                tree[i] += delta;
        }
}

int HeightIndex::prefix(int count) const {
        int total = 0;
        for (; count; count &= count - 1) {
                total += tree[count];
        }
        return total;
}

int HeightIndex::at(int y) const {
        if (tree.size() < 2) {
                return -1;
        }
        int i = 0;
        for (int step = std::bit_floor(tree.size() - 1); step; step /= 2) {
                if (i + step < int(tree.size()) && tree[i + step] <= y) {
                        i += step;
                        y -= tree[i];
                }
        }
        return std::min(i, int(tree.size()) - 2);
}

int TextRun::toGlyph(int offset, bool end) const {
        int pos = offset - start;
        for (const auto &o : objects) {
                if (offset <= o.start) {
                        break;
                }
                if (offset < o.start + o.length) {
                        return o.glyph + int(end);
                }
                pos -= o.length - 1;
        }
        return pos;
}

int TextRun::toSource(int glyph) const {
        int pos = start + glyph;
        for (const auto &o : objects) {
                if (glyph <= o.glyph) {
                        break;
                }
                pos += o.length - 1;
        }
        return pos;
}

int TextRun::hit(QPointF point, bool onCharacter) const {
        point -= origin;
        int first = 0, end = layout.lineCount();
        if (!end) {
                return start;
        }
        while (first + 1 < end) {
                const int mid = (first + end) / 2;
                if (point.y() < layout.lineAt(mid).y()) {
                        end = mid;
                } else {
                        first = mid;
                }
        }
        const auto line = layout.lineAt(first);
        if (onCharacter && !line.naturalTextRect().contains(point)) {
                return -1;
        }
        const auto mode = onCharacter ? QTextLine::CursorOnCharacter :
                                        QTextLine::CursorBetweenCharacters;
        return toSource(line.xToCursor(point.x(), mode));
}

CodeLayout::CodeLayout(const Block &block) {
        const QString &s = block.text;
        int longest = 0, columns = 0;
        starts.reserve(block.codeLines);
        starts.append(0);
        for (int i = 0; i < s.size(); ++i) {
                if (s[i] == '\n') {
                        starts.append(i + 1);
                        longest = std::max(longest, columns);
                        columns = 0;
                } else if (s[i] == '\t') {
                        columns += 4 - columns % 4;
                } else {
                        columns += s[i].unicode() >= 0x2e80 ? 2 : 1;
                }
        }
        width = qCeil(std::max(longest, columns) * QFontMetricsF(D::mono()).horizontalAdvance(' '));
        gutter =
            26 +
            QFontMetrics(D::mono(D::SmallSize)).horizontalAdvance(QString::number(starts.size()));
}

int CodeLayout::lineAt(int offset) const {
        return int(std::upper_bound(starts.begin(), starts.end(), offset) - starts.begin()) - 1;
}

QRectF BlockLayout::copyRect() const {
        return { box.right() - 72, box.top() + 4, 64, D::CodeHeader - 8 };
}

QRectF BlockLayout::codeArea() const {
        return box.adjusted(code->gutter + 12, D::CodeHeader, -12, -D::CodeFooter);
}

QRectF BlockLayout::track() const {
        const auto area = codeArea();
        return { area.left(), area.bottom() + 4, area.width(), 6 };
}

int BlockLayout::maxOffset() const {
        return std::max(0, qCeil(code->width - codeArea().width()));
}

QRectF BlockLayout::thumb() const {
        auto bar = track();
        if (!maxOffset()) {
                return bar;
        }
        const qreal w = std::max(24., bar.width() * bar.width() / code->width);
        bar.translate((bar.width() - w) * code->offset / maxOffset(), 0);
        bar.setWidth(w);
        return bar;
}

FormulaImage LayoutEngine::formula(const QString &source, int size, bool display) {
        const QString key = QString::number(size) + source;
        if (auto *cached = formulas.object(key)) {
                return *cached;
        }
        const int delimiter = source.startsWith(u"$$") ? 2 : 1;
        const auto tex = QStringView(source).sliced(delimiter, source.size() - 2 * delimiter);
        const auto drawing = layoutMath(tex.trimmed(), D::math(size), display);
        if (drawing.path.isEmpty() || drawing.size.width() * drawing.size.height() > 512 * 1024) {
                return {};
        }
        // Rasterize the native path at 2x without a round trip through SVG.
        QImage image(drawing.size * 2, QImage::Format_ARGB32_Premultiplied);
        image.fill(Qt::transparent);
        QPainter painter(&image);
        painter.setRenderHint(QPainter::Antialiasing);
        painter.scale(2, 2);
        painter.fillPath(drawing.path, D::Text);
        painter.end();
        FormulaImage result{ image, drawing.size, drawing.baseline };
        formulas.insert(key, new FormulaImage(result), 1 + image.sizeInBytes() / 1024);
        return result;
}

std::unique_ptr<TextRun> LayoutEngine::shape(const Block &b, int start, int length, qreal available,
                                             Qt::Alignment align) {
        auto run = std::make_unique<TextRun>();
        run->start = start;
        run->length = length;
        const bool display = b.kind == Kind::Formula;
        const int level = b.kind == Kind::Heading ? b.level : 0;
        QFont font = D::body(level);
        if (b.kind == Kind::TableRow && !b.level) {
                font.setBold(true);
        }
        if (b.quote) {
                font.setItalic(true);
        }
        QString text;
        QList<QTextLayout::FormatRange> formats;
        int cursor = start;

        auto addSpan = [&](const Span &span) {
                const int at = span.start;
                QTextCharFormat fmt;
                if (span.style & Highlight) {
                        fmt.setBackground(D::Mark);
                }
                if (span.style & Math) {
                        auto math = formula(b.text.mid(at, span.length),
                                            display ? D::DisplayMathSize : font.pixelSize(),
                                            display);
                        if (!math.image.isNull()) {
                                const qreal scale =
                                    std::min(1., std::max(1., available - 4) / math.size.width());
                                math.size *= scale;
                                math.baseline *= scale;
                                // A single transparent glyph reserves the object's advance. Qt
                                // still owns line breaking, shaping and bidirectional ordering.
                                text += QStringView(b.text).sliced(cursor, at - cursor);
                                cursor = at + span.length;
                                const int glyph = text.size();
                                const QChar placeholder(0x25a1);
                                fmt.setForeground(Qt::transparent);
                                fmt.setFontLetterSpacingType(QFont::AbsoluteSpacing);
                                const auto advance =
                                    QFontMetricsF(font).horizontalAdvance(placeholder);
                                fmt.setFontLetterSpacing(math.size.width() + 3 - advance);
                                formats.append({ glyph, 1, fmt });
                                run->objects.append({ glyph,
                                                      at,
                                                      span.length,
                                                      math,
                                                      {},
                                                      bool(span.style & Highlight) });
                                text += placeholder;
                                return;
                        }
                }
                if (span.style & (Mono | Keyboard)) {
                        fmt.setFont(D::mono());
                        fmt.setForeground(span.style & Keyboard ? D::Text : D::Inline);
                        if (!(span.style & Highlight)) {
                                fmt.setBackground(span.style & Keyboard ? D::Border : D::InlineBg);
                        }
                }
                if (span.style & Bold) {
                        fmt.setFontWeight(QFont::Bold);
                }
                if (span.style & Italic) {
                        fmt.setFontItalic(true);
                }
                if (span.style & Strike) {
                        fmt.setFontStrikeOut(true);
                }
                if (span.style & Underline) {
                        fmt.setFontUnderline(true);
                }
                if (span.style & Superscript) {
                        fmt.setVerticalAlignment(QTextCharFormat::AlignSuperScript);
                }
                if (span.style & Subscript) {
                        fmt.setVerticalAlignment(QTextCharFormat::AlignSubScript);
                }
                if (!span.link.isEmpty()) {
                        fmt.setForeground(D::Link);
                        fmt.setFontUnderline(true);
                }
                if (span.style & Highlight) {
                        fmt.setForeground(D::MarkText);
                }
                formats.append({ int(text.size()) + at - cursor, span.length, fmt });
        };
        if (display) {
                addSpan({ start, length, Math, {} });
        } else {
                auto first = std::lower_bound(b.spans.cbegin(), b.spans.cend(), start,
                                              [](const Span &s, int i) { return s.start < i; });
                for (; first != b.spans.cend() && first->start < start + length; ++first) {
                        addSpan(*first);
                }
        }
        // Ordinary spans only affect formatting; share the block's text until
        // a formula actually needs replacing with a placeholder glyph.
        if (cursor == start) {
                text = b.text.mid(start, length);
        } else {
                text += QStringView(b.text).sliced(cursor, start + length - cursor);
        }
        text.replace('\n', QChar::LineSeparator);
        auto &layout = run->layout;
        layout.setFont(font);
        layout.setText(text);
        layout.setCacheEnabled(true);
        layout.setFormats(formats);
        QTextOption opt(align);
        opt.setWrapMode(QTextOption::WrapAtWordBoundaryOrAnywhere);
        layout.setTextOption(opt);
        layout.beginLayout();
        int next = 0;
        while (true) {
                auto line = layout.createLine();
                if (!line.isValid()) {
                        break;
                }
                line.setLineWidth(available);
                qreal ascent = line.ascent(), descent = line.descent();
                const int first = next;
                while (next < run->objects.size() &&
                       run->objects[next].glyph < line.textStart() + line.textLength()) {
                        const auto &math = run->objects[next++].formula;
                        ascent = std::max(ascent, math.baseline);
                        descent = std::max(descent, math.size.height() - math.baseline);
                }
                const qreal lineHeight = std::max(font.pixelSize() * 1.6, ascent + descent + 4);
                const qreal baseline = run->height + (lineHeight - ascent - descent) / 2 + ascent;
                line.setPosition({ 0, baseline - line.ascent() });
                for (int i = first; i < next; ++i) {
                        auto &box = run->objects[i];
                        const qreal x = std::min(line.cursorToX(box.glyph),
                                                 line.cursorToX(box.glyph, QTextLine::Trailing));
                        box.rect = QRectF(QPointF(x + 1.5, baseline - box.formula.baseline),
                                          box.formula.size);
                }
                run->height += lineHeight;
        }
        layout.endLayout();
        return run;
}

void LayoutEngine::measure(int id, BlockLayout &out) {
        const auto &b = model().blocks[id];
        const int left = std::min(width / 2, b.quote * D::QuoteIndent + b.indent * D::Indent);
        int top = 0, bottom = b.indent ? 7 : 15;
        if (b.kind == Kind::Heading && id) {
                top = b.level == 1 ? 23 : 14;
        }
        if (id + 1 < model().count() && model().blocks[id + 1].continuation) {
                bottom = 0;
        }
        if (b.kind == Kind::TableRow) {
                if (!b.level) {
                        top = 5;
                }
                if (id + 1 < model().count() && model().blocks[id + 1].kind == Kind::TableRow &&
                    model().blocks[id + 1].level) {
                        bottom = 0;
                }
        }
        const int w = width - left;
        qreal boxLeft = left, boxWidth = w, h = 0;
        if (b.kind == Kind::Rule) {
                h = 16;
        } else if (b.kind == Kind::Code) {
                auto &code = codes.try_emplace(id, b).first->second;
                out.code = &code;
                h = D::CodeHeader + D::CodeLine * code.starts.size() + D::CodeFooter;
        } else if (b.kind == Kind::Image) {
                const QString path = document->imageSource(b.target);
                out.imagePath = path;
                if (!path.isEmpty()) {
                        imageBlocks[path].insert(id);
                }
                const auto size = images.size(path);
                if (b.imageWidth) {
                        boxWidth = b.widthPercent ? w * b.imageWidth / 100. :
                                                    std::min(w, b.imageWidth);
                }
                if (!size.isEmpty()) {
                        const auto drawnWidth = std::min(boxWidth, qreal(size.width()));
                        h = size.height() * drawnWidth / size.width();
                        if (b.alignment != Alignment::Default) {
                                boxWidth = drawnWidth;
                        }
                } else {
                        h = D::ImagePlaceholder;
                }
                if (b.alignment == Alignment::Right) {
                        boxLeft += w - boxWidth;
                } else if (b.alignment != Alignment::Left) {
                        boxLeft += (w - boxWidth) / 2;
                }
        } else if (b.kind == Kind::TableRow) {
                const int total =
                    std::accumulate(b.columnWeights.cbegin(), b.columnWeights.cend(), 0);
                const qreal minWidth = std::min(64., qreal(w) / std::max(1, int(b.cells.size())));
                const qreal extra = (w - minWidth * b.cells.size()) / std::max(1, total);
                qreal x = left;
                for (int i = 0; i < b.cells.size(); ++i) {
                        const int start = b.cells[i];
                        const int end = i + 1 < b.cells.size() ? b.cells[i + 1] - 1 : b.text.size();
                        const auto a = b.alignments.at(i);
                        const auto align = a == 'c' ? Qt::AlignHCenter :
                                           a == 'r' ? Qt::AlignRight :
                                                      Qt::AlignLeft;
                        const qreal cellWidth = minWidth + extra * b.columnWeights[i];
                        const qreal pad = std::min(qreal(D::TablePad), cellWidth / 6);
                        auto run =
                            shape(b, start, end - start, std::max(1., cellWidth - 2 * pad), align);
                        run->origin = QPointF(x + pad, top + 5);
                        h = std::max(h, run->height + 10);
                        out.runs.push_back(std::move(run));
                        x += cellWidth;
                        if (i + 1 < b.cells.size()) {
                                out.dividers.append(x);
                        }
                }
        } else {
                const bool center = b.kind == Kind::Formula || b.alignment == Alignment::Center;
                const auto align = center                          ? Qt::AlignHCenter :
                                   b.alignment == Alignment::Right ? Qt::AlignRight :
                                                                     Qt::AlignLeft;
                auto run = shape(b, 0, b.text.size(), w, align);
                run->origin = QPointF(left, top);
                h = run->height;
                if (b.kind == Kind::Heading && b.level == 1) {
                        h += 12;
                }
                out.runs.push_back(std::move(run));
        }
        out.box = QRectF(boxLeft, top, boxWidth, qCeil(h));
        out.height = std::max(1, top + qCeil(h) + bottom);
        if (out.code) {
                out.code->offset = std::min(out.code->offset, out.maxOffset());
        }
}

void LayoutEngine::setDocument(const MarkdownDocument *doc) {
        document = doc;
        ++generation;
        syntax.clear();
        uncolored.clear();
        images.reset();
        imageBlocks.clear();
        codes.clear();
        codeLines.clear();
        formulas.clear();
        resetHeights();
}

void LayoutEngine::resetHeights() {
        cache.clear();
        heights.clear();
        if (document) {
                heights.reserve(model().count());
                for (const Block &b : model().blocks) {
                        const int chars = std::max(10, (width - b.indent * D::Indent) / 10);
                        int h;
                        switch (b.kind) {
                        case Kind::Code:
                                h = D::CodeHeader + b.codeLines * D::CodeLine + D::CodeFooter +
                                    (b.indent ? 7 : 15);
                                break;
                        case Kind::Heading:
                                h = b.level == 1 ? 96 : 65;
                                break;
                        case Kind::Image:
                                h = D::ImagePlaceholder + 15;
                                break;
                        case Kind::Formula:
                                h = 56;
                                break;
                        case Kind::TableRow:
                                h = 40;
                                break;
                        case Kind::Rule:
                                h = 31;
                                break;
                        default:
                                h = D::BodyLine * (1 + b.text.size() / chars) + (b.indent ? 7 : 15);
                        }
                        heights.push_back(h);
                }
        }
        index.build(heights);
}

int LayoutEngine::setViewportWidth(int viewportWidth, int top) {
        const int newWidth = std::clamp(viewportWidth - (viewportWidth < 540 ? 30 : 2 * D::Margin),
                                        224, D::MaxWidth);
        margin = std::max(0, (viewportWidth - newWidth) / 2);
        if (width == newWidth) {
                return top;
        }
        const int anchor = findBlockAt(top);
        const int offset = anchor < 0 ? 0 : top - y(anchor);
        width = newWidth;
        resetHeights();
        return anchor < 0 ? top : y(anchor) + std::min(offset, heights[anchor] - 1);
}

int LayoutEngine::y(int id) const {
        return D::Top + index.prefix(id);
}
int LayoutEngine::documentHeight() const {
        return y(heights.size()) + D::Bottom;
}
int LayoutEngine::findBlockAt(int y) const {
        return index.at(y - D::Top);
}

void LayoutEngine::invalidateImage(const QString &path) {
        const auto it = imageBlocks.constFind(path);
        if (it != imageBlocks.cend()) {
                for (int id : *it) {
                        cache.remove(id);
                }
        }
}

BlockLayout &LayoutEngine::layout(int id) {
        if (auto *cached = cache.object(id)) {
                return *cached;
        }
        auto *out = new BlockLayout;
        measure(id, *out);
        if (out->height != heights[id]) {
                index.add(id, out->height - heights[id]);
                heights[id] = out->height;
        }
        cache.insert(id, out);
        return *out;
}

int LayoutEngine::layoutVisibleRange(int top, int viewportHeight) {
        const int first = findBlockAt(top);
        if (first < 0) {
                return 0;
        }
        const int offset = top - y(first);
        const bool bottom = top > 0 && top + viewportHeight >= documentHeight();
        // Measure a small buffer in both directions and keep the same first
        // visible block stationary even when earlier estimates are corrected.
        int space = viewportHeight / 2;
        for (int i = first - 1; i >= 0 && space > 0; --i) {
                space -= layout(i).height;
        }
        const int actual = layout(first).height;
        const int firstY = y(first);
        top = firstY + std::min(offset, actual - 1);
        const int end = top + viewportHeight + (viewportHeight + 1) / 2;
        int next = firstY + actual;
        for (int i = first + 1; i < model().count() && next < end; ++i) {
                next += layout(i).height;
        }
        if (bottom || top + viewportHeight > documentHeight()) {
                int remaining = viewportHeight;
                for (int i = model().count() - 1; i >= 0 && remaining > 0; --i) {
                        remaining -= layout(i).height;
                }
                top = documentHeight() - viewportHeight;
        }
        return std::max(0, top);
}

LayoutEngine::Colors LayoutEngine::lineColors(int id, quint64 key) {
        const auto &block = model().blocks[id];
        if (block.target.isEmpty() || block.text.size() > 512 * 1024) {
                return {};
        }
        if (const auto *cached = syntax.object(id)) {
                return *cached;
        }
        auto store = [this, id](const Colors &colors) {
                syntax.insert(id, new Colors(colors), std::max<qsizetype>(16, colors.size()));
        };
        if (block.text.size() <= 16 * 1024) {
                auto colors = CodeHighlighter::highlight(block.text, block.target);
                store(colors);
                return colors;
        }

        // Show large fences immediately. Only run one parse at a time: on
        // repaint only the still-visible lines will request another block.
        uncolored.append(key);
        if (!highlighting) {
                highlighting = true;
                auto finish = [this, store, ticket = generation](const Colors &colors) {
                        highlighting = false;
                        if (ticket == generation) {
                                store(colors);
                        }
                        for (auto line : std::as_const(uncolored)) {
                                codeLines.remove(line);
                        }
                        uncolored.clear();
                        emit highlightingReady();
                };
                highlighter.start([this, finish, text = block.text, lang = block.target] {
                        const auto result = CodeHighlighter::highlight(text, lang);
                        QMetaObject::invokeMethod(
                            this, [finish, result] { finish(result); }, Qt::QueuedConnection);
                });
        }
        return {};
}

// Spans and syntax colors are sorted, non-overlapping UTF-16 ranges.
static auto firstOverlapping(const auto &ranges, int offset) {
        return std::partition_point(ranges.cbegin(), ranges.cend(), [offset](const auto &range) {
                return range.start + range.length <= offset;
        });
}

TextRun &LayoutEngine::codeLine(int id, int line) {
        const quint64 key = (quint64(id) << 32) | quint32(line);
        if (auto *cached = codeLines.object(key)) {
                return *cached;
        }
        const QString &text = model().blocks[id].text;
        auto &code = codes.at(id);
        const int start = code.starts[line];
        const int end = line + 1 < code.starts.size() ? code.starts[line + 1] - 1 : text.size();
        auto *run = new TextRun;
        run->start = start;
        run->length = end - start;
        run->height = D::CodeLine;
        const auto font = D::mono();
        auto &layout = run->layout;
        layout.setFont(font);
        layout.setCacheEnabled(true);
        layout.setText(text.mid(start, end - start));
        QTextOption opt;
        opt.setWrapMode(QTextOption::NoWrap);
        opt.setTabStopDistance(QFontMetricsF(font).horizontalAdvance(' ') * 4);
        layout.setTextOption(opt);
        QList<QTextLayout::FormatRange> formats;
        const auto colors = lineColors(id, key);
        auto it = firstOverlapping(colors, start);
        for (; it != colors.cend() && it->start < end; ++it) {
                QTextCharFormat fmt;
                fmt.setForeground(D::syntax(it->token));
                const int left = std::max(it->start, start);
                formats.append({ left - start, std::min(it->start + it->length, end) - left, fmt });
        }
        layout.setFormats(formats);
        layout.beginLayout();
        auto row = layout.createLine();
        if (row.isValid()) {
                row.setLineWidth(0x7fffff);
                row.setPosition({ 0, (D::CodeLine - row.height()) / 2. });
                code.width = std::max(code.width, qCeil(row.naturalTextWidth()));
        }
        layout.endLayout();
        codeLines.insert(key, run);
        return *run;
}

Hit LayoutEngine::hitTest(QPointF point) {
        Hit hit;
        const int id = findBlockAt(qFloor(point.y()));
        if (id < 0) {
                return hit;
        }
        const Block &b = model().blocks[id];
        const auto &l = layout(id);
        point -= QPointF(margin, y(id));
        hit.position = { id, 0 };
        if (point.y() > l.box.bottom()) {
                hit.position.offset = b.text.size();
        }
        if (l.code) {
                if (l.copyRect().contains(point)) {
                        hit.action = Hit::Copy;
                }
                if (l.maxOffset() && l.track().adjusted(0, -4, 0, 4).contains(point)) {
                        hit.action = Hit::Scroll;
                }
                const auto area = l.codeArea();
                const int line = std::clamp(qFloor((point.y() - area.top()) / D::CodeLine), 0,
                                            int(l.code->starts.size()) - 1);
                const auto &row = codeLine(id, line);
                hit.position.offset =
                    row.hit(point - area.topLeft() + QPointF(l.code->offset, -line * D::CodeLine));
        } else if (!l.runs.empty()) {
                const int cell =
                    std::upper_bound(l.dividers.cbegin(), l.dividers.cend(), point.x()) -
                    l.dividers.cbegin();
                const auto &run = *l.runs[cell];
                if (point.y() >= l.box.top() && point.y() <= l.box.bottom()) {
                        hit.position.offset = run.hit(point);
                }
                if (!b.spans.isEmpty()) {
                        const int at = run.hit(point, true);
                        const auto span = firstOverlapping(b.spans, at);
                        if (span != b.spans.cend() && span->start <= at) {
                                hit.link = span->link;
                        }
                }
        } else if (b.kind == Kind::Image && l.box.contains(point) && !b.spans.isEmpty()) {
                hit.link = b.spans.first().link;
        }
        return hit;
}

int LayoutEngine::reveal(Position pos) {
        auto &l = layout(pos.block);
        const int top = y(pos.block);
        if (l.code) {
                const int row = l.code->lineAt(pos.offset);
                const auto &run = codeLine(pos.block, row);
                const int x = run.layout.lineCount() ?
                                  qFloor(run.layout.lineAt(0).cursorToX(pos.offset - run.start)) :
                                  0;
                if (x < l.code->offset || x + 40 > l.code->offset + l.codeArea().width()) {
                        l.code->offset = std::clamp(x - 30, 0, l.maxOffset());
                }
                return top + l.codeArea().top() + row * D::CodeLine;
        }
        for (const auto &run : l.runs) {
                if (pos.offset > run->start + run->length) {
                        continue;
                }
                const auto line = run->layout.lineForTextPosition(run->toGlyph(pos.offset));
                if (line.isValid()) {
                        return top + run->origin.y() + line.y();
                }
        }
        return top;
}
