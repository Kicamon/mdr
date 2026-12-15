#pragma once

#include <QByteArray>
#include <QHash>
#include <QString>
#include <QUrl>
#include <QVector>
#include <compare>
#include <deque>

enum class Kind : quint8 { Paragraph, Heading, Rule, Code, TableRow, Image, Formula };
enum class Alignment : quint8 { Default, Left, Center, Right };
enum Style {
        Bold = 1,
        Italic = 2,
        Strike = 4,
        Mono = 8,
        Math = 16,
        Highlight = 32,
        Superscript = 64,
        Subscript = 128,
        Underline = 256,
        Keyboard = 512
};

struct Span {
        int start, length;
        int style;
        QString link;
};

// All offsets refer to the original UTF-16 text (including TeX), not glyphs.
struct Block {
        Kind kind = Kind::Paragraph;
        Alignment alignment = Alignment::Default;
        bool continuation = false; // Virtual slice of the preceding paragraph
        bool widthPercent = false;
        int level = 0; // Heading level, or zero-based table row
        int indent = 0, quote = 0;
        int sourceLine = 1, sourceColumn = 1;
        int codeLines = 1;
        int imageWidth = 0; // Zero uses the intrinsic width
        QString marker;
        QString text;
        QString target; // Code language or image source
        QVector<Span> spans;
        QVector<int> cells; // Start of each cell in tab-separated text
        QByteArray alignments;
        QVector<int> columnWeights; // Shared by the rows of one table
};

struct Heading {
        int block, level;
        QString title, anchor;
};

struct Position {
        int block = -1;
        int offset = 0;
        auto operator<=>(const Position &) const = default;
};

struct SourceIndex {
        struct Entry {
                int line;
                Position position;
        };
        QVector<Entry> entries;
        void add(int line, Position position);
        void finish();
        Position lookup(int line) const;
};

struct DocumentModel {
        std::deque<Block> blocks;
        QVector<Heading> headings;
        QHash<QString, int> anchors;
        SourceIndex sourceIndex;
        int count() const {
                return int(blocks.size());
        }
};

class MarkdownParser {
    public:
        static DocumentModel parse(QByteArray utf8);
};

namespace LinkHandler
{
struct Target {
        QString path, fragment;
};
bool isMarkdown(const QString &path);
bool isWebImage(const QUrl &url);
Target resolve(const QString &document, const QString &href);
QString slug(const QString &title);
}

struct MarkdownDocument {
        QString path;
        DocumentModel model;
        bool offline = false;
        QString imageSource(const QString &href) const;
        bool load(const QString &filePath, QString &error);
};
