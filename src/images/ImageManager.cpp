#include "ImageManager.h"
#include "MarkdownDocument.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QNetworkAccessManager>
#include <QNetworkReply>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QTimer>
#include <QXmlStreamReader>
#include <memory>
#include <utility>
#ifdef HAVE_LIBAVIF
#include <avif/avif.h>
#endif

namespace
{
constexpr qsizetype cacheBytes = 64 * 1024 * 1024;
constexpr qint64 maxFileBytes = 32 * 1024 * 1024;
constexpr qsizetype maxSvgBytes = 4 * 1024 * 1024;
constexpr int maxDownloads = 3;
constexpr int maxRedirects = 5;
constexpr int timeoutMs = 15000;
constexpr int maxDimension = 16384;
constexpr int maxPixels = 16 * 1024 * 1024;

bool validSize(QSize size) {
        return !size.isEmpty() && size.width() <= maxDimension && size.height() <= maxDimension &&
               qint64(size.width()) * size.height() <= maxPixels;
}

// QtSvg can follow file references even when loading from memory. Only allow
// fragment references (e.g. gradients and <use> pointing into this SVG).
bool safeSvg(const QByteArray &data) {
        static const QRegularExpression externalCss(
            QStringLiteral(R"(@import|\\|url\s*\((?!\s*['"]?#))"),
            QRegularExpression::CaseInsensitiveOption);
        QXmlStreamReader xml(data);
        int depth = 0;
        int elements = 0;
        while (!xml.atEnd()) {
                xml.readNext();
                if (xml.isDTD() || xml.isProcessingInstruction() || xml.isEntityReference()) {
                        return false;
                }
                if (xml.isStartElement()) {
                        const auto name = xml.name();
                        if (++depth > 128 || ++elements > 50000 || (depth == 1 && name != u"svg") ||
                            name == u"image" || name == u"feImage" || name == u"foreignObject" ||
                            name == u"script") {
                                return false;
                        }
                        for (const auto &attr : xml.attributes()) {
                                if ((attr.name() == u"href" && !attr.value().startsWith(u'#')) ||
                                    attr.name() == u"base" || attr.value().contains(externalCss)) {
                                        return false;
                                }
                        }
                } else if (xml.isEndElement()) {
                        --depth;
                } else if (xml.isCharacters() && xml.text().contains(externalCss)) {
                        return false;
                }
        }
        return !xml.hasError();
}

QImage renderSvg(const QByteArray &data) {
        if (data.size() > maxSvgBytes || !safeSvg(data)) {
                return {};
        }
        QSvgRenderer renderer;
#if QT_VERSION >= QT_VERSION_CHECK(6, 7, 0)
        renderer.setOptions(QtSvg::Tiny12FeaturesOnly);
#endif
        if (!renderer.load(data) || !validSize(renderer.defaultSize())) {
                return {};
        }
        QImage image(renderer.defaultSize(), QImage::Format_ARGB32_Premultiplied);
        if (image.isNull()) {
                return {};
        }
        image.fill(Qt::transparent);
        QPainter painter(&image);
        renderer.render(&painter);
        return image;
}

#ifdef HAVE_LIBAVIF
QImage decodeAvif(const avifROData &input) {
        std::unique_ptr<avifDecoder, decltype(&avifDecoderDestroy)> decoder(avifDecoderCreate(),
                                                                            avifDecoderDestroy);
        if (!decoder) {
                return {};
        }
        decoder->imageSizeLimit = maxPixels;
        decoder->imageDimensionLimit = maxDimension;
        decoder->ignoreExif = AVIF_TRUE;
        decoder->ignoreXMP = AVIF_TRUE;
        if (avifDecoderSetIOMemory(decoder.get(), input.data, input.size) != AVIF_RESULT_OK ||
            avifDecoderParse(decoder.get()) != AVIF_RESULT_OK ||
            avifDecoderNextImage(decoder.get()) != AVIF_RESULT_OK) {
                return {};
        }
        const auto *source = decoder->image;
        const QSize size(int(source->width), int(source->height));
        if (!validSize(size)) {
                return {};
        }
        QImage image(size, QImage::Format_RGBA8888);
        if (image.isNull()) {
                return {};
        }
        avifRGBImage rgb;
        avifRGBImageSetDefaults(&rgb, source);
        rgb.depth = 8;
        rgb.format = AVIF_RGB_FORMAT_RGBA;
        rgb.pixels = image.bits();
        rgb.rowBytes = image.bytesPerLine();
        return avifImageYUVToRGB(source, &rgb) == AVIF_RESULT_OK ? image : QImage{};
}
#endif

// Inspect the bytes, not the URL suffix: image CDNs negotiate different formats.
QImage decodeImage(QByteArray data, bool svg = false) {
        if (data.isEmpty() || data.size() > maxFileBytes || data.startsWith("\x1f\x8b")) {
                return {};
        }
        if (svg) {
                return renderSvg(data);
        }
#ifdef HAVE_LIBAVIF
        const avifROData input{ reinterpret_cast<const uint8_t *>(data.constData()),
                                size_t(data.size()) };
        if (avifPeekCompatibleFileType(&input)) {
                return decodeAvif(input);
        }
#endif
        QBuffer buffer(&data);
        buffer.open(QIODevice::ReadOnly);
        const QByteArray format = QImageReader::imageFormat(&buffer);
        if (format.isEmpty() || format == "svg") {
                return renderSvg(data);
        }
        // Never let the image plugins fall back to an unchecked SVG decoder.
        if (format == "svgz" || format == "pdf") {
                return {};
        }
        QImageReader reader(&buffer, format);
        reader.setAutoDetectImageFormat(false);
        reader.setAutoTransform(true);
        if (!validSize(reader.size())) {
                return {};
        }
        const QImage image = reader.read();
        if (!validSize(image.size()) || image.sizeInBytes() > cacheBytes) {
                return {};
        }
        return image;
}

QImage loadImage(const QString &path) {
        if (!path.startsWith(u'/') || path.startsWith(QStringLiteral("//"))) {
                return {};
        }
        const QFileInfo info(path);
        const bool svg = info.suffix().compare(QStringLiteral("svg"), Qt::CaseInsensitive) == 0;
        const qint64 bytes = info.size();
        QFile file(path);
        if (!info.isFile() || bytes <= 0 || bytes > (svg ? maxSvgBytes : maxFileBytes) ||
            !file.open(QIODevice::ReadOnly)) {
                return {};
        }
        QByteArray data = file.read(bytes);
        return data.size() == bytes ? decodeImage(std::move(data), svg) : QImage{};
}

QByteArray acceptedFormats() {
        const auto formats = QImageReader::supportedImageFormats();
        QByteArray accept = "image/png,image/jpeg,image/gif,image/svg+xml,image/*;q=0.8";
        if (formats.contains("webp")) {
                accept.prepend("image/webp,");
        }
#ifdef HAVE_LIBAVIF
        accept.prepend("image/avif,");
#else
        if (formats.contains("avif")) {
                accept.prepend("image/avif,");
        }
#endif
        return accept;
}

QUrl redirectTarget(const QNetworkReply &reply) {
        const auto target = reply.attribute(QNetworkRequest::RedirectionTargetAttribute).toUrl();
        if (target.isEmpty()) {
                return {};
        }
        const QUrl next = reply.url().resolved(target);
        if (!LinkHandler::isWebImage(next) ||
            (reply.url().scheme() == "https" && next.scheme() == "http")) {
                return {};
        }
        return next;
}

} // namespace

ImageManager::ImageManager(QObject *parent)
    : QObject(parent)
    , cache_(cacheBytes) {
        pool_.setMaxThreadCount(2);
}

ImageManager::~ImageManager() {
        reset();
}

void ImageManager::reset() {
        ++generation_;
        queue_.clear();
        remoteQueue_.clear();
        for (auto *reply : downloads_.keys()) {
                disconnect(reply, nullptr, this, nullptr);
                reply->abort();
                reply->deleteLater();
        }
        downloads_.clear();
        entries_.clear();
        cache_.clear();
}

QImage ImageManager::request(const QString &path) {
        if (const auto *image = cache_.object(path)) {
                return *image;
        }
        auto &entry = entries_[path];
        if (entry.pending || entry.failed) {
                return {};
        }
        entry.pending = true;
        if (!path.startsWith(u'/') && LinkHandler::isWebImage(QUrl(path))) {
                remoteQueue_.enqueue(path);
        } else {
                queue_.enqueue({ path, {} });
        }
        // The first network request may load TLS and image plugins. Let the
        // viewport finish painting its placeholders before initializing them.
        QMetaObject::invokeMethod(this, &ImageManager::startNext, Qt::QueuedConnection);
        return {};
}

QSize ImageManager::size(const QString &path) const {
        return entries_.value(path).size;
}

bool ImageManager::failed(const QString &path) const {
        return entries_.value(path).failed;
}

void ImageManager::startNext() {
        // A slow server must not occupy a worker needed by local files.
        while (!queue_.isEmpty() && active_ < pool_.maxThreadCount()) {
                ++active_;
                decode(queue_.dequeue());
        }
        // Bound queued response bodies when decoding is slower than downloading.
        while (queue_.isEmpty() && !remoteQueue_.isEmpty() && downloads_.size() < maxDownloads) {
                const QString path = remoteQueue_.dequeue();
                download(path, QUrl(path), maxRedirects);
        }
}

void ImageManager::download(const QString &path, const QUrl &url, int redirectsLeft) {
        if (!network_) {
                network_ = new QNetworkAccessManager(this);
        }
        static const QByteArray accept = acceptedFormats();
        QNetworkRequest request(url);
        request.setRawHeader("Accept", accept);
        request.setAttribute(QNetworkRequest::CookieLoadControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::CookieSaveControlAttribute, QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::AuthenticationReuseAttribute,
                             QNetworkRequest::Manual);
        request.setAttribute(QNetworkRequest::RedirectPolicyAttribute,
                             QNetworkRequest::ManualRedirectPolicy);
        auto *reply = network_->get(request);
        downloads_.insert(reply, {});
        reply->setReadBufferSize(128 * 1024);
        QTimer::singleShot(timeoutMs, reply, &QNetworkReply::abort);
        connect(reply, &QNetworkReply::metaDataChanged, this, [reply] {
                if (reply->header(QNetworkRequest::ContentLengthHeader).toLongLong() >
                    maxFileBytes) {
                        reply->abort();
                }
        });
        connect(reply, &QNetworkReply::readyRead, this, [this, reply] {
                // Chunked and compressed responses may not advertise their decoded size.
                auto &data = downloads_[reply];
                const qint64 available = reply->bytesAvailable();
                if (available > maxFileBytes - data.size()) {
                        reply->abort();
                        return;
                }
                data += reply->read(available);
        });
        connect(reply, &QNetworkReply::finished, this, [this, reply, path, redirectsLeft] {
                reply->deleteLater();
                auto data = downloads_.take(reply);
                const int status =
                    reply->attribute(QNetworkRequest::HttpStatusCodeAttribute).toInt();
                const bool success = reply->error() == QNetworkReply::NoError;
                if (success && status >= 300 && status < 400 && redirectsLeft > 0) {
                        const QUrl next = redirectTarget(*reply);
                        if (!next.isEmpty()) {
                                download(path, next, redirectsLeft - 1);
                                return;
                        }
                }
                if (success && status == 200 && !data.isEmpty() && data.size() <= maxFileBytes) {
                        queue_.enqueue({ path, std::move(data) });
                        startNext();
                        return;
                }
                startNext();
                complete(path, {}, {});
        });
}

void ImageManager::decode(DecodeJob job) {
        pool_.start([this, job = std::move(job), generation = generation_]() mutable {
                QImage image = job.data.isEmpty() ? loadImage(job.path) :
                                                    decodeImage(std::move(job.data));
                const QSize original = image.size();
                // Keep adjacent large photos resident together rather than causing an
                // eviction/decode loop every time the viewport straddles two images.
                constexpr int maxSide = 1800;
                if (image.sizeInBytes() > cacheBytes / 8 &&
                    qMax(original.width(), original.height()) > maxSide) {
                        image = image.scaled(maxSide, maxSide, Qt::KeepAspectRatio,
                                             Qt::SmoothTransformation);
                }
                QMetaObject::invokeMethod(
                    this,
                    [this, path = job.path, generation, image, original] {
                            --active_;
                            startNext();
                            if (generation == generation_) {
                                    complete(path, image, original);
                            }
                    },
                    Qt::QueuedConnection);
        });
}

void ImageManager::complete(const QString &path, const QImage &image, QSize original) {
        auto &entry = entries_[path];
        entry.pending = false;
        entry.failed = image.isNull();
        if (!entry.failed) {
                entry.size = original;
                cache_.insert(path, new QImage(image), qMax<qsizetype>(4096, image.sizeInBytes()));
        }
        emit ready(path);
}
