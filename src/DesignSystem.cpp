#include "DesignSystem.h"

#include <QApplication>
#include <QPalette>
#include <QStyleFactory>
#include <algorithm>

namespace Design
{
static QFont font(const QStringList &families, int size, bool bold = false) {
        QFont result;
        result.setFamilies(families);
        result.setPixelSize(size);
        result.setBold(bold);
        return result;
}

QFont body(int level) {
        static const QStringList families{ "PT Serif", "Liberation Serif", "Source Han Sans SC",
                                           "Noto Sans CJK SC", "DejaVu Serif" };
        static const QFont faces[]{ font(families, BodySize), font(families, 30),
                                    font(families, 23, true), font(families, 21),
                                    font(families, 18, true), font(families, 16, true),
                                    font(families, 16, true) };
        return faces[std::clamp(level, 0, 6)];
}

QFont ui(int size, bool bold) {
        static const QStringList families{ "Inter", "Noto Sans", "Source Han Sans SC",
                                           "Noto Sans CJK SC", "DejaVu Sans" };
        return font(families, size, bold);
}

QFont mono(int size) {
        static const QStringList families{ "Maple Mono", "JetBrains Mono", "DejaVu Sans Mono",
                                           "Source Han Sans SC", "Noto Sans CJK SC" };
        static const QFont code = font(families, CodeSize), small = font(families, SmallSize);
        return size == CodeSize ? code : size == SmallSize ? small : font(families, size);
}

QFont status(bool bold) {
        auto result = mono(StatusSize);
        result.setBold(bold);
        result.setItalic(true);
        return result;
}

QFont math(int size) {
        static const QStringList families{ "DejaVu Math TeX Gyre", "Cambria Math", "Noto Sans Math",
                                           "DejaVu Serif", "Source Han Sans SC" };
        return font(families, size);
}

QColor syntax(CodeHighlighter::Token token) {
        using enum CodeHighlighter::Token;
        switch (token) {
        case Keyword:
                return QColor(0xc792ea);
        case Operator:
                return QColor(0x89ddff);
        case Number:
                return QColor(0xf07178);
        case Function:
                return QColor(0x82aaff);
        case String:
                return QColor(0xc3e88d);
        case Comment:
                return QColor(0x929292);
        case Type:
                return QColor(0xdecb6b);
        case Builtin:
                return QColor(0xffcb6b);
        case Constant:
                return QColor(0xf78c6c);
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
