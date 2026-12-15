#include "MarkdownDocument.h"
#include "Html.h"
#include "TyporaInline.h"

#include <cmark-gfm.h>
#include <cmark-gfm-core-extensions.h>
#include <algorithm>
#include <memory>
#include <optional>
#include <string_view>
#include <utility>

namespace
{
using Node = cmark_node;

// Hide TeX from CommonMark's escape, emphasis, and GFM table scanners. Tokens
// that end up inside a literal (code, HTML, URL) are restored without styling.
class MathTokens {
        QVector<QString> formulas;
        QVector<int> foldedLines;
        QString token = QChar(0xe000);

    public:
        int sourceLine(int line) const {
                if (foldedLines.isEmpty()) {
                        return line;
                }
                // Each multi-line display formula is one token in cmark's input.
                const auto end = std::lower_bound(foldedLines.cbegin(), foldedLines.cend(), line);
                return line + int(end - foldedLines.cbegin());
        }

        QByteArray protect(const QByteArray &input) {
                if (!input.contains('$')) {
                        return input;
                }
                const QString src = QString::fromUtf8(input);
                while (src.contains(token)) {
                        token += QChar(0xe000);
                }
                QString out;
                int copied = 0, line = 1;
                for (int i = 0; i < src.size();) {
                        const QChar ch = src[i];
                        if (ch == '\\') {
                                i += 2;
                                continue;
                        }
                        if (ch == '`' || ch == '~') {
                                int end = i + 1;
                                while (end < src.size() && src[end] == ch) {
                                        ++end;
                                }
                                if (ch == '`' || end - i >= 3) {
                                        int close =
                                            src.indexOf(QStringView(src).sliced(i, end - i), end);
                                        if (close >= 0) {
                                                i = close + end - i;
                                                continue;
                                        }
                                }
                                i = end;
                                continue;
                        }
                        if (ch != '$') {
                                ++i;
                                continue;
                        }
                        const bool display = i + 1 < src.size() && src[i + 1] == '$';
                        const int n = display ? 2 : 1;
                        const int begin = i;
                        i += n;
                        if (i == src.size() || (!display && src[i].isSpace())) {
                                continue;
                        }
                        for (int j = i; j < src.size() && j - i < 8192; ++j) {
                                if (src[j] == '\\') {
                                        ++j;
                                        continue;
                                }
                                if (!display && src[j] == '\n') {
                                        break;
                                }
                                if (src[j] != '$') {
                                        continue;
                                }
                                if (display && (j + 1 == src.size() || src[j + 1] != '$')) {
                                        continue;
                                }
                                if (j == i ||
                                    (!display && (src[j - 1].isSpace() ||
                                                  (j + 1 < src.size() && src[j + 1].isDigit())))) {
                                        break;
                                }
                                const auto prefix = QStringView(src).sliced(copied, begin - copied);
                                line += prefix.count('\n');
                                if (display) {
                                        const int folded = QStringView(src)
                                                               .sliced(begin, j + n - begin)
                                                               .count('\n');
                                        for (int k = 0; k < folded; ++k) {
                                                foldedLines.append(line);
                                        }
                                }
                                if (formulas.isEmpty()) {
                                        out.reserve(src.size());
                                }
                                out += prefix;
                                out += token;
                                out += QString::number(formulas.size());
                                out += QChar(0xe001);
                                formulas.append(src.mid(begin, j + n - begin));
                                copied = i = j + n;
                                break;
                        }
                }
                if (formulas.isEmpty()) {
                        return input;
                }
                out += QStringView(src).sliced(copied);
                return out.toUtf8();
        }

        template <class Append> void expand(const QString &s, Append append) const {
                int from = 0;
                while (!formulas.isEmpty()) {
                        const int left = s.indexOf(token, from);
                        if (left < 0) {
                                break;
                        }
                        const int start = left + token.size();
                        const int right = s.indexOf(QChar(0xe001), start);
                        if (right < 0) {
                                break;
                        }
                        bool ok;
                        const int id = QStringView(s).sliced(start, right - start).toInt(&ok);
                        if (!ok || id < 0 || id >= formulas.size()) {
                                break;
                        }
                        if (left > from) {
                                append(s.mid(from, left - from), false);
                        }
                        append(formulas[id], true);
                        from = right + 1;
                }
                if (from < s.size()) {
                        append(s.mid(from), false);
                }
        }

        QString literal(const char *value) const {
                return restore(QString::fromUtf8(value));
        }

        QString restore(const QString &s) const {
                if (formulas.isEmpty() || !s.contains(token)) {
                        return s;
                }
                QString result;
                expand(s, [&](const QString &part, bool) { result += part; });
                return result;
        }
};

struct Context {
        int indent = 0, quote = 0;
        QString marker;
        int line = 1, column = 1;
};

class Builder {
        const MathTokens &tokens;
        DocumentModel model;
        QHash<QString, int> duplicates;
        QVector<int> contents;
        int noteNumber = 0;
        // Record offsets only when text is emitted: a break can be followed
        // by an image, a separate display formula, or a new virtual slice.
        QVector<std::pair<int, int>> lineStarts;

        void push(Block &b, Context &ctx, bool fenced = false) {
                b.indent = ctx.indent;
                b.quote = ctx.quote;
                b.sourceLine = lineStarts.isEmpty() ? ctx.line : lineStarts.first().first;
                b.sourceColumn = ctx.column;
                b.marker = std::exchange(ctx.marker, {});
                if (b.kind == Kind::Heading) {
                        const QString base = LinkHandler::slug(b.text);
                        QString slug = base;
                        while (model.anchors.contains(slug)) {
                                slug = base + '-' + QString::number(++duplicates[base]);
                        }
                        model.anchors.insert(slug, model.count());
                        model.headings.append({ model.count(), b.level, b.text, slug });
                }
                const int id = model.count();
                auto &index = model.sourceIndex;
                index.add(b.sourceLine, { id, 0 });
                for (int i = 1; i < lineStarts.size(); ++i) {
                        const auto [line, offset] = lineStarts[i];
                        index.add(line, { id, offset });
                }
                lineStarts.clear();
                if (b.kind == Kind::Code) {
                        int line = b.sourceLine + int(fenced);
                        index.add(line, { id, 0 });
                        for (int i = b.text.indexOf('\n'); i >= 0;
                             i = b.text.indexOf('\n', i + 1)) {
                                ++b.codeLines;
                                index.add(++line, { id, i + 1 });
                        }
                } else if (b.kind == Kind::Formula) {
                        ctx.line += b.text.count('\n');
                        index.add(ctx.line, { id, 0 });
                }
                model.blocks.push_back(std::move(b));
                b = Block{};
        }

        void flush(Block &b, Context &ctx) {
                if (b.continuation || !QStringView(b.text).trimmed().isEmpty()) {
                        push(b, ctx);
                } else {
                        lineStarts.clear();
                        b = Block{};
                }
        }

        void appendText(Block &b, Context &ctx, const QString &s, int style, const QString &href) {
                const auto split = [&] {
                        const auto align = b.alignment;
                        push(b, ctx);
                        b.alignment = align;
                        b.continuation = true;
                };
                // Do not hand an entire multi-megabyte paragraph to a single
                // QTextLayout. Split on a word boundary when possible; keep the
                // source contiguous when copying, and never split a formula.
                constexpr int limit = 4096;
                QStringView remaining(s);
                while (!remaining.isEmpty()) {
                        int n = remaining.size();
                        if (b.kind == Kind::Paragraph) {
                                if (b.text.size() >= limit) {
                                        split();
                                }
                                if (!(style & Math) && n > limit) {
                                        n = limit;
                                        while (n > limit - 128 && !remaining[n - 1].isSpace()) {
                                                --n;
                                        }
                                        if (n == limit - 128) {
                                                n = limit;
                                        }
                                        if (remaining[n - 1].isHighSurrogate()) {
                                                --n;
                                        }
                                }
                        }
                        if (lineStarts.isEmpty() || lineStarts.last().first != ctx.line) {
                                lineStarts.emplaceBack(ctx.line, int(b.text.size()));
                        }
                        if (style || !href.isEmpty()) {
                                b.spans.append({ int(b.text.size()), n, style, href });
                        }
                        if (b.text.isEmpty() && n == s.size()) {
                                b.text = s;
                        } else {
                                b.text += remaining.first(n);
                        }
                        remaining = remaining.sliced(n);
                        if (!remaining.isEmpty()) {
                                split();
                        }
                }
        }

        void restoreImage(Block &b, const QString &link) {
                b.target = tokens.restore(b.target);
                b.text = tokens.restore(b.text);
                if (!link.isEmpty()) {
                        b.spans = { { 0, int(b.text.size()), 0, link } };
                }
        }

        bool htmlBlocks(Node *node, Context &ctx) {
                auto parts = Html::parseBlock(cmark_node_get_literal(node));
                if (!parts) {
                        return false;
                }
                const int base = cmark_node_get_start_line(node) - 1;
                for (auto &part : *parts) {
                        auto &b = part.block;
                        if (b.kind == Kind::Heading && part.runs.isEmpty()) {
                                continue;
                        }
                        Context local{ ctx.indent + b.indent, ctx.quote + b.quote,
                                       b.marker.isEmpty() ? std::exchange(ctx.marker, {}) :
                                                            b.marker,
                                       tokens.sourceLine(base + b.sourceLine),
                                       ctx.column + b.sourceColumn - 1 };
                        const int first = model.count();
                        if (b.kind == Kind::Image) {
                                restoreImage(b, tokens.restore(b.spans.value(0).link));
                        } else if (b.kind == Kind::Code) {
                                b.text = tokens.restore(b.text);
                        } else {
                                if (b.kind == Kind::TableRow) {
                                        b.cells.append(0);
                                }
                                lineStarts.emplaceBack(local.line, 0);
                                for (const auto &run : std::as_const(part.runs)) {
                                        local.line = tokens.sourceLine(base + run.line);
                                        if (b.kind == Kind::TableRow && run.text == u"\t") {
                                                b.text += '\t';
                                                b.cells.append(b.text.size());
                                                continue;
                                        }
                                        const auto link = tokens.restore(run.link);
                                        tokens.expand(run.text, [&](const QString &s, bool math) {
                                                const int style = math && !(run.style & Mono) ?
                                                                      run.style | Math :
                                                                      run.style;
                                                appendText(b, local, s, style, link);
                                        });
                                }
                        }
                        push(b, local);
                        if (!part.anchor.isEmpty()) {
                                const auto anchor = LinkHandler::slug(part.anchor);
                                if (!anchor.isEmpty() && !model.anchors.contains(anchor)) {
                                        model.anchors.insert(anchor, first);
                                }
                        }
                }
                return true;
        }

        void inlines(Node *parent, Block &b, Context &ctx, int style = 0, QString link = {},
                     int depth = 0) {
                if (depth > 128) {
                        return;
                }
                std::optional<Typora::Markers> markers;
                QVector<Typora::Format> outerStyles;
                auto append = [&](const QString &s, int extra = 0,
                                  const QString &destination = {}) {
                        appendText(b, ctx, s, style | extra,
                                   destination.isEmpty() ? link : destination);
                };
                for (auto *node = cmark_node_first_child(parent); node;
                     node = cmark_node_next(node)) {
                        const auto type = cmark_node_get_type(node);
                        if (type == CMARK_NODE_CUSTOM_INLINE || type == CMARK_NODE_HTML_INLINE) {
                                if (!markers) {
                                        markers = Typora::pairedStyles(node);
                                }
                                const auto change = markers->constFind(node);
                                if (change != markers->cend()) {
                                        if (change->style || !change->href.isEmpty()) {
                                                outerStyles.append({ style, link });
                                                style |= change->style;
                                                if (!change->href.isEmpty()) {
                                                        link = tokens.restore(change->href);
                                                }
                                        } else {
                                                const auto outer = outerStyles.takeLast();
                                                style = outer.style;
                                                link = outer.href;
                                        }
                                        continue;
                                }
                        }
                        const int line = cmark_node_get_start_line(node);
                        if (line > 0) {
                                ctx.line = tokens.sourceLine(line);
                        }
                        switch (type) {
                        case CMARK_NODE_CUSTOM_INLINE: {
                                const auto op = *cmark_node_get_on_enter(node);
                                if (op == '^' || op == '~') {
                                        append(tokens.literal(cmark_node_get_on_exit(node)),
                                               op == '^' ? Superscript : Subscript);
                                } else {
                                        append("=="); // An unmatched highlight marker.
                                }
                                break;
                        }
                        case CMARK_NODE_FOOTNOTE_REFERENCE: {
                                const QString number =
                                    QString::fromUtf8(cmark_node_get_literal(node));
                                const QString ref = "fnref-" + number;
                                if (!model.anchors.contains(ref)) {
                                        model.anchors.insert(ref, model.count());
                                }
                                append("[" + number + "]", Superscript, "#fn-" + number);
                                break;
                        }
                        case CMARK_NODE_TEXT:
                                if (style & Mono) {
                                        append(tokens.literal(cmark_node_get_literal(node)));
                                        break;
                                }
                                tokens.expand(QString::fromUtf8(cmark_node_get_literal(node)),
                                              [&](const QString &s, bool math) {
                                                      if (math && s.startsWith("$$") &&
                                                          b.kind == Kind::Paragraph) {
                                                              flush(b, ctx);
                                                              b.kind = Kind::Formula;
                                                              b.text = s;
                                                              push(b, ctx);
                                                      } else {
                                                              append(s, math ? Math : 0);
                                                      }
                                              });
                                break;
                        case CMARK_NODE_SOFTBREAK:
                        case CMARK_NODE_LINEBREAK:
                                if (!b.text.isEmpty()) {
                                        b.text += type == CMARK_NODE_LINEBREAK || ctx.quote ? '\n' :
                                                                                              ' ';
                                }
                                ++ctx.line;
                                break;
                        case CMARK_NODE_CODE:
                                append(tokens.literal(cmark_node_get_literal(node)), Mono);
                                break;
                        case CMARK_NODE_HTML_INLINE: {
                                const char *raw = cmark_node_get_literal(node);
                                const auto html = QString::fromUtf8(raw);
                                if (html.startsWith(u"<!--")) {
                                        break;
                                }
                                const auto tag = html.toLower();
                                if (tag == u"<br>" || tag == u"<br/>" || tag == u"<br />") {
                                        append("\n");
                                        break;
                                }
                                if (tag.size() > 4 && tag.startsWith(u"<img") && tag[4].isSpace()) {
                                        if (auto image = Html::image(raw)) {
                                                restoreImage(*image, link);
                                                if (b.kind == Kind::Paragraph) {
                                                        flush(b, ctx);
                                                        push(*image, ctx);
                                                } else {
                                                        append(image->text);
                                                }
                                                break;
                                        }
                                }
                                append(tokens.restore(html), Mono);
                                break;
                        }
                        case CMARK_NODE_IMAGE:
                                if (b.kind != Kind::Paragraph) {
                                        inlines(node, b, ctx, style, link, depth + 1);
                                } else {
                                        flush(b, ctx);
                                        b.kind = Kind::Image;
                                        b.target = tokens.literal(cmark_node_get_url(node));
                                        inlines(node, b, ctx, style, link, depth + 1);
                                        push(b, ctx);
                                }
                                break;
                        case CMARK_NODE_LINK:
                                inlines(node, b, ctx, style,
                                        tokens.literal(cmark_node_get_url(node)), depth + 1);
                                break;
                        default: {
                                int extra = 0;
                                if (type == CMARK_NODE_STRONG) {
                                        extra = Bold;
                                } else if (type == CMARK_NODE_EMPH) {
                                        extra = Italic;
                                } else if (std::string_view(cmark_node_get_type_string(node)) ==
                                           "strikethrough") {
                                        extra = Strike;
                                }
                                inlines(node, b, ctx, style | extra, link, depth + 1);
                        }
                        }
                }
        }

        void table(Node *node, Context &ctx) {
                const int first = model.count();
                const int columns = cmark_gfm_extensions_get_table_columns(node);
                const QByteArray align(
                    reinterpret_cast<const char *>(cmark_gfm_extensions_get_table_alignments(node)),
                    columns);
                QVector<int> weights(columns, 5);
                for (auto *row = cmark_node_first_child(node); row; row = cmark_node_next(row)) {
                        Block b;
                        b.kind = Kind::TableRow;
                        ctx.line = tokens.sourceLine(cmark_node_get_start_line(row));
                        b.level = model.count() - first;
                        b.alignments = align;
                        b.cells.reserve(columns);
                        for (auto *cell = cmark_node_first_child(row); cell;
                             cell = cmark_node_next(cell)) {
                                const int col = b.cells.size();
                                if (col >= columns) {
                                        break;
                                }
                                if (col) {
                                        b.text += '\t';
                                }
                                b.cells.append(b.text.size());
                                inlines(cell, b, ctx);
                                weights[col] = std::clamp(int(b.text.size()) - b.cells.last(),
                                                          weights[col], 28);
                        }
                        push(b, ctx);
                }
                for (int i = first; i < model.count(); ++i) {
                        model.blocks[i].columnWeights = weights;
                }
        }

        void blocks(Node *parent, Context &ctx, int depth) {
                if (depth > 128) {
                        return;
                }
                while (auto *node = cmark_node_first_child(parent)) {
                        ctx.line = tokens.sourceLine(cmark_node_get_start_line(node));
                        ctx.column = cmark_node_get_start_column(node);
                        Block b;
                        const auto type = cmark_node_get_type(node);
                        switch (type) {
                        case CMARK_NODE_BLOCK_QUOTE:
                                ++ctx.quote;
                                blocks(node, ctx, depth + 1);
                                --ctx.quote;
                                break;
                        case CMARK_NODE_LIST: {
                                const bool ordered = cmark_node_get_list_type(node) ==
                                                     CMARK_ORDERED_LIST;
                                int number = cmark_node_get_list_start(node);
                                for (auto *item = cmark_node_first_child(node); item;
                                     item = cmark_node_next(item)) {
                                        Context child{ ctx.indent + 1, ctx.quote,
                                                       QStringLiteral("•") };
                                        const std::string_view name =
                                            cmark_node_get_type_string(item);
                                        if (name == "tasklist") {
                                                const bool checked =
                                                    cmark_gfm_extensions_get_tasklist_item_checked(
                                                        item);
                                                child.marker = checked ? u'☑' : u'☐';
                                        } else if (ordered) {
                                                child.marker = QString::number(number++) + '.';
                                        }
                                        blocks(item, child, depth + 1);
                                }
                                break;
                        }
                        case CMARK_NODE_HEADING:
                                b.kind = Kind::Heading;
                                b.level = cmark_node_get_heading_level(node);
                                inlines(node, b, ctx);
                                push(b, ctx);
                                break;
                        case CMARK_NODE_PARAGRAPH:
                                inlines(node, b, ctx);
                                if (b.spans.isEmpty() &&
                                    b.text.compare("[toc]", Qt::CaseInsensitive) == 0 &&
                                    cmark_node_get_end_column(node) - ctx.column == 4) {
                                        contents.append(model.count());
                                }
                                flush(b, ctx);
                                break;
                        case CMARK_NODE_FOOTNOTE_DEFINITION: {
                                const auto number = QString::number(++noteNumber);
                                const int first = model.count();
                                Context note{ ctx.indent + 1, ctx.quote, "[" + number + "]" };
                                blocks(node, note, depth + 1);
                                if (model.count() == first) {
                                        break;
                                }
                                model.anchors.insert("fn-" + number, first);
                                auto &last = model.blocks.back();
                                if (last.kind == Kind::Paragraph) {
                                        last.text += "  ↩";
                                        last.spans.append({ int(last.text.size()) - 1, 1, 0,
                                                            "#fnref-" + number });
                                }
                                break;
                        }
                        case CMARK_NODE_HTML_BLOCK:
                                if (htmlBlocks(node, ctx)) {
                                        break;
                                }
                                [[fallthrough]];
                        case CMARK_NODE_CODE_BLOCK: {
                                b.kind = Kind::Code;
                                b.text = tokens.literal(cmark_node_get_literal(node));
                                if (b.text.endsWith('\n')) {
                                        b.text.chop(1);
                                }
                                b.target = type == CMARK_NODE_HTML_BLOCK ?
                                               QStringLiteral("html") :
                                               tokens.literal(cmark_node_get_fence_info(node))
                                                   .simplified()
                                                   .section(' ', 0, 0)
                                                   .toLower();
                                int length, offset;
                                char fence;
                                const bool fenced =
                                    type == CMARK_NODE_CODE_BLOCK &&
                                    cmark_node_get_fenced(node, &length, &offset, &fence);
                                push(b, ctx, fenced);
                                break;
                        }
                        case CMARK_NODE_THEMATIC_BREAK:
                                b.kind = Kind::Rule;
                                push(b, ctx);
                                break;
                        default:
                                if (std::string_view(cmark_node_get_type_string(node)) == "table") {
                                        table(node, ctx);
                                } else {
                                        blocks(node, ctx, depth + 1);
                                }
                        }
                        // The model owns all strings. Recycle consumed AST subtrees while
                        // converting the next ones instead of retaining two full documents.
                        cmark_node_unlink(node);
                        cmark_node_free(node);
                }
        }
        void expandContents() {
                if (contents.isEmpty() || model.headings.isEmpty()) {
                        return;
                }
                // Use one virtual block per entry rather than one giant text layout.
                // Bound expansion in documents containing many repeated [toc] markers.
                const int count = model.headings.size();
                const int limit = std::max(1, 100000 / count);
                if (contents.size() > limit) {
                        contents.resize(limit);
                }
                auto original = std::exchange(model.blocks, {});
                int slot = 0;
                for (int index = 0; !original.empty(); ++index) {
                        auto &block = original.front();
                        if (slot < contents.size() && index == contents[slot]) {
                                ++slot;
                                for (const auto &heading : std::as_const(model.headings)) {
                                        Block entry;
                                        entry.sourceLine = block.sourceLine;
                                        entry.sourceColumn = block.sourceColumn;
                                        entry.indent = block.indent + heading.level;
                                        entry.quote = block.quote;
                                        entry.text = heading.title;
                                        entry.spans.append(
                                            { 0, int(entry.text.size()), 0, "#" + heading.anchor });
                                        model.blocks.push_back(std::move(entry));
                                }
                        } else {
                                model.blocks.push_back(std::move(block));
                        }
                        original.pop_front();
                }
                auto adjust = [&](int &id) {
                        const auto before =
                            std::lower_bound(contents.cbegin(), contents.cend(), id) -
                            contents.cbegin();
                        id += int(before) * (count - 1);
                };
                for (auto &heading : model.headings) {
                        adjust(heading.block);
                }
                for (int &anchor : model.anchors) {
                        adjust(anchor);
                }
                for (auto &entry : model.sourceIndex.entries) {
                        adjust(entry.position.block);
                }
        }

    public:
        explicit Builder(const MathTokens &t)
            : tokens(t) {
        }
        DocumentModel build(Node *root) {
                Context ctx;
                blocks(root, ctx, 0);
                expandContents();
                model.sourceIndex.finish();
                return std::move(model);
        }
};
} // namespace

DocumentModel MarkdownParser::parse(QByteArray utf8) {
        MathTokens tokens;
        utf8 = tokens.protect(utf8);
        cmark_gfm_core_extensions_ensure_registered();
        auto extra = Typora::extension();
        int options = CMARK_OPT_VALIDATE_UTF8 | CMARK_OPT_STRIKETHROUGH_DOUBLE_TILDE;
        // Footnote resolution walks the whole tree, even if there are no references.
        if (utf8.contains("[^")) {
                options |= CMARK_OPT_FOOTNOTES;
        }
        std::unique_ptr<cmark_parser, decltype(&cmark_parser_free)> parser(
            cmark_parser_new(options), cmark_parser_free);
        cmark_parser_attach_syntax_extension(parser.get(), extra.get());
        auto attach = [&](const char *name) {
                cmark_parser_attach_syntax_extension(parser.get(),
                                                     cmark_find_syntax_extension(name));
        };
        attach("table");
        attach("strikethrough");
        attach("tasklist");
        // The GFM email pass also sees decoded entities, e.g. &commat;.
        if (utf8.contains('@') || utf8.contains('&') || utf8.contains("://") ||
            utf8.contains("www.")) {
                attach("autolink");
        }
        cmark_parser_feed(parser.get(), utf8.constData(), utf8.size());
        utf8.clear();
        std::unique_ptr<Node, decltype(&cmark_node_free)> root(cmark_parser_finish(parser.get()),
                                                               cmark_node_free);
        parser.reset();
        return Builder(tokens).build(root.get());
}
