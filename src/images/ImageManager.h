#pragma once

#include <QByteArray>
#include <QCache>
#include <QHash>
#include <QImage>
#include <QObject>
#include <QQueue>
#include <QThreadPool>
#include <QUrl>

class QNetworkAccessManager;
class QNetworkReply;

class ImageManager : public QObject {
        Q_OBJECT

    public:
        explicit ImageManager(QObject *parent = nullptr);
        ~ImageManager() override;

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

        struct DecodeJob {
                QString path;
                QByteArray data;
        };

        void startNext();
        void download(const QString &path, const QUrl &url, int redirectsLeft);
        void decode(DecodeJob job);
        void complete(const QString &path, const QImage &image, QSize original);

        QCache<QString, QImage> cache_;
        QHash<QString, Entry> entries_;
        QQueue<DecodeJob> queue_;
        QQueue<QString> remoteQueue_;
        QNetworkAccessManager *network_ = nullptr;
        QHash<QNetworkReply *, QByteArray> downloads_;
        quint64 generation_ = 0;
        int active_ = 0;
        // Destroyed first: joins workers before QObject drops queued callbacks.
        QThreadPool pool_;
};
