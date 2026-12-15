#include "Html.h"

#include <QStringTokenizer>
#include <gumbo.h>
#include <cstring>
#include <memory>
#include <utility>

namespace Html
{
int style(QStringView tag) {
        static const QHash<QStringView, int> styles{ { u"u", Underline },     { u"ins", Underline },
                                                     { u"mark", Highlight },  { u"kbd", Keyboard },
                                                     { u"sup", Superscript }, { u"sub", Subscript },
                                                     { u"b", Bold },          { u"strong", Bold },
                                                     { u"i", Italic },        { u"em", Italic },
                                                     { u"s", Strike },        { u"del", Strike },
                                                     { u"strike", Strike },   { u"code", Mono },
                                                     { u"tt", Mono },         { u"samp", Mono } };
        return styles.value(tag);
}

namespace
{
// Gumbo only builds a tree. No document resources, CSS or scripting engine are
// involved; only the attributes read below can reach the native block model.
const GumboOptions options = [] {
        auto opts = kGumboDefaultOptions;
        opts.fragment_context = GUMBO_TAG_DIV;
        opts.max_errors = 0;
        return opts;
}();

struct Destroy {
        void operator()(GumboOutput *tree) const {
                gumbo_destroy_output(&options, tree);
        }
};

std::unique_ptr<GumboOutput, Destroy> parse(const char *source) {
        return std::unique_ptr<GumboOutput, Destroy>(
            gumbo_parse_with_options(&options, source, std::strlen(source)));
}

const GumboNode &child(const GumboElement &element, unsigned i) {
        return *static_cast<const GumboNode *>(element.children.data[i]);
}

const GumboElement *firstElement(const GumboOutput &tree, GumboTag tag) {
        const auto &root = tree.root->v.element;
        if (!root.children.length) {
                return nullptr;
        }
        const auto &node = child(root, 0);
        return node.type == GUMBO_NODE_ELEMENT && node.v.element.tag == tag ? &node.v.element :
                                                                              nullptr;
}

QString attr(const GumboElement &element, const char *name) {
        const auto *a = gumbo_get_attribute(&element.attributes, name);
        return a ? QString::fromUtf8(a->value) : QString{};
}

Alignment alignment(const GumboElement &element, Alignment inherited) {
        const auto align = attr(element, "align").trimmed().toLower();
        if (align == u"center" || element.tag == GUMBO_TAG_CENTER) {
                return Alignment::Center;
        }
        if (align == u"right") {
                return Alignment::Right;
        }
        return align == u"left" ? Alignment::Left : inherited;
}

Block makeImage(const GumboElement &element) {
        Block b;
        b.kind = Kind::Image;
        b.target = attr(element, "src").trimmed();
        b.text = attr(element, "alt");
        b.alignment = alignment(element, Alignment::Default);
        auto width = attr(element, "width").trimmed();
        b.widthPercent = width.endsWith('%');
        if (b.widthPercent) {
                width.chop(1);
        }
        const int n = width.toInt();
        if (n > 0 && n <= (b.widthPercent ? 100 : 16384)) {
                b.imageWidth = n;
        }
        return b;
}

struct State {
        int style = 0, indent = 0, quote = 0;
        Alignment align = Alignment::Default;
        QString link;
};

class Reader {
        bool open = false, space = false;
        int tableStart = -1;
        QString marker, anchor;

        Block &start(Block b, const State &s, GumboSourcePosition pos) {
                b.sourceLine = pos.line;
                b.sourceColumn = pos.column;
                b.indent = s.indent;
                b.quote = s.quote;
                b.marker = std::exchange(marker, {});
                if (b.alignment == Alignment::Default) {
                        b.alignment = s.align;
                }
                open = b.kind == Kind::Paragraph || b.kind == Kind::Heading;
                space = false;
                parts.append({ std::move(b), {}, std::exchange(anchor, {}) });
                return parts.last().block;
        }

        void text(const GumboText &node, const State &s) {
                auto pos = node.start_pos;
                const auto value = QString::fromUtf8(node.text);
                for (auto row : QStringView(value).tokenize(u'\n')) {
                        if (pos.line != node.start_pos.line) {
                                space = true;
                        }
                        QString line;
                        for (QChar ch : row) {
                                // Collapse HTML whitespace, but not non-breaking spaces.
                                if (ch == ' ' || ch == '\t' || ch == '\r' || ch == '\f') {
                                        space = true;
                                        continue;
                                }
                                if (!open) {
                                        start({}, s, pos);
                                }
                                if (space) {
                                        auto &runs = parts.last().runs;
                                        if (!line.isEmpty()) {
                                                line += ' ';
                                        } else if (!runs.isEmpty() && runs.last().text != u"\n" &&
                                                   runs.last().text != u"\t") {
                                                const auto &prev = runs.last();
                                                const auto link = prev.link == s.link ? s.link :
                                                                                        QString{};
                                                runs.append(
                                                    { QStringLiteral(" "), link, 0, prev.line });
                                        }
                                        space = false;
                                }
                                line += ch;
                        }
                        if (!line.isEmpty()) {
                                parts.last().runs.append(
                                    { std::move(line), s.link, s.style, int(pos.line) });
                        }
                        ++pos.line;
                        pos.column = 1;
                }
        }

        bool pre(const GumboElement &element, Block &b, int depth) {
                if (depth > 128) {
                        return false;
                }
                for (unsigned i = 0; i < element.children.length; ++i) {
                        const auto &node = child(element, i);
                        if (node.type == GUMBO_NODE_TEXT || node.type == GUMBO_NODE_WHITESPACE) {
                                if (b.text.isEmpty()) {
                                        b.sourceLine = node.v.text.start_pos.line;
                                }
                                b.text += QString::fromUtf8(node.v.text.text);
                        } else if (node.type == GUMBO_NODE_ELEMENT) {
                                const auto &e = node.v.element;
                                if (e.tag == GUMBO_TAG_BR) {
                                        b.text += '\n';
                                        continue;
                                }
                                if (e.tag != GUMBO_TAG_CODE && e.tag != GUMBO_TAG_SPAN) {
                                        return false;
                                }
                                const auto cls = attr(e, "class");
                                if (cls.startsWith(u"language-")) {
                                        b.target = cls.section(' ', 0, 0).mid(9).toLower();
                                }
                                if (!pre(e, b, depth + 1)) {
                                        return false;
                                }
                        }
                }
                return true;
        }

        // Use the same rectangular, tab-separated rows as GFM. Merged cells
        // and nested tables cannot be represented, so keep those blocks literal.
        bool table(const GumboElement &e, const State &s, int depth) {
                if (tableStart >= 0) {
                        return false;
                }
                open = false;
                tableStart = parts.size();
                if (!children(e, s, depth)) {
                        return false;
                }
                if (parts.size() > tableStart) {
                        QVector<int> weights(parts[tableStart].block.alignments.size(), 1);
                        for (int i = tableStart; i < parts.size(); ++i) {
                                auto &row = parts[i].block;
                                if (weights.isEmpty() || row.kind != Kind::TableRow ||
                                    row.alignments.size() != weights.size()) {
                                        return false;
                                }
                                row.columnWeights = weights;
                        }
                }
                tableStart = -1;
                return true;
        }

        bool tableElement(const GumboElement &e, const State &s, int depth) {
                const auto tag = e.tag;
                if (tag == GUMBO_TAG_THEAD || tag == GUMBO_TAG_TBODY || tag == GUMBO_TAG_TFOOT) {
                        return children(e, s, depth);
                }
                if (tag == GUMBO_TAG_TR) {
                        Block row;
                        row.kind = Kind::TableRow;
                        row.level = parts.size() - tableStart;
                        start(std::move(row), s, e.start_pos);
                        return children(e, s, depth);
                }
                if ((tag != GUMBO_TAG_TD && tag != GUMBO_TAG_TH) || parts.size() == tableStart ||
                    !attr(e, "rowspan").isEmpty() || !attr(e, "colspan").isEmpty()) {
                        return false;
                }
                auto &row = parts.last();
                if (!row.block.alignments.isEmpty()) {
                        row.runs.append({ QStringLiteral("\t"), {}, 0, int(e.start_pos.line) });
                }
                row.block.alignments += s.align == Alignment::Right  ? 'r' :
                                        s.align == Alignment::Center ? 'c' :
                                                                       'l';
                open = true;
                space = false;
                const bool ok = children(e, s, depth);
                open = false;
                return ok;
        }

        bool element(const GumboElement &e, State s, int depth) {
                const auto tag = e.tag;
                if (tag == GUMBO_TAG_BR) {
                        if (!open) {
                                start({}, s, e.start_pos);
                        }
                        parts.last().runs.append(
                            { QStringLiteral("\n"), s.link, s.style, int(e.start_pos.line) });
                        space = false;
                        return true;
                }
                if (tag == GUMBO_TAG_IMG) {
                        if (tableStart >= 0) {
                                return false;
                        }
                        auto b = makeImage(e);
                        if (b.target.isEmpty()) {
                                return false;
                        }
                        if (open && parts.last().block.kind == Kind::Heading) {
                                parts.last().runs.append(
                                    { b.text, s.link, s.style, int(e.start_pos.line) });
                                return true;
                        }
                        if (!s.link.isEmpty()) {
                                b.spans.append({ 0, int(b.text.size()), 0, s.link });
                        }
                        start(std::move(b), s, e.start_pos);
                        return true;
                }
                if (tag == GUMBO_TAG_A) {
                        s.link = attr(e, "href").trimmed();
                        return children(e, s, depth);
                }
                const int extra = style(QString::fromLatin1(gumbo_normalized_tagname(tag)));
                if (extra || tag == GUMBO_TAG_SPAN) {
                        s.style |= extra;
                        return children(e, s, depth);
                }

                s.align = alignment(e, s.align);
                if (tag == GUMBO_TAG_TABLE) {
                        return table(e, s, depth);
                }
                if (tableStart >= 0) {
                        return tableElement(e, s, depth);
                }

                open = false;
                if (auto id = attr(e, "id"); !id.isEmpty()) {
                        anchor = id;
                }
                Block b;
                if (tag == GUMBO_TAG_HR) {
                        b.kind = Kind::Rule;
                        start(std::move(b), s, e.start_pos);
                        return true;
                }
                if (tag == GUMBO_TAG_PRE) {
                        b.kind = Kind::Code;
                        auto &code = start(std::move(b), s, e.start_pos);
                        if (!pre(e, code, depth)) {
                                return false;
                        }
                        if (code.text.endsWith('\n')) {
                                code.text.chop(1);
                        }
                        return true;
                }
                if (tag >= GUMBO_TAG_H1 && tag <= GUMBO_TAG_H6) {
                        b.kind = Kind::Heading;
                        b.level = tag - GUMBO_TAG_H1 + 1;
                        start(std::move(b), s, e.start_pos);
                } else if (tag == GUMBO_TAG_BLOCKQUOTE) {
                        ++s.quote;
                } else if (tag == GUMBO_TAG_UL || tag == GUMBO_TAG_OL) {
                        ++s.indent;
                } else if (tag == GUMBO_TAG_SUMMARY) {
                        s.style |= Bold;
                } else if (tag != GUMBO_TAG_P && tag != GUMBO_TAG_DIV && tag != GUMBO_TAG_CENTER &&
                           tag != GUMBO_TAG_LI && tag != GUMBO_TAG_DETAILS &&
                           tag != GUMBO_TAG_SECTION) {
                        return false;
                }
                const bool ok = children(e, s, depth);
                open = false;
                anchor.clear();
                return ok;
        }

    public:
        QVector<Part> parts;
        bool children(const GumboElement &parent, const State &s, int depth = 0) {
                if (depth > 128) {
                        return false;
                }
                const bool ordered = parent.tag == GUMBO_TAG_OL;
                bool ok = false;
                qint64 number = ordered ? attr(parent, "start").toInt(&ok) : 0;
                if (!ok) {
                        number = 1;
                }
                for (unsigned i = 0; i < parent.children.length; ++i) {
                        const auto &node = child(parent, i);
                        if (node.type == GUMBO_NODE_TEXT || node.type == GUMBO_NODE_WHITESPACE) {
                                text(node.v.text, s);
                        } else if (node.type == GUMBO_NODE_ELEMENT) {
                                const auto &e = node.v.element;
                                if (e.tag == GUMBO_TAG_LI) {
                                        marker = ordered ? QString::number(number++) + '.' :
                                                           QStringLiteral("•");
                                }
                                if (!element(e, s, depth + 1)) {
                                        return false;
                                }
                                if (e.tag == GUMBO_TAG_LI) {
                                        marker.clear();
                                }
                        } else if (node.type != GUMBO_NODE_COMMENT) {
                                return false;
                        }
                }
                return true;
        }
};
} // namespace

QString href(const char *tag) {
        const auto tree = parse(tag);
        const auto *e = firstElement(*tree, GUMBO_TAG_A);
        return e ? attr(*e, "href").trimmed() : QString{};
}

std::optional<Block> image(const char *tag) {
        const auto tree = parse(tag);
        const auto *e = firstElement(*tree, GUMBO_TAG_IMG);
        if (!e) {
                return {};
        }
        auto b = makeImage(*e);
        return b.target.isEmpty() ? std::nullopt : std::optional(std::move(b));
}

std::optional<QVector<Part>> parseBlock(const char *source) {
        const auto tree = parse(source);
        Reader reader;
        if (!reader.children(tree->root->v.element, {})) {
                return {};
        }
        return std::move(reader.parts);
}
} // namespace Html
