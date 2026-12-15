#include "CodeHighlighter.h"

#include <QHash>
#include <QRegularExpression>
#include <tree_sitter/api.h>
#include <bit>
#include <climits>
#include <optional>
#include <string_view>

extern "C" {
const TSLanguage *tree_sitter_c();
const TSLanguage *tree_sitter_cpp();
const TSLanguage *tree_sitter_lua();
const TSLanguage *tree_sitter_python();
const TSLanguage *tree_sitter_javascript();
const TSLanguage *tree_sitter_typescript();
const TSLanguage *tree_sitter_json();
const TSLanguage *tree_sitter_rust();
const TSLanguage *tree_sitter_go();
const TSLanguage *tree_sitter_bash();
}

namespace CodeHighlighter
{
namespace
{

const TSLanguage *grammar(QStringView lang) {
        static const QHash<QStringView, const TSLanguage *> languages{
                { u"c", tree_sitter_c() },
#ifdef HAVE_TS_cpp
                { u"cpp", tree_sitter_cpp() },
#else
                { u"cpp", tree_sitter_c() },
#endif
#ifdef HAVE_TS_lua
                { u"lua", tree_sitter_lua() },
#endif
#ifdef HAVE_TS_python
                { u"python", tree_sitter_python() },
#endif
#ifdef HAVE_TS_javascript
                { u"javascript", tree_sitter_javascript() },
#endif
#ifdef HAVE_TS_typescript
                { u"typescript", tree_sitter_typescript() },
#endif
#ifdef HAVE_TS_json
                { u"json", tree_sitter_json() },
#endif
#ifdef HAVE_TS_rust
                { u"rust", tree_sitter_rust() },
#endif
#ifdef HAVE_TS_go
                { u"go", tree_sitter_go() },
#endif
#ifdef HAVE_TS_bash
                { u"bash", tree_sitter_bash() },
#endif
        };
        return languages.value(lang);
}

QVector<Range> fallback(const QString &text, QStringView lang) {
        // Each alternative has one capture, in the same order as tokens below.
        static const QString suffix = QStringLiteral(
            R"rx(|("(?:\\.|[^"\\\n])*"|'(?:\\.|[^'\\\n])*'))rx"
            R"(|\b(\d+(?:\.\d+)?)\b|\b(true|false|null|nil|True|False|None)\b)"
            R"(|\b(if|else|for|while|in|return|def|class|import|from|function|local|end|const|let|var|fn|func|package|export)\b)");
        const QRegularExpression *pattern;
        if (lang == u"python" || lang == u"bash") {
                static const QRegularExpression re(QStringLiteral("(#[^\\n]*)") + suffix);
                pattern = &re;
        } else if (lang == u"lua") {
                static const QRegularExpression re(QStringLiteral("(--[^\\n]*)") + suffix);
                pattern = &re;
        } else if (lang == u"javascript" || lang == u"typescript" || lang == u"json" ||
                   lang == u"rust" || lang == u"go") {
                static const QRegularExpression re(QStringLiteral("(//[^\\n]*)") + suffix);
                pattern = &re;
        } else {
                return {};
        }
        constexpr Token tokens[] = { Token::Comment, Token::String, Token::Number, Token::Constant,
                                     Token::Keyword };
        QVector<Range> result;
        auto matches = pattern->globalMatch(text);
        while (matches.hasNext()) {
                const auto match = matches.next();
                result.append({ int(match.capturedStart()), int(match.capturedLength()),
                                tokens[match.lastCapturedIndex() - 1] });
        }
        return result;
}

std::optional<Token> classify(TSNode node, QStringView text, int start, int end) {
        const std::string_view kind = ts_node_type(node);
        if (kind == "comment" || kind.ends_with("_comment")) {
                return Token::Comment;
        }
        if (kind == "string" || kind.ends_with("_string") || kind.ends_with("string_literal") ||
            kind == "char_literal" || kind == "character_literal") {
                return Token::String;
        }
        if (kind == "number" || kind == "integer" || kind == "float" || kind == "number_literal" ||
            kind == "integer_literal" || kind == "float_literal" || kind == "int_literal") {
                return Token::Number;
        }
        if (kind == "true" || kind == "false" || kind == "null" || kind == "nil" ||
            kind == "none" || kind == "undefined" || kind == "nullptr") {
                return Token::Constant;
        }
        if (kind == "primitive_type" || kind == "type_identifier" || kind == "predefined_type") {
                return Token::Type;
        }
        if (kind.ends_with("identifier") || kind == "command_name") {
                const auto name = text.sliced(start, end - start);
                if (name == u"print" || name == u"printf" || name == u"len" || name == u"range" ||
                    name == u"sizeof" || name == u"require") {
                        return Token::Builtin;
                }
                while (end < text.size() && text[end].isSpace()) {
                        ++end;
                }
                if (kind == "command_name" || (end < text.size() && text[end] == u'(')) {
                        return Token::Function;
                }
        }
        if (!ts_node_is_named(node) && !kind.empty()) {
                if ((kind.starts_with('#') && kind.size() > 1) || text[start].isLetter() ||
                    text[start] == u'_') {
                        return Token::Keyword;
                }
                if (QStringView(u"+-*/%=!<>&|^~?:#").contains(text[start])) {
                        return Token::Operator;
                }
        }
        return {};
}

} // namespace

QVector<Range> highlight(const QString &text, const QString &language) {
        if (text.isEmpty() || text.size() > INT_MAX) {
                return {};
        }
        static const QHash<QStringView, QStringView> aliases{
                { u"h", u"c" },           { u"c++", u"cpp" },        { u"cc", u"cpp" },
                { u"cxx", u"cpp" },       { u"hpp", u"cpp" },        { u"py", u"python" },
                { u"js", u"javascript" }, { u"jsx", u"javascript" }, { u"ts", u"typescript" },
                { u"rs", u"rust" },       { u"golang", u"go" },      { u"sh", u"bash" },
                { u"shell", u"bash" }
        };
        const auto name = language.trimmed().toLower();
        const auto lang = aliases.value(name, name);
        const auto *syntax = grammar(lang);
        if (!syntax) {
                return fallback(text, lang);
        }

        // Parse QString storage directly; Tree-sitter reports byte offsets even for UTF-16.
#if TREE_SITTER_LANGUAGE_VERSION >= 15
        constexpr auto encoding = std::endian::native == std::endian::little ?
                                      TSInputEncodingUTF16LE :
                                      TSInputEncodingUTF16BE;
#else
        constexpr auto encoding = TSInputEncodingUTF16;
#endif
        TSParser *parser = ts_parser_new();
        TSTree *tree = nullptr;
        if (ts_parser_set_language(parser, syntax)) { // Reject incompatible grammar ABIs.
                tree = ts_parser_parse_string_encoding(
                    parser, nullptr, reinterpret_cast<const char *>(text.constData()),
                    uint32_t(text.size() * 2), encoding);
        }
        ts_parser_delete(parser);
        if (!tree) {
                return fallback(text, lang);
        }

        QVector<Range> result;
        auto cursor = ts_tree_cursor_new(ts_tree_root_node(tree));
        for (;;) {
                const TSNode node = ts_tree_cursor_current_node(&cursor);
                const int start = int(ts_node_start_byte(node) / 2);
                const int end = int(ts_node_end_byte(node) / 2);
                const auto token = start < end ? classify(node, text, start, end) : std::nullopt;
                // A classified node owns its entire span, including string delimiters and escapes.
                if (token) {
                        result.append({ start, end - start, *token });
                } else if (ts_tree_cursor_goto_first_child(&cursor)) {
                        continue;
                }
                while (!ts_tree_cursor_goto_next_sibling(&cursor)) {
                        if (!ts_tree_cursor_goto_parent(&cursor)) {
                                ts_tree_cursor_delete(&cursor);
                                ts_tree_delete(tree);
                                return result;
                        }
                }
        }
}

} // namespace CodeHighlighter
