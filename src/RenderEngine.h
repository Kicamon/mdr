#pragma once

#include "LayoutEngine.h"

struct ReadingState {
        Position anchor, caret, match;
        QString query;
        int copied = -1;
};

namespace RenderEngine
{
void paint(QPainter &painter, const QRect &viewport, LayoutEngine &engine,
           const ReadingState &state);
}
