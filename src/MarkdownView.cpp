#include "MarkdownView.h"

#include <QApplication>
#include <QClipboard>
#include <QMouseEvent>
#include <QPainter>
#include <QPaintEvent>
#include <QScrollBar>
#include <QToolTip>
#include <algorithm>
#include <cmath>

MarkdownView::MarkdownView(QWidget *parent)
    : QAbstractScrollArea(parent) {
        setFrameShape(QFrame::NoFrame);
        setFocusPolicy(Qt::StrongFocus);
        setVerticalScrollBarPolicy(Qt::ScrollBarAlwaysOn);
        setHorizontalScrollBarPolicy(Qt::ScrollBarAlwaysOff);
        verticalScrollBar()->setSingleStep(34);
        viewport()->setAttribute(Qt::WA_OpaquePaintEvent);
        viewport()->setMouseTracking(true);
        copyFeedback.setSingleShot(true);
        connect(&copyFeedback, &QTimer::timeout, this, [this] {
                state.copied = -1;
                viewport()->update();
        });
        autoScroll.setInterval(25);
        connect(&autoScroll, &QTimer::timeout, this, &MarkdownView::extendSelection);
        connect(&engine, &LayoutEngine::highlightingReady, viewport(),
                qOverload<>(&QWidget::update));
        connect(&engine.images, &ImageManager::ready, this, [this](const QString &path) {
                engine.invalidateImage(path);
                viewport()->update();
        });
        setDocument(std::make_shared<MarkdownDocument>());
}

void MarkdownView::setDocument(std::shared_ptr<const MarkdownDocument> value,
                               bool preservePosition) {
        Position anchor;
        int inset = 0;
        const int top = verticalScrollBar()->value();
        if (preservePosition && top > 0) {
                const int id = engine.findBlockAt(top);
                if (id >= 0) {
                        // Keep the first visible source block and its pixel offset, not
                        // a percentage based on the old document's estimated height.
                        const int line = doc->model.blocks[id].sourceLine;
                        const auto &model = value->model;
                        anchor = id < model.count() && model.blocks[id].sourceLine == line ?
                                     Position{ id, 0 } :
                                     model.sourceIndex.lookup(line);
                        inset = top - engine.y(id);
                }
        }
        autoScroll.stop();
        copyFeedback.stop();
        selecting = false;
        scrollBlock = -1;
        pressedLink.clear();
        state = {};
        doc = std::move(value);
        engine.setDocument(doc.get());
        engine.setViewportWidth(viewport()->width(), 0);
        int restored = 0;
        if (anchor.block >= 0) {
                engine.layoutVisibleRange(engine.y(anchor.block), viewport()->height());
                const int height = engine.layout(anchor.block).height;
                const int start = engine.y(anchor.block);
                const int y = anchor.offset ? engine.reveal(anchor) : start;
                restored = std::min(y + inset, start + height - 1);
        }
        adjustBar(restored);
        viewport()->update();
}

void MarkdownView::adjustBar(int top) {
        paintedTop = -1;
        auto *bar = verticalScrollBar();
        const QSignalBlocker blocker(bar);
        bar->setRange(0, std::max(0, engine.documentHeight() - viewport()->height()));
        bar->setPageStep(viewport()->height());
        bar->setValue(top);
}

void MarkdownView::scrollToBlock(int id) {
        if (id < 0 || id >= doc->model.count()) {
                return;
        }
        if (id) {
                engine.layout(id - 1);
        }
        engine.layout(id);
        adjustBar(id ? engine.y(id) - 12 : 0);
        viewport()->update();
}

void MarkdownView::scrollToSourceLine(int line) {
        const Position position = doc->model.sourceIndex.lookup(line);
        if (position.block >= 0) {
                revealPosition(position);
        }
}

void MarkdownView::revealPosition(Position position) {
        // Measure the context above the target before computing its final Y.
        const int height = viewport()->height();
        engine.layoutVisibleRange(engine.y(position.block), height);
        adjustBar(engine.reveal(position) - height / 3);
        viewport()->update();
}

void MarkdownView::paintEvent(QPaintEvent *event) {
        auto *bar = verticalScrollBar();
        adjustBar(engine.layoutVisibleRange(bar->value(), viewport()->height()));
        const int top = bar->value();
        paintedTop = top;
        const auto dirty = doc->model.count() ? event->rect() : viewport()->rect();
        QPainter painter(viewport());
        painter.translate(0, dirty.top());
        RenderEngine::paint(painter, { 0, top + dirty.top(), viewport()->width(), dirty.height() },
                            engine, state);
        const int percent = bar->maximum() ? qRound(100. * top / bar->maximum()) : 0;
        emit positionChanged(engine.findBlockAt(top + 16), percent);
}

void MarkdownView::resizeEvent(QResizeEvent *event) {
        QAbstractScrollArea::resizeEvent(event);
        adjustBar(engine.setViewportWidth(viewport()->width(), verticalScrollBar()->value()));
}

void MarkdownView::scrollContentsBy(int, int) {
        // Height corrections update the bar with signals blocked, so use the
        // last painted origin, not QAbstractScrollArea's accumulated delta.
        auto *bar = verticalScrollBar();
        const int dy = paintedTop - bar->value();
        const qreal pixels = dy * viewport()->devicePixelRatioF();
        if (paintedTop >= 0 && std::abs(dy) <= viewport()->height() / 2 &&
            bar->value() != bar->maximum() && pixels == std::round(pixels)) {
                viewport()->scroll(0, dy);
        } else {
                viewport()->update();
        }
        paintedTop = -1;
}

void MarkdownView::find(const QString &query, bool reveal) {
        state.matches.clear();
        state.matchLength = query.size();
        if (query.isEmpty()) {
                state.matches.shrink_to_fit();
        } else {
                for (int i = 0; i < doc->model.count(); ++i) {
                        const auto &s = doc->model.blocks[i].text;
                        int pos = 0;
                        while ((pos = s.indexOf(query, pos, Qt::CaseInsensitive)) >= 0) {
                                state.matches.push_back({ i, pos });
                                pos += query.size();
                        }
                }
        }
        state.current = state.matches.empty() ? -1 : 0;
        showMatch(reveal);
}

void MarkdownView::nextMatch(bool backwards) {
        if (state.matches.empty()) {
                return;
        }
        const int count = state.matches.size();
        state.current = (state.current + (backwards ? count - 1 : 1)) % count;
        showMatch();
}

void MarkdownView::showMatch(bool reveal) {
        if (reveal && state.current >= 0) {
                revealPosition(state.matches[state.current]);
        }
        emit matchesChanged(state.current + 1, state.matches.size());
        viewport()->update();
}

QString MarkdownView::selectedText() const {
        const auto [first, last] = std::minmax(state.anchor, state.caret);
        if (first.block < 0 || first == last) {
                return {};
        }
        QString result;
        for (int i = first.block; i <= last.block; ++i) {
                const auto &s = doc->model.blocks[i].text;
                const int start = i == first.block ? first.offset : 0;
                const int end = i == last.block ? last.offset : s.size();
                if (i > first.block && !doc->model.blocks[i].continuation) {
                        result += '\n';
                }
                result += QStringView(s).sliced(start, end - start);
        }
        return result;
}

Hit MarkdownView::hit(QPointF point) {
        return engine.hitTest(point + QPointF(0, verticalScrollBar()->value()));
}

void MarkdownView::moveThumb(qreal x) {
        auto &l = engine.layout(scrollBlock);
        const auto track = l.track();
        const qreal distance = track.width() - l.thumb().width();
        if (distance <= 0) {
                return;
        }
        const qreal ratio = (x - engine.left() - thumbGrab - track.left()) / distance;
        l.code->offset = qRound(std::clamp(ratio, 0., 1.) * l.maxOffset());
        viewport()->update();
}

void MarkdownView::mousePressEvent(QMouseEvent *event) {
        if (event->button() != Qt::LeftButton) {
                return;
        }
        setFocus();
        const auto h = hit(event->position());
        const int id = h.position.block;
        if (id < 0) {
                return;
        }
        if (h.action == Hit::Copy) {
                QApplication::clipboard()->setText(doc->model.blocks[id].text);
                state.copied = id;
                copyFeedback.start(1400);
        } else if (h.action == Hit::Scroll) {
                scrollBlock = id;
                const auto thumb = engine.layout(id).thumb();
                thumbGrab = event->position().x() - engine.left() - thumb.left();
                if (thumbGrab < 0 || thumbGrab > thumb.width()) {
                        thumbGrab = thumb.width() / 2;
                }
                moveThumb(event->position().x());
        } else {
                selecting = true;
                pressedLink = h.link;
                state.anchor = state.caret = h.position;
        }
        viewport()->update();
}

void MarkdownView::extendSelection() {
        const int dy =
            qRound(pointer.y() - std::clamp(pointer.y(), 0., qreal(viewport()->height())));
        if (dy) {
                auto *bar = verticalScrollBar();
                bar->setValue(bar->value() + std::clamp(dy, -60, 60));
                if (!autoScroll.isActive()) {
                        autoScroll.start();
                }
        } else {
                autoScroll.stop();
        }
        state.caret = hit(pointer).position;
        viewport()->update();
}

void MarkdownView::mouseMoveEvent(QMouseEvent *event) {
        pointer = event->position();
        if (scrollBlock >= 0) {
                moveThumb(pointer.x());
        } else if (selecting) {
                extendSelection();
        } else {
                const auto h = hit(pointer);
                const bool clickable =
                    h.action != Hit::Text ||
                    (!h.link.isEmpty() &&
                     LinkHandler::isMarkdown(LinkHandler::resolve(doc->path, h.link).path));
                viewport()->setCursor(clickable ? Qt::PointingHandCursor : Qt::IBeamCursor);
                QString tip = h.link.toHtmlEscaped();
                if (h.link.startsWith("#fn-")) {
                        const int target = doc->model.anchors.value(h.link.mid(1), -1);
                        if (target >= 0) {
                                auto text = doc->model.blocks[target].text;
                                if (text.endsWith("  ↩")) {
                                        text.chop(3);
                                }
                                tip = text.left(400).toHtmlEscaped();
                        }
                }
                if (tip != viewport()->toolTip()) {
                        QToolTip::hideText();
                        viewport()->setToolTip(tip);
                }
        }
}

void MarkdownView::mouseReleaseEvent(QMouseEvent *event) {
        if (event->button() != Qt::LeftButton) {
                return;
        }
        autoScroll.stop();
        scrollBlock = -1;
        if (!selecting) {
                return;
        }
        selecting = false;
        const auto h = hit(event->position());
        state.caret = h.position;
        viewport()->update();
        if (!pressedLink.isEmpty() && state.anchor == state.caret && pressedLink == h.link) {
                emit linkActivated(h.link);
        }
}

void MarkdownView::mouseDoubleClickEvent(QMouseEvent *event) {
        if (event->button() != Qt::LeftButton) {
                return;
        }
        const Position at = hit(event->position()).position;
        if (at.block < 0) {
                return;
        }
        const auto &s = doc->model.blocks[at.block].text;
        state.anchor = state.caret = at;
        auto word = [](QChar c) { return c.isLetterOrNumber() || c == '_'; };
        while (state.anchor.offset > 0 && word(s[state.anchor.offset - 1])) {
                --state.anchor.offset;
        }
        while (state.caret.offset < s.size() && word(s[state.caret.offset])) {
                ++state.caret.offset;
        }
        viewport()->update();
}

void MarkdownView::wheelEvent(QWheelEvent *event) {
        const QPoint delta = event->pixelDelta().isNull() ? event->angleDelta() :
                                                            event->pixelDelta();
        if (delta.x() || (event->modifiers() & Qt::ShiftModifier)) {
                const int id =
                    engine.findBlockAt(verticalScrollBar()->value() + event->position().y());
                if (id >= 0) {
                        auto &l = engine.layout(id);
                        if (l.code && l.maxOffset()) {
                                const int d = delta.x() ? delta.x() : delta.y();
                                l.code->offset = std::clamp(l.code->offset - d, 0, l.maxOffset());
                                viewport()->update();
                                event->accept();
                                return;
                        }
                }
        }
        QAbstractScrollArea::wheelEvent(event);
}

void MarkdownView::keyPressEvent(QKeyEvent *event) {
        if (event->matches(QKeySequence::Copy)) {
                if (state.anchor != state.caret) {
                        QApplication::clipboard()->setText(selectedText());
                }
        } else if (event->matches(QKeySequence::SelectAll) && doc->model.count()) {
                state.anchor = { 0, 0 };
                state.caret = { doc->model.count() - 1, int(doc->model.blocks.back().text.size()) };
                viewport()->update();
        } else if (event->key() == Qt::Key_Home || event->key() == Qt::Key_End) {
                auto *bar = verticalScrollBar();
                bar->setValue(event->key() == Qt::Key_Home ? 0 : bar->maximum());
        } else if (event->key() == Qt::Key_Space) {
                auto *bar = verticalScrollBar();
                bar->setValue(bar->value() +
                              (event->modifiers() & Qt::ShiftModifier ? -1 : 1) * bar->pageStep());
        } else {
                QAbstractScrollArea::keyPressEvent(event);
        }
}
