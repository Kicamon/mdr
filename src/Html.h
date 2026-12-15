#pragma once

#include "MarkdownDocument.h"
#include <optional>

namespace Html
{
// Runs are passed to the Markdown builder for the same UTF-16 slicing and
// source indexing as ordinary paragraphs. Positions are local to the fragment.
struct Run {
        QString text, link;
        int style, line;
};
struct Part {
        Block block;
        QVector<Run> runs;
        QString anchor;
};

int style(QStringView tag);
QString href(const char *tag);
std::optional<Block> image(const char *tag);
// Unsupported blocks remain visible as literal HTML, not partially rendered.
std::optional<QVector<Part>> parseBlock(const char *source);
}
