#pragma once

#include <QByteArray>
#include <QSizeF>
#include <QString>

class QColor;
class QFont;

struct MathSvg {
        QByteArray svg;
        QSizeF size;
        qreal baseline = 0;
};

MathSvg renderMath(const QString &tex, const QFont &font, const QColor &color, bool display);
