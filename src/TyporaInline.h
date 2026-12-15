#pragma once

#include <cmark-gfm.h>
#include <QHash>
#include <QString>
#include <memory>

namespace Typora
{
// The extension must outlive its parser and all nodes from that parser.
struct FreeExtension {
        void operator()(cmark_syntax_extension *extension) const;
};
using Extension = std::unique_ptr<cmark_syntax_extension, FreeExtension>;
Extension extension();

struct Format {
        int style = 0;
        QString href;
};
// Only paired markers participate. An empty format restores the enclosing one.
using Markers = QHash<cmark_node *, Format>;
Markers pairedStyles(cmark_node *first);
}
