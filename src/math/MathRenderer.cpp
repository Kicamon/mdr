#include "MathRenderer.h"

#include <QBuffer>
#include <QFontMetricsF>
#include <QHash>
#include <QPainter>
#include <QScopedValueRollback>
#include <QSet>
#include <QSvgGenerator>

#include <algorithm>
#include <utility>

namespace
{

// All positions are in logical pixels, with y = 0 on the local baseline.
struct Box {
        QPainterPath path;
        qreal width = 0;

        QRectF ink() const {
                return path.boundingRect();
        }

        void put(const Box &child, qreal x, qreal y = 0) {
                path.addPath(child.path.translated(x, y));
                width = std::max(width, x + child.width);
        }
};

struct Style {
        qreal em;
        bool display;
};

const QHash<QStringView, QStringView> symbols = {
        { u"alpha", u"α" },
        { u"beta", u"β" },
        { u"gamma", u"γ" },
        { u"delta", u"δ" },
        { u"epsilon", u"ϵ" },
        { u"varepsilon", u"ε" },
        { u"zeta", u"ζ" },
        { u"eta", u"η" },
        { u"theta", u"θ" },
        { u"vartheta", u"ϑ" },
        { u"iota", u"ι" },
        { u"kappa", u"κ" },
        { u"lambda", u"λ" },
        { u"mu", u"μ" },
        { u"nu", u"ν" },
        { u"xi", u"ξ" },
        { u"omicron", u"ο" },
        { u"pi", u"π" },
        { u"varpi", u"ϖ" },
        { u"rho", u"ρ" },
        { u"varrho", u"ϱ" },
        { u"sigma", u"σ" },
        { u"varsigma", u"ς" },
        { u"tau", u"τ" },
        { u"upsilon", u"υ" },
        { u"phi", u"ϕ" },
        { u"varphi", u"φ" },
        { u"chi", u"χ" },
        { u"psi", u"ψ" },
        { u"omega", u"ω" },
        { u"Gamma", u"Γ" },
        { u"Delta", u"Δ" },
        { u"Theta", u"Θ" },
        { u"Lambda", u"Λ" },
        { u"Xi", u"Ξ" },
        { u"Pi", u"Π" },
        { u"Sigma", u"Σ" },
        { u"Upsilon", u"Υ" },
        { u"Phi", u"Φ" },
        { u"Psi", u"Ψ" },
        { u"Omega", u"Ω" },
        { u"infty", u"∞" },
        { u"forall", u"∀" },
        { u"exists", u"∃" },
        { u"partial", u"∂" },
        { u"nabla", u"∇" },
        { u"sum", u"∑" },
        { u"prod", u"∏" },
        { u"int", u"∫" },
        { u"bigcap", u"⋂" },
        { u"bigcup", u"⋃" },
        { u"cap", u"∩" },
        { u"cup", u"∪" },
        { u"in", u"∈" },
        { u"notin", u"∉" },
        { u"subset", u"⊂" },
        { u"subseteq", u"⊆" },
        { u"emptyset", u"∅" },
        { u"pm", u"±" },
        { u"mp", u"∓" },
        { u"times", u"×" },
        { u"cdot", u"⋅" },
        { u"div", u"÷" },
        { u"circ", u"∘" },
        { u"square", u"□" },
        { u"le", u"≤" },
        { u"leq", u"≤" },
        { u"ge", u"≥" },
        { u"geq", u"≥" },
        { u"ne", u"≠" },
        { u"neq", u"≠" },
        { u"ll", u"≪" },
        { u"gg", u"≫" },
        { u"sim", u"∼" },
        { u"approx", u"≈" },
        { u"equiv", u"≡" },
        { u"to", u"→" },
        { u"rightarrow", u"→" },
        { u"leftarrow", u"←" },
        { u"Rightarrow", u"⇒" },
        { u"Longrightarrow", u"⟹" },
        { u"iff", u"⟺" },
        { u"Leftrightarrow", u"⇔" },
        { u"mapsto", u"↦" },
        { u"cdots", u"⋯" },
        { u"dots", u"…" },
        { u"ldots", u"…" },
        { u"lvert", u"|" },
        { u"rvert", u"|" },
        { u"vert", u"|" },
        { u"|", u"‖" },
        { u"lfloor", u"⌊" },
        { u"rfloor", u"⌋" },
        { u"lceil", u"⌈" },
        { u"rceil", u"⌉" },
        { u"langle", u"⟨" },
        { u"rangle", u"⟩" },
};

const QSet<QStringView> largeOps = { u"\\sum", u"\\prod", u"\\bigcap", u"\\bigcup" };
const QSet<QStringView> limitsOps = { u"\\lim", u"\\limsup", u"\\liminf", u"\\sup",
                                      u"\\inf", u"\\max",    u"\\min" };
const QSet<QStringView> functions = { u"\\sin",    u"\\cos",    u"\\tan",    u"\\cot",
                                      u"\\arcsin", u"\\arccos", u"\\arctan", u"\\log",
                                      u"\\ln",     u"\\exp",    u"\\det",    u"\\gcd" };

Box fraction(const Box &num, const Box &den, qreal em, bool bar) {
        Box result;
        const qreal width = std::max(num.width, den.width) + .28 * em;
        const qreal axis = -.25 * em;
        result.width = width;
        result.put(num, (width - num.width) / 2, axis - .16 * em - num.ink().bottom());
        result.put(den, (width - den.width) / 2, axis + .16 * em - den.ink().top());
        if (bar) {
                result.path.addRect(0, axis - .03 * em, width, .06 * em);
        }
        return result;
}

Box root(const Box &body, const Box &index, qreal em) {
        const QRectF bounds = body.ink();
        const qreal top = std::min(bounds.top(), -.55 * em) - .13 * em;
        const qreal bottom = std::max(bounds.bottom(), 0.) + .04 * em;
        const qreal x = std::max(index.width - .23 * em, 0.);
        Box result;
        result.put(index, 0, (top + bottom) / 2 - index.ink().bottom());
        result.put(body, x + .78 * em);
        QPainterPath sign;
        sign.moveTo(x, bottom - .34 * em);
        sign.lineTo(x + .16 * em, bottom - .44 * em);
        sign.lineTo(x + .34 * em, bottom);
        sign.lineTo(x + .66 * em, top);
        sign.lineTo(result.width + .06 * em, top);
        QPainterPathStroker stroke;
        stroke.setWidth(.06 * em);
        result.path.addPath(stroke.createStroke(sign));
        result.width += .12 * em;
        return result;
}

Box scripts(const Box &base, const Box &sub, const Box &sup, bool limits, qreal em) {
        Box result;
        const QRectF bounds = base.ink();
        if (limits) {
                const qreal width = std::max({ base.width, sub.width, sup.width });
                result.put(base, (width - base.width) / 2);
                result.put(sub, (width - sub.width) / 2,
                           bounds.bottom() + .12 * em - sub.ink().top());
                result.put(sup, (width - sup.width) / 2,
                           bounds.top() - .12 * em - sup.ink().bottom());
        } else {
                result = base;
                const qreal x = base.width + .04 * em;
                const qreal up = std::min(-.42 * em, bounds.top() + .27 * em) - sup.ink().bottom();
                const qreal down =
                    std::max({ .23 * em, bounds.bottom(), -.22 * em - sub.ink().top() });
                result.put(sub, x, down);
                result.put(sup, x, up);
        }
        return result;
}

class Parser {
    public:
        Parser(QStringView tex, const QFont &font)
            : input(tex)
            , font(font)
            , metrics(font) {
        }

        Box parse(bool display) {
                Box result = row({ qreal(font.pixelSize()), display });
                return failed ? Box{} : result;
        }

    private:
        QStringView input;
        const QFont &font;
        QFontMetricsF metrics;
        int depth = 0;
        bool failed = false;

        QStringView peek() {
                while (!input.isEmpty() && input.front().isSpace()) {
                        input = input.sliced(1);
                }
                if (input.size() < 2) {
                        return input;
                }
                if (input.front() != u'\\') {
                        return input.first(
                            input.front().isHighSurrogate() && input[1].isLowSurrogate() ? 2 : 1);
                }
                qsizetype length = 1;
                while (length < input.size()) {
                        const QChar ch = input[length];
                        if (ch.unicode() > 127 || !ch.isLetter()) {
                                break;
                        }
                        ++length;
                }
                return input.first(std::max<qsizetype>(length, 2));
        }

        QStringView take() {
                const auto token = peek();
                input = input.sliced(token.size());
                return token;
        }

        bool accept(QStringView token) {
                if (peek() != token) {
                        return false;
                }
                input = input.sliced(token.size());
                return true;
        }

        Style smaller(Style style) const {
                return { std::max(.5 * font.pixelSize(), .72 * style.em), false };
        }

        Box text(QStringView value, qreal em, qreal gap = 0) const {
                Box box;
                const QString string = value.toString();
                const qreal scale = em / font.pixelSize();
                box.path.addText(0, 0, font, string);
                box.path = QTransform(scale, 0, 0, scale, gap, 0).map(box.path);
                box.width = metrics.horizontalAdvance(string) * scale + 2 * gap;
                return box;
        }

        Box symbol(QStringView token, Style style) const {
                const qreal em = style.em;
                if (functions.contains(token) || limitsOps.contains(token)) {
                        return text(token.sliced(1), em, .07 * em);
                }
                QStringView value = token;
                if (token.startsWith(u'\\') && token.size() > 1) {
                        const auto name = token.sliced(1);
                        if (name.size() == 1 && QStringView(u"{}%$#_&").contains(name)) {
                                value = name;
                        } else {
                                value = symbols.value(name, token);
                        }
                } else if (token == u"-") {
                        value = u"−";
                }
                if (style.display && (largeOps.contains(token) || token == u"\\int")) {
                        return text(value, 1.35 * em, .06 * em);
                }
                const bool op = value.size() == 1 &&
                                QStringView(u"=+−<>≤≥≠≪≫≈∼≡∈∉⊂⊆∩∪±∓×⋅÷→←⇒⟹⟺⇔↦").contains(value);
                return text(value, em, op ? .12 * em : 0);
        }

        Box fenced(QStringView left, const Box &body, QStringView right, Style style) const {
                const QRectF bounds = body.ink();
                const auto fence = [&](QStringView token) {
                        if (token == u".") {
                                return Box{};
                        }
                        Box box = symbol(token, style);
                        const QRectF ink = box.ink();
                        if (ink.height() > 0 && bounds.height() > ink.height() - .12 * style.em) {
                                const qreal scale =
                                    (bounds.height() + .12 * style.em) / ink.height();
                                const qreal shift = bounds.center().y() - scale * ink.center().y();
                                box.path = QTransform(1, 0, 0, scale, 0, shift).map(box.path);
                        }
                        return box;
                };
                Box result = fence(left);
                result.put(body, result.width);
                result.put(fence(right), result.width);
                return result;
        }

        Box cases(Style style) {
                int rows = 0;
                qreal top = 0;
                const qreal gap = .35 * style.em;
                Box stack;
                while (!failed && rows < 64) {
                        auto line = row(style, {}, true);
                        if (failed) {
                                return {};
                        }
                        if (line.path.isEmpty() && !input.startsWith(u"\\end")) {
                                break;
                        }
                        if (!line.path.isEmpty()) {
                                const auto ink = line.ink();
                                stack.put(line, 0, top - ink.top());
                                top += ink.height() + gap;
                                if (stack.path.elementCount() > 65536) {
                                        break;
                                }
                                ++rows;
                        }
                        if (accept(u"\\\\")) {
                                continue;
                        }
                        if (input.startsWith(u"\\end{cases}")) {
                                input = input.sliced(QStringView(u"\\end{cases}").size());
                                stack.path.translate(0, -(top - gap) / 2 - .25 * style.em);
                                return fenced(u"\\{", stack, u".", style);
                        }
                        break;
                }
                failed = true;
                return {};
        }

        Box atom(Style style) {
                if (failed || depth >= 32 || peek().isEmpty() || peek() == u"}") {
                        failed = true;
                        return {};
                }
                QScopedValueRollback guard(depth, depth + 1);
                const auto token = take();
                const qreal em = style.em;
                if (token == u"{") {
                        return row(style, u"}");
                }
                if (token == u"\\begin" && input.startsWith(u"{cases}")) {
                        input = input.sliced(7);
                        return cases(style);
                }
                if (token == u"\\mathbb") {
                        const bool grouped = accept(u"{");
                        const auto name = take();
                        if (grouped && !accept(u"}")) {
                                failed = true;
                        }
                        const int index = QStringView(u"CNQRZ").indexOf(name);
                        if (name.size() == 1 && index >= 0) {
                                return text(QStringView(u"ℂℕℚℝℤ").sliced(index, 1), em);
                        }
                        return text(name, em);
                }
                if (token == u"\\left") {
                        const auto left = take();
                        const auto body = row(style, u"\\right");
                        const auto right = take();
                        if (left.isEmpty() || right.isEmpty()) {
                                failed = true;
                        }
                        return fenced(left, body, right, style);
                }
                if (token == u"\\frac" || token == u"\\dfrac" || token == u"\\tfrac" ||
                    token == u"\\binom") {
                        const bool full = token == u"\\dfrac" ||
                                          (token != u"\\tfrac" && style.display);
                        const Style child = full ? Style{ em, false } : smaller(style);
                        const auto num = atom(child);
                        const auto den = atom(child);
                        const auto stack = fraction(num, den, em, token != u"\\binom");
                        return token == u"\\binom" ? fenced(u"(", stack, u")", style) : stack;
                }
                if (token == u"\\sqrt") {
                        Box index;
                        if (accept(u"[")) {
                                index = row(smaller(smaller(style)), u"]");
                        }
                        return root(atom(style), index, em);
                }
                if (token == u"\\text" && accept(u"{")) {
                        const auto end = input.indexOf(u'}');
                        if (end < 0) {
                                failed = true;
                                return {};
                        }
                        const auto value = input.first(end);
                        input = input.sliced(end + 1);
                        return text(value, em);
                }
                if (token == u"\\not" && accept(u"\\to")) {
                        return text(u"↛", em, .12 * em);
                }
                if (token == u"\\quad" || token == u"\\qquad") {
                        return { {}, token == u"\\quad" ? em : 2 * em };
                }
                if (token == u"\\ " || token == u"\\," || token == u"\\;") {
                        return { {}, token == u"\\," ? em / 6 : em / 3 };
                }
                return symbol(token, style);
        }

        Box row(Style style, QStringView end = {}, bool inCases = false) {
                Box result;
                while (!failed && !peek().isEmpty() && peek() != end) {
                        const auto token = peek();
                        if (inCases && (token == u"\\\\" || token == u"\\end")) {
                                break;
                        }
                        if (inCases && accept(u"&")) {
                                result.width += style.em;
                                continue;
                        }
                        const Box base = atom(style);
                        bool limits = style.display &&
                                      (largeOps.contains(token) || limitsOps.contains(token));
                        if (accept(u"\\limits")) {
                                limits = true;
                        } else if (accept(u"\\nolimits")) {
                                limits = false;
                        }
                        if (peek() == u"_" || peek() == u"^") {
                                Box sub, sup;
                                const auto marker = take();
                                (marker == u"_" ? sub : sup) = atom(smaller(style));
                                if (accept(marker == u"_" ? u"^" : u"_")) {
                                        (marker == u"_" ? sup : sub) = atom(smaller(style));
                                }
                                result.put(scripts(base, sub, sup, limits, style.em), result.width);
                        } else {
                                result.put(base, result.width);
                        }
                        if (result.width > 16384 || result.path.elementCount() > 65536) {
                                failed = true;
                        }
                }
                if (!end.isEmpty() && !accept(end)) {
                        failed = true;
                }
                return result;
        }
};

} // namespace

MathPath layoutMath(QStringView tex, const QFont &font, bool display) {
        if (tex.isEmpty() || tex.size() > 2048 || font.pixelSize() < 1 || font.pixelSize() > 512) {
                return {};
        }
        Box box = Parser(tex, font).parse(display);
        if (box.path.isEmpty()) {
                return {};
        }

        const QRectF ink = box.ink();
        const qreal left = std::min(ink.left(), 0.) - 1;
        const qreal top = std::min(ink.top(), 0.) - 1;
        const QSize size(qCeil(std::max(box.width, ink.right()) - left + 1),
                         qCeil(std::max(ink.bottom(), 0.) - top + 1));
        if (size.width() > 16384 || size.height() > 16384) {
                return {};
        }

        box.path.setFillRule(Qt::WindingFill);
        box.path.translate(-left, -top);
        return { std::move(box.path), size, -top };
}

MathSvg renderMath(const QString &tex, const QFont &font, const QColor &color, bool display) {
        const auto drawing = layoutMath(tex, font, display);
        if (drawing.path.isEmpty()) {
                return {};
        }
        MathSvg result;
        QBuffer buffer(&result.svg);
        if (!buffer.open(QIODevice::WriteOnly)) {
                return {};
        }
        QSvgGenerator generator;
        generator.setOutputDevice(&buffer);
        generator.setSize(drawing.size);
        generator.setViewBox(QRect(QPoint(), drawing.size));
        QPainter painter;
        if (!painter.begin(&generator)) {
                return {};
        }
        painter.fillPath(drawing.path, color);
        if (!painter.end()) {
                return {};
        }
        result.size = drawing.size;
        result.baseline = drawing.baseline;
        return result;
}
