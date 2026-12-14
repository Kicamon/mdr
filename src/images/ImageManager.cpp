#include "ImageManager.h"

#include <QBuffer>
#include <QFile>
#include <QFileInfo>
#include <QImageReader>
#include <QPainter>
#include <QRegularExpression>
#include <QSvgRenderer>
#include <QXmlStreamReader>

namespace
{
constexpr qsizetype cacheBytes = 64 * 1024 * 1024;
constexpr qint64 maxFileBytes = 32 * 1024 * 1024;
constexpr qsizetype maxSvgBytes = 4 * 1024 * 1024;

bool validSize(QSize size) {
        return !size.isEmpty() && size.width() <= 16384 && size.height() <= 16384 &&
               qint64(size.width()) * size.height() <= 16 * 1024 * 1024;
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
                            name == u"image" || name == u"feImage" || name == u"foreignObject") {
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
        if (data.size() != bytes || data.startsWith("\x1f\x8b")) {
                return {};
        }
        if (svg) {
                return renderSvg(data);
        }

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
} // namespace

ImageManager::ImageManager(QObject *parent)
    : QObject(parent)
    , cache_(cacheBytes) {
        pool_.setMaxThreadCount(2);
}

void ImageManager::reset() {
        ++generation_;
        queue_.clear();
        entries_.clear();
        cache_.clear();
}

QImage ImageManager::request(const QString &path) {
        if (const auto *image = cache_.object(path)) {
                return *image;
        }
        auto &entry = entries_[path];
        if (!entry.pending && !entry.failed) {
                entry.pending = true;
                queue_.enqueue(path);
                startNext();
        }
        return {};
}

QSize ImageManager::size(const QString &path) const {
        return entries_.value(path).size;
}

bool ImageManager::failed(const QString &path) const {
        return entries_.value(path).failed;
}

void ImageManager::startNext() {
        // Count decoded images waiting for the GUI too, including after reset().
        if (queue_.isEmpty() || active_ >= pool_.maxThreadCount()) {
                return;
        }
        ++active_;
        pool_.start([this, path = queue_.dequeue(), generation = generation_] {
                QImage image = loadImage(path);
                const QSize original = image.size();
                // Keep adjacent large photos resident together rather than causing an
                // eviction/decode loop every time the viewport straddles two images.
                if (image.sizeInBytes() > cacheBytes / 8) {
                        image =
                            image.scaled(1800, 1800, Qt::KeepAspectRatio, Qt::SmoothTransformation);
                }
                QMetaObject::invokeMethod(
                    this,
                    [this, path, generation, image, original] {
                            --active_;
                            startNext();
                            if (generation != generation_) {
                                    return;
                            }
                            auto &entry = entries_[path];
                            entry.pending = false;
                            entry.failed = image.isNull();
                            if (!entry.failed) {
                                    entry.size = original;
                                    cache_.insert(path, new QImage(image),
                                                  qMax<qsizetype>(4096, image.sizeInBytes()));
                            }
                            emit ready(path);
                    },
                    Qt::QueuedConnection);
        });
}
