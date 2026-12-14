#include "StatusLine.h"
#include "DesignSystem.h"
#include "MarkdownView.h"

#include <QFileInfo>
#include <QHBoxLayout>
#include <QLabel>
#include <QScrollBar>
#include <QToolButton>

StatusLine::StatusLine(MarkdownView *reader)
    : view(reader) {
        setObjectName("statusLine");
        setFixedHeight(Design::StatusHeight);
        auto *row = new QHBoxLayout(this);
        row->setContentsMargins(12, 0, 12, 0);
        row->setSpacing(0);

        file = new QToolButton;
        file->setObjectName("fileName");
        file->setFont(Design::status(true));
        file->setCursor(Qt::PointingHandCursor);
        file->setAccessibleName("打开文件  Ctrl+O");
        file->setFocusPolicy(Qt::TabFocus);
        row->addWidget(file);
        row->addStretch();

        position = new QLabel;
        position->setObjectName("position");
        position->setFont(Design::status());
        position->setToolTip("阅读进度  当前块的源文件行:列");
        row->addWidget(position);

        connect(file, &QToolButton::clicked, this, &StatusLine::openRequested);
        connect(view, &MarkdownView::positionChanged, this, &StatusLine::updatePosition);
        hide();
}

void StatusLine::setFilePath(const QString &path) {
        title = QFileInfo(path).fileName();
        file->setToolTip(path.toHtmlEscaped() + "\n打开文件  Ctrl+O");
        fitFileName();
        show();
}

void StatusLine::fitFileName() {
        const auto margins = layout()->contentsMargins();
        const int available =
            width() - margins.left() - margins.right() - position->sizeHint().width() - 20;
        auto text = file->fontMetrics().elidedText(title, Qt::ElideMiddle, qMax(0, available));
        file->setText(text.replace("&", "&&"));
}

void StatusLine::resizeEvent(QResizeEvent *event) {
        QWidget::resizeEvent(event);
        fitFileName();
}

void StatusLine::updatePosition(int block, int percent) {
        const auto *bar = view->verticalScrollBar();
        QString value = !bar->maximum()                ? "All" :
                        !bar->value()                  ? "Top" :
                        bar->value() == bar->maximum() ? "Bot" :
                                                         QString::number(percent) + '%';
        if (block >= 0) {
                const auto &b = view->document().model.blocks[block];
                value += QString(" %1:%2").arg(b.sourceLine).arg(b.sourceColumn);
        }
        if (value == position->text()) {
                return;
        }
        position->setText(value);
        fitFileName();
}
