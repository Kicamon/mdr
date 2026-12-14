#include "MarkdownDocument.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QUrl>

bool LinkHandler::isMarkdown(const QString &path) {
        static const QStringList suffixes{ "md", "markdown", "mdown", "mkdn", "mkd" };
        return suffixes.contains(QFileInfo(path).suffix().toLower());
}

LinkHandler::Target LinkHandler::resolve(const QString &document, const QString &href) {
        const QUrl url(href);
        if (href.isEmpty() || !url.isValid() || !url.authority().isEmpty() ||
            (!url.scheme().isEmpty() && !url.isLocalFile()) || url.hasQuery()) {
                return {};
        }

        QString path = url.path(QUrl::FullyDecoded);
        if (path.contains(QChar::Null) || path.startsWith("//") || path.contains('\\')) {
                return {};
        }
        if (path.isEmpty()) {
                if (!url.hasFragment()) {
                        return {};
                }
                path = document;
        }
        return { QDir::cleanPath(QFileInfo(document).dir().absoluteFilePath(path)),
                 url.fragment(QUrl::FullyDecoded) };
}

QString LinkHandler::slug(const QString &title) {
        QString result;
        for (QChar c : title.simplified().toLower()) {
                if (c.isSpace()) {
                        result += '-';
                } else if (c.isLetterOrNumber() || c.isMark() || c == '-' || c == '_') {
                        result += c;
                }
        }
        return result;
}

bool MarkdownDocument::load(const QString &filePath, QString &error) {
        QFileInfo info(filePath);
        if (!LinkHandler::isMarkdown(filePath) || !info.isFile()) {
                error = "请选择本地 Markdown 文件。";
                return false;
        }
        QFile file(filePath);
        if (!file.open(QIODevice::ReadOnly)) {
                error = file.errorString();
                return false;
        }
        const QByteArray data = file.readAll();
        if (file.error() != QFileDevice::NoError) {
                error = file.errorString();
                return false;
        }
        model = MarkdownParser::parse(data);
        path = info.absoluteFilePath();
        error.clear();
        return true;
}
