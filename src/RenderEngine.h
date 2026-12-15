#pragma once

#include "LayoutEngine.h"

struct ReadingState {
        Position anchor, caret;
        std::vector<Position> matches;
        int current = -1, matchLength = 0;
        int copied = -1;
};

namespace RenderEngine
{
void paint(QPainter &painter, const QRect &viewport, LayoutEngine &engine,
           const ReadingState &state);
}
