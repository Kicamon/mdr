#pragma once

#include <QString>
#include <QVector>

namespace CodeHighlighter
{

enum class Token { Keyword, Operator, Number, Function, String, Comment, Type, Builtin, Constant };

struct Range {
        int start;
        int length;
        Token token;
};

// Sorted, non-overlapping UTF-16 offsets relative to the entire code block.
QVector<Range> highlight(const QString &text, const QString &language);

} // namespace CodeHighlighter
