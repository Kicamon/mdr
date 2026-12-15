#include "RenderEngine.h"
#include "DesignSystem.h"

#include <QPainter>
#include <algorithm>

namespace D = Design;

namespace
{
void drawRun(QPainter &p, const TextRun &run, int id, const ReadingState &state) {
        QList<QTextLayout::FormatRange> marks;
        auto mark = [&](int from, int to, const QColor &color, bool active = false) {
                const auto start = run.toGlyph(std::max(from, run.start));
                const auto end = run.toGlyph(std::min(to, run.start + run.length), true);
                if (start >= end) {
                        return;
                }
                QTextCharFormat format;
                format.setBackground(color);
                if (active && run.objects.isEmpty()) {
                        format.setForeground(D::Paper);
                }
                marks.append({ start, end - start, format });
        };
        if (!state.matches.empty()) {
                const auto &hits = state.matches;
                const Position first{ id, run.start - state.matchLength + 1 };
                auto it = std::lower_bound(hits.begin(), hits.end(), first);
                for (; it != hits.end() && it->block == id && it->offset < run.start + run.length;
                     ++it) {
                        const bool active = it - hits.begin() == state.current;
                        mark(it->offset, it->offset + state.matchLength,
                             active ? (run.objects.isEmpty() ? D::Search : D::Selected) : D::Match,
                             active);
                }
        }
        const auto [first, last] = std::minmax(state.anchor, state.caret);
        if (id >= first.block && id <= last.block && first != last) {
                mark(first.block == id ? first.offset : 0,
                     last.block == id ? last.offset : run.start + run.length, D::Selected);
        }
        run.layout.draw(&p, run.origin, marks);
        for (const auto &obj : run.objects) {
                const QRectF rect = obj.rect.translated(run.origin);
                if (obj.highlighted) {
                        p.fillRect(rect, D::Mark);
                }
                // A tall fraction extends beyond the reserved glyph's text line.
                // Highlight the whole object, even for a match inside its TeX.
                for (const auto &mark : marks) {
                        if (obj.glyph < mark.start || obj.glyph >= mark.start + mark.length) {
                                continue;
                        }
                        p.fillRect(rect, mark.format.background());
                        if (mark.format.background().color() == D::Selected) {
                                break;
                        }
                }
                p.drawImage(rect, obj.formula.image);
        }
}

void drawCode(QPainter &p, LayoutEngine &engine, int id, const BlockLayout &l,
              const ReadingState &state, int top, int bottom) {
        const auto &b = engine.model().blocks[id];
        auto &code = *l.code;
        const auto area = l.codeArea();
        p.setPen(Qt::NoPen);
        p.setBrush(D::Surface);
        p.drawRoundedRect(l.box, 7, 7);
        if (top < area.top()) {
                p.setPen(D::Dim);
                p.setFont(D::mono(D::SmallSize));
                const auto title = l.box.adjusted(14, 0, -84, 0);
                p.drawText(QRectF(title.left(), title.top(), title.width(), D::CodeHeader),
                           Qt::AlignLeft | Qt::AlignVCenter,
                           p.fontMetrics().elidedText(b.target, Qt::ElideRight, title.width()));
                p.setFont(D::ui(D::SmallSize));
                p.setPen(state.copied == id ? D::Checked : D::Link);
                p.drawText(l.copyRect(), Qt::AlignCenter,
                           state.copied == id ? "已复制" : "复制代码");
        }
        p.fillRect(QRectF(l.box.left() + code.gutter, area.top(), 1, area.height()), D::Border);
        p.setFont(D::mono(D::SmallSize));
        const int first = std::max(0, qFloor((top - area.top()) / D::CodeLine));
        const int last =
            std::min(int(code.starts.size()), qCeil((bottom - area.top()) / D::CodeLine));
        for (int i = first; i < last; ++i) {
                const qreal lineY = area.top() + i * D::CodeLine;
                p.setPen(D::Dim);
                p.drawText(QRectF(l.box.left(), lineY, code.gutter - 10, D::CodeLine),
                           Qt::AlignVCenter | Qt::AlignRight, QString::number(i + 1));
                p.save();
                p.setClipRect(area, Qt::IntersectClip);
                p.translate(area.left() - code.offset, lineY);
                p.setPen(D::Code);
                drawRun(p, engine.codeLine(id, i), id, state);
                p.restore();
        }
        if (bottom > area.bottom() && l.maxOffset()) {
                p.setPen(Qt::NoPen);
                p.setBrush(D::Border);
                p.drawRoundedRect(l.track(), 3, 3);
                p.setBrush(D::Rule);
                p.drawRoundedRect(l.thumb(), 3, 3);
        }
}

void drawImage(QPainter &p, ImageManager &images, const BlockLayout &l, const Block &b) {
        const QImage image = l.imagePath.isEmpty() ? QImage{} : images.request(l.imagePath);
        if (!image.isNull()) {
                QSizeF size = image.size();
                size.scale(l.box.size(), Qt::KeepAspectRatio);
                QRectF rect(QPointF(), size);
                rect.moveCenter(l.box.center());
                p.drawImage(rect, image);
                return;
        }
        p.fillRect(l.box, D::Surface);
        p.setPen(D::Dim);
        p.setFont(D::ui(D::OutlineSize));
        QString message;
        if (l.imagePath.isEmpty()) {
                message = LinkHandler::isWebImage(QUrl(b.target)) ? "离线模式，未加载图片" :
                                                                    "不支持的图片地址";
        } else {
                message = images.failed(l.imagePath) ? "图片加载失败" : "正在载入图片…";
        }
        if (!b.text.isEmpty()) {
                message += "  ·  " + b.text;
        }
        p.drawText(l.box, Qt::AlignCenter,
                   p.fontMetrics().elidedText(message, Qt::ElideMiddle, l.box.width() - 24));
}
} // namespace

void RenderEngine::paint(QPainter &p, const QRect &viewport, LayoutEngine &engine,
                         const ReadingState &state) {
        p.fillRect(QRect(QPoint(), viewport.size()), D::Paper);
        p.setRenderHints(QPainter::Antialiasing | QPainter::TextAntialiasing |
                         QPainter::SmoothPixmapTransform);
        const int first = engine.findBlockAt(viewport.top());
        if (first < 0) {
                p.setPen(D::Muted);
                p.setFont(D::ui());
                p.drawText(QRect(QPoint(), viewport.size()), Qt::AlignCenter,
                           engine.hasFile() ? "文档为空" : "拖入 Markdown 文件，或按 Ctrl+O 打开");
                return;
        }
        const auto &model = engine.model();
        int y = engine.y(first);
        for (int id = first; id < model.count() && y <= viewport.bottom(); ++id) {
                const auto &b = model.blocks[id];
                const auto &l = engine.layout(id);
                const auto &box = l.box;
                p.save();
                p.translate(engine.left(), y - viewport.top());
                if (b.quote) {
                        for (int i = 0; i < b.quote && i * D::QuoteIndent < box.left(); ++i) {
                                p.fillRect(QRectF(i * D::QuoteIndent, box.top(), 4, box.height()),
                                           D::Rule);
                        }
                }
                if (b.marker == u"☐" || b.marker == u"☑") {
                        const bool checked = b.marker == u"☑";
                        p.save();
                        p.translate(box.left() - 22, box.top() + (D::BodyLine - 13) / 2.);
                        p.setPen(QPen(checked ? D::Checked : D::Dim, 1.5, Qt::SolidLine,
                                      Qt::RoundCap, Qt::RoundJoin));
                        p.drawRoundedRect(QRectF(0, 0, 13, 13), 2, 2);
                        if (checked) {
                                p.drawPolyline(QPolygonF{ { 3, 7 }, { 5.5, 10 }, { 10.5, 3.5 } });
                        }
                        p.restore();
                } else if (!b.marker.isEmpty()) {
                        p.setFont(D::body());
                        p.setPen(D::Muted);
                        p.drawText(QRectF(box.left() - 64, box.top(), 55, D::BodyLine),
                                   Qt::AlignRight | Qt::AlignVCenter, b.marker);
                }
                switch (b.kind) {
                case Kind::Code:
                        drawCode(p, engine, id, l, state, viewport.top() - y,
                                 viewport.bottom() + 1 - y);
                        break;
                case Kind::Rule:
                        p.fillRect(QRectF(box.left(), box.center().y(), box.width(), 1), D::Rule);
                        break;
                case Kind::Image:
                        drawImage(p, engine.images, l, b);
                        break;
                case Kind::TableRow:
                        if (b.level % 2 == 0) {
                                p.fillRect(box, b.level ? D::Stripe : D::Border);
                        }
                        for (qreal x : l.dividers) {
                                p.fillRect(QRectF(x, box.top(), 1, box.height()), D::Border);
                        }
                        p.fillRect(QRectF(box.left(), box.bottom() - 1, box.width(), 1), D::Border);
                        break;
                case Kind::Heading:
                        if (b.level == 1) {
                                p.fillRect(QRectF(box.left(), box.bottom() - 1, box.width(), 1),
                                           D::Rule);
                        }
                        break;
                default:
                        break;
                }
                p.setPen(b.quote ? D::Muted : D::Text);
                for (const auto &run : l.runs) {
                        drawRun(p, *run, id, state);
                }
                p.restore();
                y += l.height;
        }
}
