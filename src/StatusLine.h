#pragma once

#include <QWidget>

class QLabel;
class QToolButton;
class MarkdownView;

class StatusLine : public QWidget {
        Q_OBJECT
    public:
        explicit StatusLine(MarkdownView *view);
        void setFilePath(const QString &path);

    signals:
        void openRequested();

    protected:
        void resizeEvent(QResizeEvent *event) override;

    private:
        void fitFileName();
        void updatePosition(int block, int percent);
        MarkdownView *view;
        QToolButton *file;
        QLabel *position;
        QString title;
};
