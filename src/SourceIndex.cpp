#include "MarkdownDocument.h"

#include <algorithm>

void SourceIndex::add(int line, Position position) {
        // Inline images and virtual slices can share a source line.
        if (entries.isEmpty() || entries.last().line != line) {
                entries.append({ line, position });
        }
}

void SourceIndex::finish() {
        // Footnotes are rendered at the end, not where they were defined.
        const auto before = [](const Entry &a, const Entry &b) { return a.line < b.line; };
        const auto start = std::is_sorted_until(entries.begin(), entries.end(), before);
        if (start != entries.end()) {
                std::stable_sort(start, entries.end(), before);
                std::inplace_merge(entries.begin(), start, entries.end(), before);
        }
}

Position SourceIndex::lookup(int line) const {
        if (line < 1 || entries.isEmpty()) {
                return {};
        }
        const auto it =
            std::lower_bound(entries.cbegin(), entries.cend(), line,
                             [](const Entry &entry, int target) { return entry.line < target; });
        // Unrendered lines (blank lines, fences, etc.) use the nearest source
        // line. Prefer the preceding line if both are equally close.
        if (it == entries.cbegin()) {
                return it->position;
        }
        const auto previous = it - 1;
        if (it == entries.cend() || line - previous->line <= it->line - line) {
                return previous->position;
        }
        return it->position;
}
