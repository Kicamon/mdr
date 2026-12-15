#pragma once

#include <cmark-gfm.h>
#include <QHash>
#include <memory>

namespace Typora
{
// The extension must outlive its parser and all nodes from that parser.
struct FreeExtension {
        void operator()(cmark_syntax_extension *extension) const;
};
using Extension = std::unique_ptr<cmark_syntax_extension, FreeExtension>;
Extension extension();

// Only matched markers appear here: start -> style bit, end -> 0.
QHash<cmark_node *, int> pairedStyles(cmark_node *first);
}
