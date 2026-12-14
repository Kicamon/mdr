#pragma once

#include "syntax/CodeHighlighter.h"
#include <QColor>
#include <QFont>

class QApplication;

namespace Design
{
// Gruvbox, following typora-gruvbox/gruvbox.css. Dimensions are logical px.
inline const QColor Paper("#282828"), Surface("#242424"), Gutter("#212121"), Border("#3c3836"),
    Rule("#665c54"), Stripe("#32302f"), Text("#ebdbb2"), Muted("#bdae93"), Dim("#a89984"),
    Link("#83a598"), Selected("#458588"), Checked("#b8bb26"), Inline("#fea963"),
    InlineBg("#333333"), Code("#a6accd"), Search("#fabd2f"), Match("#694e2c"), Mark("#735618"),
    MarkText("#fff1b8");

constexpr int BodySize = 16, BodyLine = 26, DisplayMathSize = 19, UiSize = 14, OutlineSize = 13,
              SmallSize = 12, CodeSize = 14, StatusSize = 13, StatusHeight = 28, CodeLine = 23,
              CodeHeader = 37, CodeFooter = 15, TablePad = 9, Margin = 34, Top = 30, Bottom = 56,
              MaxWidth = 812, Indent = 28, QuoteIndent = 23, ImagePlaceholder = 92;
QFont body(int level = 0);
QFont ui(int size = UiSize, bool bold = false);
QFont mono(int size = CodeSize);
QFont math(int size);
QFont status(bool bold = false);
QColor syntax(CodeHighlighter::Token token);
void apply(QApplication &app);
}
