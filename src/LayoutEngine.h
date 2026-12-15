#pragma once

#include "MarkdownDocument.h"
#include "images/ImageManager.h"
#include "syntax/CodeHighlighter.h"
#include <QCache>
#include <QSet>
#include <QTextLayout>
#include <QThreadPool>
#include <memory>
#include <unordered_map>
#include <vector>

// A Fenwick tree over estimated/measured heights. Replacing one image or
// wrapping one paragraph does not move or visit all subsequent blocks.
class HeightIndex {
        std::vector<int> tree;

    public:
        void build(const std::vector<int> &heights);
        void add(int index, int delta);
        int prefix(int count) const;
        int at(int y) const;
};

struct FormulaImage {
        QImage image;
        QSizeF size;
        qreal baseline = 0;
};

struct InlineBox {
        int glyph, start, length;
        FormulaImage formula;
        QRectF rect;
        bool highlighted;
};

struct TextRun {
        QTextLayout layout;
        QPointF origin;
        int start = 0, length = 0;
        qreal height = 0;
        QVector<InlineBox> objects;

        int toGlyph(int offset, bool end = false) const;
        int toSource(int glyph) const;
        int hit(QPointF point, bool onCharacter = false) const;
};

struct CodeLayout {
        QVector<int> starts;
        int offset = 0, width = 0, gutter = 0;
        explicit CodeLayout(const Block &block);
        int lineAt(int offset) const;
};

struct BlockLayout {
        QRectF box;
        int height = 0;
        std::vector<std::unique_ptr<TextRun>> runs;
        QVector<qreal> dividers;
        QString imagePath;
        CodeLayout *code = nullptr;
        QRectF copyRect() const;
        QRectF codeArea() const;
        QRectF track() const;
        QRectF thumb() const;
        int maxOffset() const;
};

struct Hit {
        Position position;
        QString link;
        enum Action { Text, Copy, Scroll } action = Text;
};

class LayoutEngine : public QObject {
        Q_OBJECT
        using Colors = QVector<CodeHighlighter::Range>;
        const MarkdownDocument *document = nullptr;
        int width = 0;
        int margin = 0;
        std::vector<int> heights;
        HeightIndex index;
        QCache<int, BlockLayout> cache{ 384 };
        std::unordered_map<int, CodeLayout> codes;
        QCache<quint64, TextRun> codeLines{ 512 };
        QCache<int, Colors> syntax{ 1024 * 1024 }; // Cost in highlight ranges
        QVector<quint64> uncolored;
        QThreadPool highlighter;
        quint64 generation = 0;
        bool highlighting = false;
        QCache<QString, FormulaImage> formulas{ 16 * 1024 };
        QHash<QString, QSet<int>> imageBlocks;

        void resetHeights();
        Colors lineColors(int id, quint64 key);
        FormulaImage formula(const QString &source, int size, bool display);
        std::unique_ptr<TextRun> shape(const Block &block, int start, int length, qreal available,
                                       Qt::Alignment align = Qt::AlignLeft);
        void measure(int id, BlockLayout &out);

    signals:
        void highlightingReady();

    public:
        ImageManager images;
        void setDocument(const MarkdownDocument *doc);
        const DocumentModel &model() const {
                return document->model;
        }
        bool hasFile() const {
                return document && !document->path.isEmpty();
        }
        int setViewportWidth(int viewportWidth, int top);
        int left() const {
                return margin;
        }
        int documentHeight() const;
        int y(int id) const;
        int findBlockAt(int y) const;
        int layoutVisibleRange(int top, int viewportHeight);
        void invalidateImage(const QString &path);
        BlockLayout &layout(int id);
        TextRun &codeLine(int id, int line);
        Hit hitTest(QPointF documentPoint);
        int reveal(Position position);
        int cachedBlocks() const {
                return cache.size();
        }
};
