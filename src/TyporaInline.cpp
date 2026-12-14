#include "TyporaInline.h"
#include "MarkdownDocument.h"

#include <cmark-gfm-extension_api.h>
#include <cctype>
#include <cstring>

namespace
{
using Node = cmark_node;

// Match inside cmark's inline scanner, not in the original Markdown: escaped
// punctuation, code, HTML attributes and link destinations stay literal.
Node *match(cmark_syntax_extension *, cmark_parser *, Node *, unsigned char ch,
            cmark_inline_parser *in) {
        if (ch != '=' && ch != '^' && ch != '~' && ch != ':') {
                return nullptr;
        }
        const int start = cmark_inline_parser_get_offset(in);
        auto at = [in](int i) { return cmark_inline_parser_peek_at(in, i); };
        const auto before = start ? at(start - 1) : 0;

        if (ch == '=') {
                if (before == '=' || at(start + 1) != '=' || at(start + 2) == '=') {
                        return nullptr;
                }
                // Let CommonMark distinguish opening and closing runs around Unicode
                // punctuation (e.g. an escaped highlight followed by a Chinese comma).
                int open, close, punctBefore, punctAfter;
                cmark_inline_parser_scan_delimiters(in, 2, ch, &open, &close, &punctBefore,
                                                    &punctAfter);
                // A nested Markdown opener/closer looks like punctuation to the
                // flanking rules, e.g. 前==**重点**==后 without inter-word spaces.
                const auto after = at(start + 2);
                if (after && std::strchr("*_~[<`", after)) {
                        open = true;
                }
                if (before && std::strchr("*_~)>`", before)) {
                        close = true;
                }
                if (!open && !close) {
                        cmark_inline_parser_set_offset(in, start);
                        return nullptr;
                }
                auto *node = cmark_node_new(CMARK_NODE_CUSTOM_INLINE);
                cmark_node_set_on_enter(node, open ? "==" : "");
                cmark_node_set_on_exit(node, close ? "==" : "");
                return node;
        }

        if (ch == ':') {
                static const QHash<QByteArray, const char *> emoji{
                        { "smile", "😄" },      { "happy", "😄" },
                        { "joy", "😂" },        { "grin", "😁" },
                        { "wink", "😉" },       { "heart", "❤️" },
                        { "heart_eyes", "😍" }, { "cry", "😢" },
                        { "thinking", "🤔" },   { "wave", "👋" },
                        { "+1", "👍" },         { "thumbsup", "👍" },
                        { "-1", "👎" },         { "thumbsdown", "👎" },
                        { "clap", "👏" },       { "tada", "🎉" },
                        { "rocket", "🚀" },     { "fire", "🔥" },
                        { "bulb", "💡" },       { "star", "⭐" },
                        { "warning", "⚠️" },     { "white_check_mark", "✅" },
                        { "x", "❌" },          { "memo", "📝" }
                };
                QByteArray name;
                for (int i = start + 1; i <= start + 32; ++i) {
                        const auto c = at(i);
                        if (c == ':') {
                                const char *value = emoji.value(name);
                                if (!value) {
                                        return nullptr;
                                }
                                auto *node = cmark_node_new(CMARK_NODE_TEXT);
                                cmark_node_set_literal(node, value);
                                cmark_inline_parser_set_offset(in, i + 1);
                                return node;
                        }
                        if (!std::isalnum(c) && c != '_' && c != '+' && c != '-') {
                                break;
                        }
                        name += c;
                }
                return nullptr;
        }

        // Double tildes belong to GFM; [^name] belongs to the footnote parser.
        if (before == ch || at(start + 1) == ch || (ch == '^' && before == '[')) {
                return nullptr;
        }
        QByteArray body;
        for (int i = start + 1; i <= start + 1024; ++i) {
                auto c = at(i);
                if (!c || std::isspace(c) || std::strchr("[]<>$`", c)) {
                        break;
                }
                if (c == ch) {
                        if (body.isEmpty() || at(i + 1) == ch) {
                                break;
                        }
                        auto *node = cmark_node_new(CMARK_NODE_CUSTOM_INLINE);
                        cmark_node_set_on_enter(node, ch == '^' ? "^" : "~");
                        cmark_node_set_on_exit(node, body.constData());
                        cmark_inline_parser_set_offset(in, i + 1);
                        return node;
                }
                if (c == '\\' && (at(i + 1) == ' ' || at(i + 1) == ch)) {
                        c = at(++i);
                }
                body += c;
        }
        return nullptr;
}

int tagStyle(QStringView tag) {
        if (tag == u"u") {
                return Underline;
        }
        if (tag == u"mark") {
                return Highlight;
        }
        if (tag == u"kbd") {
                return Keyboard;
        }
        if (tag == u"sup") {
                return Superscript;
        }
        if (tag == u"sub") {
                return Subscript;
        }
        if (tag == u"b" || tag == u"strong") {
                return Bold;
        }
        if (tag == u"i" || tag == u"em") {
                return Italic;
        }
        if (tag == u"s" || tag == u"del") {
                return Strike;
        }
        return 0;
}
} // namespace

void Typora::FreeExtension::operator()(cmark_syntax_extension *extension) const {
        cmark_syntax_extension_free(cmark_get_default_mem_allocator(), extension);
}

std::unique_ptr<cmark_syntax_extension, Typora::FreeExtension> Typora::extension() {
        std::unique_ptr<cmark_syntax_extension, FreeExtension> ext(cmark_syntax_extension_new("typo"
                                                                                              "r"
                                                                                              "a"));
        cmark_llist *chars = nullptr;
        // The GFM strikethrough extension already declares '~'. Do not register
        // it twice: GFM must remain the owner of its delimiter stack.
        for (auto c : { '=', '^', ':' }) {
                chars = cmark_llist_append(cmark_get_default_mem_allocator(), chars,
                                           reinterpret_cast<void *>(quintptr(c)));
        }
        cmark_syntax_extension_set_special_inline_chars(ext.get(), chars);
        cmark_syntax_extension_set_match_inline_func(ext.get(), match);
        return ext;
}

QHash<cmark_node *, int> Typora::pairedStyles(Node *parent) {
        struct Marker {
                Node *node;
                QString tag;
        };
        QVector<Marker> stack;
        QHash<Node *, int> changes;
        for (auto *node = cmark_node_first_child(parent); node; node = cmark_node_next(node)) {
                const auto type = cmark_node_get_type(node);
                int style;
                QString tag;
                bool open, close;
                if (type == CMARK_NODE_CUSTOM_INLINE) {
                        const auto *start = cmark_node_get_on_enter(node);
                        if (*start == '~' || *start == '^') {
                                continue;
                        }
                        open = *start;
                        close = *cmark_node_get_on_exit(node);
                        style = Highlight;
                } else if (type == CMARK_NODE_HTML_INLINE) {
                        const auto raw = QString::fromUtf8(cmark_node_get_literal(node)).toLower();
                        close = raw.startsWith("</");
                        open = !close;
                        tag = raw.mid(close ? 2 : 1, raw.size() - (close ? 3 : 2));
                        style = tagStyle(tag);
                        if (!style) {
                                continue;
                        }
                } else {
                        continue;
                }
                if (close && !stack.isEmpty() && stack.last().tag == tag) {
                        changes.insert(stack.takeLast().node, style);
                        changes.insert(node, 0);
                } else if (open) {
                        stack.append({ node, tag });
                }
        }
        return changes;
}
