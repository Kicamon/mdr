#pragma once

#include "RenderEngine.h"
#include <QAbstractScrollArea>
#include <QTimer>

class MarkdownView : public QAbstractScrollArea {
        Q_OBJECT
    public:
        explicit MarkdownView(QWidget *parent = nullptr);
        void setDocument(std::shared_ptr<const MarkdownDocument> doc,
                         bool preservePosition = false);
        const MarkdownDocument &document() const {
                return *doc;
        }
        void scrollToBlock(int id);
        void scrollToSourceLine(int line);
        void find(const QString &query, bool reveal = true);
        void nextMatch(bool backwards = false);
        QString selectedText() const;

    signals:
        void linkActivated(const QString &href);
        void positionChanged(int block, int percent);
        void matchesChanged(int current, int count);

    protected:
        void paintEvent(QPaintEvent *) override;
        void resizeEvent(QResizeEvent *) override;
        void scrollContentsBy(int, int) override;
        void mousePressEvent(QMouseEvent *) override;
        void mouseReleaseEvent(QMouseEvent *) override;
        void mouseDoubleClickEvent(QMouseEvent *) override;
        void mouseMoveEvent(QMouseEvent *) override;
        void wheelEvent(QWheelEvent *) override;
        void keyPressEvent(QKeyEvent *) override;

    private:
        void adjustBar(int top);
        void revealPosition(Position position);
        void showMatch(bool reveal = true);
        Hit hit(QPointF point);
        void moveThumb(qreal x);
        void extendSelection();
        std::shared_ptr<const MarkdownDocument> doc;
        LayoutEngine engine;
        ReadingState state;
        std::vector<Position> matches;
        int current = -1;
        bool selecting = false;
        QString pressedLink;
        QPointF pointer;
        int scrollBlock = -1;
        qreal thumbGrab = 0;
        QTimer copyFeedback, autoScroll;
};
