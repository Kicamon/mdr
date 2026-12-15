#pragma once

#include <QByteArray>
#include <QPainterPath>
#include <QSize>
#include <QString>

class QColor;
class QFont;

struct MathPath {
        QPainterPath path;
        QSize size;
        qreal baseline = 0;
};

MathPath layoutMath(QStringView tex, const QFont &font, bool display);

struct MathSvg {
        QByteArray svg;
        QSizeF size;
        qreal baseline = 0;
};

MathSvg renderMath(const QString &tex, const QFont &font, const QColor &color, bool display);
