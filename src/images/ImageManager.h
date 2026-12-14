#pragma once

#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QQueue>
#include <QThreadPool>

class ImageManager : public QObject {
        Q_OBJECT

    public:
        explicit ImageManager(QObject *parent = nullptr);

        void reset();
        QImage request(const QString &path);
        QSize size(const QString &path) const;
        bool failed(const QString &path) const;

    signals:
        void ready(const QString &path);

    private:
        struct Entry {
                QSize size;
                bool pending = false;
                bool failed = false;
        };

        void startNext();

        QCache<QString, QImage> cache_;
        QHash<QString, Entry> entries_;
        QQueue<QString> queue_;
        quint64 generation_ = 0;
        int active_ = 0;
        // Destroyed first: joins workers before QObject drops queued callbacks.
        QThreadPool pool_;
};
