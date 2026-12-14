#include "DesignSystem.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>
#include <algorithm>

namespace Design
{
static QFont font(QStringList families, int size, bool bold) {
        QFont result;
        result.setFamilies(families);
        result.setPixelSize(size);
        result.setBold(bold);
        return result;
}

QFont body(int level) {
        constexpr int sizes[] = { BodySize, 30, 23, 21, 18, 16, 16 };
        return font({ "PT Serif", "Liberation Serif", "Source Han Sans SC", "Noto Sans CJK SC",
                      "DejaVu Serif" },
                    sizes[std::clamp(level, 0, 6)], level >= 2 && level != 3);
}

QFont ui(int size, bool bold) {
        return font({ "Inter", "Noto Sans", "Source Han Sans SC", "Noto Sans CJK SC",
                      "DejaVu Sans" },
                    size, bold);
}

QFont mono(int size) {
        return font({ "Maple Mono", "JetBrains Mono", "DejaVu Sans Mono", "Source Han Sans SC",
                      "Noto Sans CJK SC" },
                    size, false);
}

QFont status(bool bold) {
        auto result = mono(StatusSize);
        result.setBold(bold);
        result.setItalic(true);
        return result;
}

QFont math(int size) {
        return font({ "DejaVu Math TeX Gyre", "Cambria Math", "Noto Sans Math", "DejaVu Serif",
                      "Source Han Sans SC" },
                    size, false);
}

QColor syntax(CodeHighlighter::Token token) {
        using enum CodeHighlighter::Token;
        switch (token) {
        case Keyword:
                return QColor("#c792ea");
        case Operator:
                return QColor("#89ddff");
        case Number:
                return QColor("#f07178");
        case Function:
                return QColor("#82aaff");
        case String:
                return QColor("#c3e88d");
        case Comment:
                return QColor("#929292");
        case Type:
                return QColor("#decb6b");
        case Builtin:
                return QColor("#ffcb6b");
        case Constant:
                return QColor("#f78c6c");
        }
        return Code;
}

void apply(QApplication &app) {
        app.setStyle(QStyleFactory::create("Fusion"));
        app.setFont(ui());
        QPalette p;
        p.setColor(QPalette::Window, Paper);
        p.setColor(QPalette::WindowText, Text);
        p.setColor(QPalette::Base, Surface);
        p.setColor(QPalette::AlternateBase, Stripe);
        p.setColor(QPalette::Text, Text);
        p.setColor(QPalette::Button, Border);
        p.setColor(QPalette::ButtonText, Text);
        p.setColor(QPalette::Highlight, Selected);
        p.setColor(QPalette::HighlightedText, Text);
        p.setColor(QPalette::PlaceholderText, Dim);
        p.setColor(QPalette::ToolTipBase, Border);
        p.setColor(QPalette::ToolTipText, Text);
        p.setColor(QPalette::Link, Link);
        app.setPalette(p);
        app.setStyleSheet(R"(
        QWidget#side { background: #242424; border-right: 1px solid #3c3836; }
        QLabel#muted { color: #a89984; }
        /* Transparent, one-line Gruvbox status, like the local Neovim statusline. */
        #statusLine QLabel, #statusLine QToolButton, #searchRow QToolButton { color: #d5c4a1; background: transparent; }
        #statusLine QToolButton, #searchRow QToolButton { border: none; padding: 1px 2px; }
        #statusLine QToolButton:hover, #statusLine QToolButton:focus,
        #searchRow QToolButton:hover, #searchRow QToolButton:focus { text-decoration: underline; }
        #statusLine QToolButton:pressed, #searchRow QToolButton:pressed { background: #3c3836; }
        #searchRow QLabel#matches { color: #afd787; }
        QLineEdit#find { padding: 0px; border: none; background: transparent; }
        QScrollBar:vertical { width: 10px; background: transparent; margin: 0; }
        QScrollBar::handle:vertical { background: #504945; min-height: 26px; margin: 2px; border-radius: 3px; }
        QScrollBar::handle:vertical:hover { background: #928374; }
        QScrollBar::add-line:vertical, QScrollBar::sub-line:vertical { height: 0; }
        QScrollBar::add-page:vertical, QScrollBar::sub-page:vertical { background: transparent; }
        QToolTip { border: 1px solid #665c54; padding: 4px; color: #ebdbb2; background: #3c3836; }
    )");
}
}
