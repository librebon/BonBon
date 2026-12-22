#include "TextRuns.h"
#include <QFontMetricsF>
#include <QGlyphRun>
#include <QJsonObject>
#include <QRawFont>
#include <QTextCharFormat>
#include <QTextOption>
#include <QtMath>
#include <algorithm>

QFont TextCharStyle::toFont(TextAA aa) const {
    QFont f(fontFamily);
    f.setPixelSize(qMax(1, qRound(fontSize)));
    f.setBold(bold);
    f.setItalic(italic);
    f.setUnderline(underline);
    if (!qFuzzyIsNull(kerning)) f.setLetterSpacing(QFont::AbsoluteSpacing, kerning / 100.0 * fontSize);
    if (!qFuzzyCompare(hScale, 100.0)) f.setStretch(qBound(1, qRound(hScale), 4000));
    int strat = QFont::NoSubpixelAntialias;
    switch (aa) {
    case TextAA::None:   strat = QFont::NoAntialias; f.setHintingPreference(QFont::PreferFullHinting); break;
    case TextAA::Crisp:  strat |= QFont::PreferAntialias; f.setHintingPreference(QFont::PreferFullHinting); break;
    case TextAA::Strong: strat |= QFont::PreferAntialias; f.setHintingPreference(QFont::PreferVerticalHinting); break;
    case TextAA::Smooth: strat |= QFont::PreferAntialias; f.setHintingPreference(QFont::PreferNoHinting); break;
    case TextAA::System: strat = QFont::PreferDefault; f.setHintingPreference(QFont::PreferDefaultHinting); break;
    }
    f.setStyleStrategy(QFont::StyleStrategy(strat));
    return f;
}

namespace textruns {

TextCharStyle baseStyle(const VObject &o) {
    TextCharStyle st;
    st.fontFamily = o.fontFamily;
    st.fontSize = o.fontSize;
    st.bold = o.bold;
    st.italic = o.italic;
    st.underline = o.underline;
    st.kerning = o.kerning;
    st.hScale = o.hScale;
    st.baselineShift = o.baselineShift;
    st.color = o.fill;
    return st;
}

TextCharStyle resolveRun(const VObject &o, const TextRun &r) {
    TextCharStyle st = baseStyle(o);
    if (!r.fontFamily.isEmpty()) st.fontFamily = r.fontFamily;
    if (r.fontSize > 0) st.fontSize = r.fontSize;
    if (r.bold >= 0) st.bold = (r.bold != 0);
    if (r.italic >= 0) st.italic = (r.italic != 0);
    if (r.underline >= 0) st.underline = (r.underline != 0);
    if (r.hasKerning) st.kerning = r.kerning;
    if (r.hasHScale) st.hScale = r.hScale;
    if (r.hasBaselineShift) st.baselineShift = r.baselineShift;
    if (r.color.isValid()) st.color = r.color;
    return st;
}

TextRun runFromStyle(const VObject &o, const TextCharStyle &st, int start, int length) {
    TextRun r;
    r.start = start;
    r.length = length;
    if (st.fontFamily != o.fontFamily) r.fontFamily = st.fontFamily;
    if (!qFuzzyCompare(st.fontSize + 1.0, o.fontSize + 1.0)) r.fontSize = st.fontSize;
    if (st.bold != o.bold) r.bold = st.bold ? 1 : 0;
    if (st.italic != o.italic) r.italic = st.italic ? 1 : 0;
    if (st.underline != o.underline) r.underline = st.underline ? 1 : 0;
    if (!qFuzzyCompare(st.kerning + 1000.0, o.kerning + 1000.0)) { r.hasKerning = true; r.kerning = st.kerning; }
    if (!qFuzzyCompare(st.hScale + 1000.0, o.hScale + 1000.0)) { r.hasHScale = true; r.hScale = st.hScale; }
    if (!qFuzzyCompare(st.baselineShift + 1000.0, o.baselineShift + 1000.0)) { r.hasBaselineShift = true; r.baselineShift = st.baselineShift; }
    if (st.color.isValid() && st.color != o.fill) r.color = st.color;
    return r;
}

static void stripRedundant(const VObject &o, TextRun &r) {
    if (r.fontFamily == o.fontFamily) r.fontFamily.clear();
    if (r.fontSize > 0 && qFuzzyCompare(r.fontSize + 1.0, o.fontSize + 1.0)) r.fontSize = 0;
    if (r.bold >= 0 && (r.bold != 0) == o.bold) r.bold = -1;
    if (r.italic >= 0 && (r.italic != 0) == o.italic) r.italic = -1;
    if (r.underline >= 0 && (r.underline != 0) == o.underline) r.underline = -1;
    if (r.hasKerning && qFuzzyCompare(r.kerning + 1000.0, o.kerning + 1000.0)) { r.hasKerning = false; r.kerning = 0; }
    if (r.hasHScale && qFuzzyCompare(r.hScale + 1000.0, o.hScale + 1000.0)) { r.hasHScale = false; r.hScale = 100; }
    if (r.hasBaselineShift && qFuzzyCompare(r.baselineShift + 1000.0, o.baselineShift + 1000.0)) { r.hasBaselineShift = false; r.baselineShift = 0; }
    if (r.color.isValid() && r.color == o.fill) r.color = QColor();
}

void normalize(VObject &o) {
    const int n = o.text.size();
    if (n <= 0 || o.textRuns.isEmpty()) {
        o.textRuns.clear();
        return;
    }
    // Collect boundary points from clamped runs
    QVector<int> pts;
    pts.reserve(o.textRuns.size() * 2 + 2);
    QVector<TextRun> valid;
    valid.reserve(o.textRuns.size());
    for (TextRun r : o.textRuns) {
        if (r.length <= 0) continue;
        const int s = qBound(0, r.start, n);
        const int e = qBound(0, r.start + r.length, n);
        if (e <= s) continue;
        r.start = s;
        r.length = e - s;
        stripRedundant(o, r);
        if (r.isDefault()) continue;
        pts.append(s);
        pts.append(e);
        valid.append(r);
    }
    if (valid.isEmpty()) {
        o.textRuns.clear();
        return;
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    QVector<TextRun> out;
    out.reserve(pts.size());
    for (int i = 0; i + 1 < pts.size(); ++i) {
        const int s = pts[i];
        const int e = pts[i + 1];
        if (e <= s) continue;
        // Later run overrides earlier run on overlap
        TextCharStyle st = baseStyle(o);
        bool touched = false;
        for (const TextRun &r : valid) {
            if (r.start <= s && r.start + r.length >= e) {
                if (!r.fontFamily.isEmpty()) st.fontFamily = r.fontFamily;
                if (r.fontSize > 0) st.fontSize = r.fontSize;
                if (r.bold >= 0) st.bold = (r.bold != 0);
                if (r.italic >= 0) st.italic = (r.italic != 0);
                if (r.underline >= 0) st.underline = (r.underline != 0);
                if (r.hasKerning) st.kerning = r.kerning;
                if (r.hasHScale) st.hScale = r.hScale;
                if (r.hasBaselineShift) st.baselineShift = r.baselineShift;
                if (r.color.isValid()) st.color = r.color;
                touched = true;
            }
        }
        if (!touched) continue;
        TextRun nr = runFromStyle(o, st, s, e - s);
        if (nr.isDefault()) continue;
        if (!out.isEmpty() && out.last().start + out.last().length == nr.start && out.last().sameStyle(nr)) {
            out.last().length += nr.length;
        } else {
            out.append(nr);
        }
    }
    o.textRuns = std::move(out);
}

TextCharStyle styleAt(const VObject &o, int pos) {
    const int n = o.text.size();
    if (n <= 0 || o.textRuns.isEmpty()) return baseStyle(o);
    const int idx = qBound(0, pos, n - 1);
    for (const TextRun &r : o.textRuns) {
        if (idx >= r.start && idx < r.start + r.length) return resolveRun(o, r);
    }
    return baseStyle(o);
}

void applyPatchToStyle(TextCharStyle &st, const TextStylePatch &patch) {
    if (patch.setFontFamily && !patch.fontFamily.isEmpty()) st.fontFamily = patch.fontFamily;
    if (patch.setFontSize && patch.fontSize > 0) st.fontSize = patch.fontSize;
    if (patch.setBold) st.bold = patch.bold;
    if (patch.setItalic) st.italic = patch.italic;
    if (patch.setUnderline) st.underline = patch.underline;
    if (patch.setKerning) st.kerning = patch.kerning;
    if (patch.setHScale) st.hScale = patch.hScale;
    if (patch.setBaselineShift) st.baselineShift = patch.baselineShift;
    if (patch.setColor && patch.color.isValid()) st.color = patch.color;
}

TextStyleSummary summarizeStyle(const TextCharStyle &st) {
    TextStyleSummary s;
    s.style = st;
    return s;
}

TextStyleSummary summarizeRange(const VObject &o, int start, int len) {
    const int n = o.text.size();
    if (n <= 0) return summarizeStyle(baseStyle(o));
    if (len <= 0) {
        const int idx = start > 0 ? qMin(start - 1, n - 1) : 0;
        return summarizeStyle(styleAt(o, idx));
    }
    const int s = qBound(0, start, n);
    const int e = qBound(s, start + len, n);
    if (e <= s) return summarizeStyle(styleAt(o, qMax(0, s - 1)));

    // Build sorted boundary points within [s, e]
    QVector<int> pts;
    pts.append(s);
    pts.append(e);
    for (const TextRun &r : o.textRuns) {
        const int rs = qMax(s, r.start);
        const int re = qMin(e, r.start + r.length);
        if (re > rs) {
            pts.append(rs);
            pts.append(re);
        }
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    TextStyleSummary sum;
    bool first = true;
    for (int i = 0; i + 1 < pts.size(); ++i) {
        if (pts[i + 1] <= pts[i]) continue;
        const TextCharStyle st = styleAt(o, pts[i]);
        if (first) {
            sum.style = st;
            first = false;
        } else {
            if (st.fontFamily != sum.style.fontFamily) sum.mixedFontFamily = true;
            if (!qFuzzyCompare(st.fontSize + 1.0, sum.style.fontSize + 1.0)) sum.mixedFontSize = true;
            if (st.bold != sum.style.bold) sum.mixedBold = true;
            if (st.italic != sum.style.italic) sum.mixedItalic = true;
            if (st.underline != sum.style.underline) sum.mixedUnderline = true;
            if (!qFuzzyCompare(st.kerning + 1000.0, sum.style.kerning + 1000.0)) sum.mixedKerning = true;
            if (!qFuzzyCompare(st.hScale + 1000.0, sum.style.hScale + 1000.0)) sum.mixedHScale = true;
            if (!qFuzzyCompare(st.baselineShift + 1000.0, sum.style.baselineShift + 1000.0)) sum.mixedBaselineShift = true;
            if (st.color != sum.style.color) sum.mixedColor = true;
        }
    }
    return sum;
}

void insertText(VObject &o, int pos, const QString &str, const TextCharStyle *typingStyle) {
    if (str.isEmpty()) return;
    const int n = o.text.size();
    pos = qBound(0, pos, n);
    const int insLen = str.size();
    const TextCharStyle st = typingStyle ? *typingStyle : (pos > 0 ? styleAt(o, pos - 1) : (n > 0 ? styleAt(o, 0) : baseStyle(o)));

    o.text.insert(pos, str);

    QVector<TextRun> next;
    next.reserve(o.textRuns.size() + 2);
    for (const TextRun &r : o.textRuns) {
        const int rs = r.start;
        const int re = r.start + r.length;
        if (re <= pos) {
            next.append(r);
        } else if (rs >= pos) {
            TextRun shifted = r;
            shifted.start += insLen;
            next.append(shifted);
        } else {
            // Split run across insertion point
            TextRun left = r;
            left.length = pos - rs;
            next.append(left);
            TextRun right = r;
            right.start = pos + insLen;
            right.length = re - pos;
            next.append(right);
        }
    }
    TextRun inserted = runFromStyle(o, st, pos, insLen);
    if (!inserted.isDefault()) next.append(inserted);
    o.textRuns = std::move(next);
    normalize(o);
}

void eraseRange(VObject &o, int start, int len) {
    if (len <= 0 || o.text.isEmpty()) return;
    const int n = o.text.size();
    const int s = qBound(0, start, n);
    const int e = qBound(s, start + len, n);
    const int delLen = e - s;
    if (delLen <= 0) return;

    o.text.remove(s, delLen);

    QVector<TextRun> next;
    next.reserve(o.textRuns.size());
    for (const TextRun &r : o.textRuns) {
        const int rs = r.start;
        const int re = r.start + r.length;
        if (re <= s) {
            next.append(r);
        } else if (rs >= e) {
            TextRun shifted = r;
            shifted.start -= delLen;
            next.append(shifted);
        } else {
            // Partial overlap
            if (rs < s) {
                TextRun left = r;
                left.length = s - rs;
                next.append(left);
            }
            if (re > e) {
                TextRun right = r;
                right.start = s;
                right.length = re - e;
                next.append(right);
            }
        }
    }
    o.textRuns = std::move(next);
    normalize(o);
}

void applyStyle(VObject &o, int start, int len, const TextStylePatch &patch) {
    if (len <= 0 || patch.isEmpty() || o.text.isEmpty()) return;
    const int n = o.text.size();
    const int s = qBound(0, start, n);
    const int e = qBound(s, start + len, n);
    if (e <= s) return;

    // Collect boundary points inside [s, e]
    QVector<int> pts;
    pts.append(s);
    pts.append(e);
    for (const TextRun &r : o.textRuns) {
        const int rs = qMax(s, r.start);
        const int re = qMin(e, r.start + r.length);
        if (re > rs) {
            pts.append(rs);
            pts.append(re);
        }
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    // Build updated runs for every segment in [s, e)
    QVector<TextRun> patched;
    for (int i = 0; i + 1 < pts.size(); ++i) {
        const int segS = pts[i];
        const int segE = pts[i + 1];
        if (segE <= segS) continue;
        TextCharStyle st = styleAt(o, segS);
        applyPatchToStyle(st, patch);
        TextRun nr = runFromStyle(o, st, segS, segE - segS);
        patched.append(nr);
    }

    // Keep parts of existing runs outside [s, e)
    QVector<TextRun> next;
    next.reserve(o.textRuns.size() + patched.size());
    for (const TextRun &r : o.textRuns) {
        const int rs = r.start;
        const int re = r.start + r.length;
        if (re <= s || rs >= e) {
            next.append(r);
        } else {
            if (rs < s) {
                TextRun left = r;
                left.length = s - rs;
                next.append(left);
            }
            if (re > e) {
                TextRun right = r;
                right.start = e;
                right.length = re - e;
                next.append(right);
            }
        }
    }
    for (const TextRun &nr : patched) {
        if (!nr.isDefault()) next.append(nr);
    }
    o.textRuns = std::move(next);
    normalize(o);
}

void applyWholeObjectProperty(VObject &o, const TextStylePatch &patch) {
    if (patch.isEmpty()) return;
    if (patch.setFontFamily && !patch.fontFamily.isEmpty()) o.fontFamily = patch.fontFamily;
    if (patch.setFontSize && patch.fontSize > 0) o.fontSize = patch.fontSize;
    if (patch.setBold) o.bold = patch.bold;
    if (patch.setItalic) o.italic = patch.italic;
    if (patch.setUnderline) o.underline = patch.underline;
    if (patch.setKerning) o.kerning = patch.kerning;
    if (patch.setHScale) o.hScale = patch.hScale;
    if (patch.setBaselineShift) o.baselineShift = patch.baselineShift;
    if (patch.setColor && patch.color.isValid()) { o.fill = patch.color; o.fillOn = true; }

    for (TextRun &r : o.textRuns) {
        if (patch.setFontFamily) r.fontFamily.clear();
        if (patch.setFontSize) r.fontSize = 0;
        if (patch.setBold) r.bold = -1;
        if (patch.setItalic) r.italic = -1;
        if (patch.setUnderline) r.underline = -1;
        if (patch.setKerning) { r.hasKerning = false; r.kerning = 0; }
        if (patch.setHScale) { r.hasHScale = false; r.hScale = 100; }
        if (patch.setBaselineShift) { r.hasBaselineShift = false; r.baselineShift = 0; }
        if (patch.setColor) r.color = QColor();
    }
    normalize(o);
}

void scaleFontSizes(VObject &o, double factor) {
    if (factor <= 0) return;
    o.fontSize = qMax(1.0, o.fontSize * factor);
    for (TextRun &r : o.textRuns) {
        if (r.fontSize > 0) r.fontSize = qMax(1.0, r.fontSize * factor);
    }
    normalize(o);
}

void clearRunColors(VObject &o) {
    for (TextRun &r : o.textRuns) r.color = QColor();
    normalize(o);
}

void clearRunTextProps(VObject &o) {
    for (TextRun &r : o.textRuns) {
        r.fontFamily.clear();
        r.fontSize = 0;
        r.bold = r.italic = r.underline = -1;
        r.hasKerning = r.hasHScale = r.hasBaselineShift = false;
        r.kerning = r.baselineShift = 0;
        r.hScale = 100;
    }
    normalize(o);
}

QVector<TextRun> extractRuns(const VObject &o, int start, int len) {
    QVector<TextRun> out;
    const int n = o.text.size();
    const int s = qBound(0, start, n);
    const int e = qBound(s, start + len, n);
    if (e <= s) return out;

    QVector<int> pts;
    pts.append(s);
    pts.append(e);
    for (const TextRun &r : o.textRuns) {
        const int rs = qMax(s, r.start);
        const int re = qMin(e, r.start + r.length);
        if (re > rs) { pts.append(rs); pts.append(re); }
    }
    std::sort(pts.begin(), pts.end());
    pts.erase(std::unique(pts.begin(), pts.end()), pts.end());

    for (int i = 0; i + 1 < pts.size(); ++i) {
        if (pts[i + 1] <= pts[i]) continue;
        const TextCharStyle st = styleAt(o, pts[i]);
        // Store fully resolved attributes so pasting into another text object preserves them
        TextRun r;
        r.start = pts[i] - s;
        r.length = pts[i + 1] - pts[i];
        r.fontFamily = st.fontFamily;
        r.fontSize = st.fontSize;
        r.bold = st.bold ? 1 : 0;
        r.italic = st.italic ? 1 : 0;
        r.underline = st.underline ? 1 : 0;
        r.hasKerning = true; r.kerning = st.kerning;
        r.hasHScale = true; r.hScale = st.hScale;
        r.hasBaselineShift = true; r.baselineShift = st.baselineShift;
        r.color = st.color;
        if (!out.isEmpty() && out.last().start + out.last().length == r.start && out.last().sameStyle(r)) {
            out.last().length += r.length;
        } else {
            out.append(r);
        }
    }
    return out;
}

void insertRichText(VObject &o, int pos, const QString &str, const QVector<TextRun> &runs) {
    if (str.isEmpty()) return;
    const int n = o.text.size();
    pos = qBound(0, pos, n);
    if (runs.isEmpty()) {
        insertText(o, pos, str, nullptr);
        return;
    }
    const int insLen = str.size();
    const TextCharStyle fallbackSt = (pos > 0 ? styleAt(o, pos - 1) : (n > 0 ? styleAt(o, 0) : baseStyle(o)));
    o.text.insert(pos, str);

    QVector<TextRun> next;
    next.reserve(o.textRuns.size() + runs.size() + 2);
    for (const TextRun &r : o.textRuns) {
        const int rs = r.start;
        const int re = r.start + r.length;
        if (re <= pos) {
            next.append(r);
        } else if (rs >= pos) {
            TextRun shifted = r;
            shifted.start += insLen;
            next.append(shifted);
        } else {
            TextRun left = r;
            left.length = pos - rs;
            next.append(left);
            TextRun right = r;
            right.start = pos + insLen;
            right.length = re - pos;
            next.append(right);
        }
    }

    QVector<TextRun> pasted;
    pasted.reserve(runs.size());
    for (TextRun r : runs) {
        if (r.length <= 0) continue;
        const int rs = qBound(0, r.start, insLen);
        const int re = qBound(rs, r.start + r.length, insLen);
        if (re <= rs) continue;
        r.start = rs;
        r.length = re - rs;
        pasted.append(r);
    }
    std::stable_sort(pasted.begin(), pasted.end(), [](const TextRun &a, const TextRun &b) {
        return a.start < b.start;
    });

    int cur = 0;
    for (const TextRun &r : pasted) {
        const int rs = qMax(cur, r.start);
        const int re = r.start + r.length;
        if (re <= rs) continue;
        if (rs > cur) {
            TextRun gap = runFromStyle(o, fallbackSt, pos + cur, rs - cur);
            if (!gap.isDefault()) next.append(gap);
        }
        TextCharStyle st = fallbackSt;
        if (!r.fontFamily.isEmpty()) st.fontFamily = r.fontFamily;
        if (r.fontSize > 0) st.fontSize = r.fontSize;
        if (r.bold >= 0) st.bold = (r.bold != 0);
        if (r.italic >= 0) st.italic = (r.italic != 0);
        if (r.underline >= 0) st.underline = (r.underline != 0);
        if (r.hasKerning) st.kerning = r.kerning;
        if (r.hasHScale) st.hScale = r.hScale;
        if (r.hasBaselineShift) st.baselineShift = r.baselineShift;
        if (r.color.isValid()) st.color = r.color;
        TextRun nr = runFromStyle(o, st, pos + rs, re - rs);
        if (!nr.isDefault()) next.append(nr);
        cur = re;
    }
    if (cur < insLen) {
        TextRun tail = runFromStyle(o, fallbackSt, pos + cur, insLen - cur);
        if (!tail.isDefault()) next.append(tail);
    }

    o.textRuns = std::move(next);
    normalize(o);
}

QJsonArray runsToJson(const QVector<TextRun> &runs) {
    QJsonArray arr;
    for (const TextRun &r : runs) {
        if (r.length <= 0 || r.isDefault()) continue;
        QJsonObject j;
        j[QStringLiteral("s")] = r.start;
        j[QStringLiteral("l")] = r.length;
        if (!r.fontFamily.isEmpty()) j[QStringLiteral("font")] = r.fontFamily;
        if (r.fontSize > 0) j[QStringLiteral("fontSize")] = r.fontSize;
        if (r.bold >= 0) j[QStringLiteral("bold")] = (r.bold != 0);
        if (r.italic >= 0) j[QStringLiteral("italic")] = (r.italic != 0);
        if (r.underline >= 0) j[QStringLiteral("underline")] = (r.underline != 0);
        if (r.hasKerning) j[QStringLiteral("kerning")] = r.kerning;
        if (r.hasHScale) j[QStringLiteral("hScale")] = r.hScale;
        if (r.hasBaselineShift) j[QStringLiteral("baselineShift")] = r.baselineShift;
        if (r.color.isValid()) j[QStringLiteral("color")] = r.color.name(QColor::HexArgb);
        arr.append(j);
    }
    return arr;
}

QVector<TextRun> runsFromJson(const QJsonArray &arr) {
    QVector<TextRun> out;
    out.reserve(arr.size());
    for (const QJsonValue &v : arr) {
        if (!v.isObject()) continue;
        const QJsonObject j = v.toObject();
        TextRun r;
        r.start = j[QStringLiteral("s")].toInt(-1);
        r.length = j[QStringLiteral("l")].toInt(0);
        if (r.start < 0 || r.length <= 0) continue;
        if (j.contains(QStringLiteral("font"))) r.fontFamily = j[QStringLiteral("font")].toString();
        if (j.contains(QStringLiteral("fontSize"))) r.fontSize = qMax(0.0, j[QStringLiteral("fontSize")].toDouble(0));
        if (j.contains(QStringLiteral("bold"))) r.bold = j[QStringLiteral("bold")].toBool() ? 1 : 0;
        if (j.contains(QStringLiteral("italic"))) r.italic = j[QStringLiteral("italic")].toBool() ? 1 : 0;
        if (j.contains(QStringLiteral("underline"))) r.underline = j[QStringLiteral("underline")].toBool() ? 1 : 0;
        if (j.contains(QStringLiteral("kerning"))) { r.hasKerning = true; r.kerning = j[QStringLiteral("kerning")].toDouble(0); }
        if (j.contains(QStringLiteral("hScale"))) { r.hasHScale = true; r.hScale = j[QStringLiteral("hScale")].toDouble(100); }
        if (j.contains(QStringLiteral("baselineShift"))) { r.hasBaselineShift = true; r.baselineShift = j[QStringLiteral("baselineShift")].toDouble(0); }
        if (j.contains(QStringLiteral("color"))) {
            const QColor c(j[QStringLiteral("color")].toString());
            if (c.isValid()) r.color = c;
        }
        if (!r.isDefault()) out.append(r);
    }
    return out;
}

} // namespace textruns

// ---------------------------------------------------------------- textlayout
namespace textlayout {

static Qt::Alignment qtAlignment(int textAlign) {
    switch (textAlign) {
    case 1: return Qt::AlignHCenter;
    case 2: return Qt::AlignRight;
    case 3: return Qt::AlignJustify;
    default: return Qt::AlignLeft;
    }
}

Layout build(const VObject &o, bool unboundedWidth) {
    Layout out;
    const QRectF r = o.rect.normalized();
    out.boxRect = r;
    out.baselineShift = o.baselineShift;
    out.textLength = o.text.size();
    for (const TextRun &run : o.textRuns)
        if (run.hasBaselineShift) out.shiftRuns.append(run);
    const QFont baseFont = o.font();
    const double leadFactor = qMax(0.0, o.leading) / 100.0;
    const bool useUnbounded = unboundedWidth;

    QTextOption opt;
    opt.setAlignment(qtAlignment(o.textAlign));
    // Plain fixed-width text (no character runs) keeps its historical word-boundary wrapping
    // (long words overflow instead of breaking mid-word); rich text may break anywhere.
    const QTextOption::WrapMode wrap = o.textRuns.isEmpty() ? QTextOption::WordWrap : QTextOption::WrapAtWordBoundaryOrAnywhere;
    opt.setWrapMode(useUnbounded ? QTextOption::NoWrap : wrap);
    opt.setTextDirection(o.textDirection == 1 ? Qt::RightToLeft : Qt::LeftToRight);

    double y = r.top();
    const QString &txt = o.text;
    int pos = 0;
    while (true) {
        int nl = txt.indexOf(QLatin1Char('\n'), pos);
        const int end = (nl < 0) ? txt.size() : nl;
        const int len = end - pos;
        const QString paraStr = txt.mid(pos, len);

        y += o.paraSpaceBefore;

        auto tl = std::make_shared<QTextLayout>(paraStr, baseFont);
        tl->setTextOption(opt);

        QList<QTextLayout::FormatRange> formats;
        if (len > 0) {
            QTextCharFormat baseFmt;
            baseFmt.setForeground(o.fill);
            formats.append(QTextLayout::FormatRange{0, len, baseFmt});
            for (const TextRun &run : o.textRuns) {
                const int rs = qMax(pos, run.start);
                const int re = qMin(end, run.start + run.length);
                if (re <= rs) continue;
                const TextCharStyle st = textruns::resolveRun(o, run);
                QTextCharFormat cf;
                cf.setFont(st.toFont(o.textAA));
                cf.setForeground(st.color);
                formats.append(QTextLayout::FormatRange{rs - pos, re - rs, cf});
            }
            tl->setFormats(formats);
        }

        tl->beginLayout();
        double localY = 0;
        double paraH = 0;
        int lineIdx = 0;
        while (true) {
            QTextLine line = tl->createLine();
            if (!line.isValid()) break;
            const double indent = (lineIdx == 0) ? o.paraIndent : 0.0;
            const double lineW = useUnbounded ? 1e6 : qMax(1.0, r.width() - indent);
            line.setLineWidth(lineW);
            line.setPosition(QPointF(indent, localY));
            const double lh = line.height();
            out.maxLineWidth = qMax(out.maxLineWidth, line.naturalTextWidth() + indent);
            paraH = localY + lh;
            localY += lh * leadFactor;
            ++lineIdx;
        }
        tl->endLayout();

        ParaLayout pl;
        pl.charStart = pos;
        pl.charLength = len;
        pl.x = r.left();
        pl.y = y;
        pl.height = paraH;
        pl.layout = std::move(tl);
        out.paras.append(std::move(pl));

        // Advance y by line advances (for multi-paragraph spacing)
        y += localY + o.paraSpaceAfter;
        if (nl < 0) break;
        pos = nl + 1;
    }

    // Total height uses the bottom of the last paragraph's actual height
    if (!out.paras.isEmpty()) {
        const ParaLayout &last = out.paras.last();
        out.totalHeight = (last.y + last.height + o.paraSpaceAfter) - r.top();
    } else {
        out.totalHeight = QFontMetricsF(baseFont).height();
    }
    return out;
}

void Layout::draw(QPainter &p, const VObject &o) const {
    // Check if any run overrides baselineShift differently from o.baselineShift
    bool perRunShift = false;
    for (const TextRun &r : o.textRuns) {
        if (r.hasBaselineShift && !qFuzzyCompare(r.baselineShift + 1000.0, o.baselineShift + 1000.0)) {
            perRunShift = true;
            break;
        }
    }
    if (!perRunShift) {
        p.setPen(o.fill);
        for (const ParaLayout &pl : paras) {
            pl.layout->draw(&p, QPointF(pl.x, pl.y - o.baselineShift));
        }
        return;
    }
    // Per-run baselineShift path: draw glyph runs per styled segment
    for (const ParaLayout &pl : paras) {
        const int pStart = pl.charStart;
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            const int lStart = pStart + line.textStart();
            const int lEnd = lStart + line.textLength();
            QVector<int> pts{lStart, lEnd};
            for (const TextRun &r : o.textRuns) {
                const int rs = qMax(lStart, r.start);
                const int re = qMin(lEnd, r.start + r.length);
                if (re > rs) { pts.append(rs); pts.append(re); }
            }
            std::sort(pts.begin(), pts.end());
            pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
            for (int i = 0; i + 1 < pts.size(); ++i) {
                if (pts[i + 1] <= pts[i]) continue;
                const TextCharStyle st = textruns::styleAt(o, pts[i]);
                const QList<QGlyphRun> grs = line.glyphRuns(pts[i] - pStart, pts[i + 1] - pts[i]);
                p.setPen(st.color);
                for (const QGlyphRun &gr : grs) {
                    p.drawGlyphRun(QPointF(pl.x, pl.y - st.baselineShift), gr);
                }
            }
        }
    }
}

QPainterPath Layout::toPainterPath(const VObject &o) const {
    QPainterPath tp;
    for (const ParaLayout &pl : paras) {
        const int pStart = pl.charStart;
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            const int lStart = pStart + line.textStart();
            const int lEnd = lStart + line.textLength();
            QVector<int> pts{lStart, lEnd};
            for (const TextRun &r : o.textRuns) {
                const int rs = qMax(lStart, r.start);
                const int re = qMin(lEnd, r.start + r.length);
                if (re > rs) { pts.append(rs); pts.append(re); }
            }
            std::sort(pts.begin(), pts.end());
            pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
            for (int i = 0; i + 1 < pts.size(); ++i) {
                if (pts[i + 1] <= pts[i]) continue;
                const TextCharStyle st = textruns::styleAt(o, pts[i]);
                const QList<QGlyphRun> grs = line.glyphRuns(pts[i] - pStart, pts[i + 1] - pts[i]);
                bool hasGlyphs = false;
                double ulThick = 1.0;
                double ulPos = 2.0;
                for (const QGlyphRun &gr : grs) {
                    const QRawFont rf = gr.rawFont();
                    const QList<quint32> idxs = gr.glyphIndexes();
                    const QList<QPointF> positions = gr.positions();
                    const int count = qMin(idxs.size(), positions.size());
                    if (count > 0 && !hasGlyphs) {
                        hasGlyphs = true;
                        ulThick = qMax(1.0, rf.lineThickness());
                        ulPos = rf.underlinePosition();
                    }
                    for (int gi = 0; gi < count; ++gi) {
                        QPainterPath gp = rf.pathForGlyph(idxs[gi]);
                        gp.translate(pl.x + positions[gi].x(), pl.y - st.baselineShift + positions[gi].y());
                        tp.addPath(gp);
                    }
                }
                if (st.underline && hasGlyphs) {
                    const double x0 = pl.x + line.cursorToX(pts[i] - pStart);
                    const double x1 = pl.x + line.cursorToX(pts[i + 1] - pStart);
                    const double ulY = pl.y - st.baselineShift + line.y() + line.ascent() + ulPos;
                    tp.addRect(QRectF(qMin(x0, x1), ulY, qAbs(x1 - x0), ulThick));
                }
            }
        }
    }
    return tp;
}

void Layout::drawStrongStroke(QPainter &p, const VObject &o) const {
    for (const ParaLayout &pl : paras) {
        const int pStart = pl.charStart;
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            const int lStart = pStart + line.textStart();
            const int lEnd = lStart + line.textLength();
            QVector<int> pts{lStart, lEnd};
            for (const TextRun &r : o.textRuns) {
                const int rs = qMax(lStart, r.start);
                const int re = qMin(lEnd, r.start + r.length);
                if (re > rs) { pts.append(rs); pts.append(re); }
            }
            std::sort(pts.begin(), pts.end());
            pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
            for (int i = 0; i + 1 < pts.size(); ++i) {
                if (pts[i + 1] <= pts[i]) continue;
                const TextCharStyle st = textruns::styleAt(o, pts[i]);
                const QList<QGlyphRun> grs = line.glyphRuns(pts[i] - pStart, pts[i + 1] - pts[i]);
                QPainterPath seg;
                for (const QGlyphRun &gr : grs) {
                    const QRawFont rf = gr.rawFont();
                    const QList<quint32> idxs = gr.glyphIndexes();
                    const QList<QPointF> positions = gr.positions();
                    const int count = qMin(idxs.size(), positions.size());
                    for (int gi = 0; gi < count; ++gi) {
                        QPainterPath gp = rf.pathForGlyph(idxs[gi]);
                        gp.translate(pl.x + positions[gi].x(), pl.y - st.baselineShift + positions[gi].y());
                        seg.addPath(gp);
                    }
                }
                if (!seg.isEmpty()) {
                    p.strokePath(seg, QPen(st.color, qBound(0.35, st.fontSize / 40.0, 1.5), Qt::SolidLine, Qt::RoundCap, Qt::RoundJoin));
                }
            }
        }
    }
}

QRectF Layout::caretRect(const VObject &o, int pos) const {
    if (paras.isEmpty()) return QRectF(boxRect.left(), boxRect.top(), 1.5, QFontMetricsF(o.font()).height());
    pos = qBound(0, pos, o.text.size());
    const double shift = o.text.isEmpty() ? o.baselineShift : textruns::styleAt(o, pos > 0 ? pos - 1 : 0).baselineShift;
    for (int pi = 0; pi < paras.size(); ++pi) {
        const ParaLayout &pl = paras[pi];
        if (pos >= pl.charStart && pos <= pl.charStart + pl.charLength) {
            const int localPos = pos - pl.charStart;
            QTextLine line = pl.layout->lineForTextPosition(localPos);
            if (!line.isValid() && pl.layout->lineCount() > 0) line = pl.layout->lineAt(pl.layout->lineCount() - 1);
            if (line.isValid()) {
                const double x = pl.x + line.cursorToX(localPos);
                const double y = pl.y - shift + line.y();
                return QRectF(x, y, 1.5, qMax(8.0, line.height()));
            }
        }
    }
    const ParaLayout &last = paras.last();
    QTextLine line = last.layout->lineCount() > 0 ? last.layout->lineAt(last.layout->lineCount() - 1) : QTextLine();
    if (line.isValid()) {
        const double x = last.x + line.cursorToX(last.charLength);
        return QRectF(x, last.y - shift + line.y(), 1.5, qMax(8.0, line.height()));
    }
    return QRectF(boxRect.left(), boxRect.top(), 1.5, QFontMetricsF(o.font()).height());
}

double Layout::shiftAt(int pos) const {
    if (shiftRuns.isEmpty() || textLength <= 0) return baselineShift;
    const int idx = qBound(0, pos, textLength - 1);
    for (const TextRun &r : shiftRuns)
        if (idx >= r.start && idx < r.start + r.length) return r.baselineShift;
    return baselineShift;
}

QVector<QRectF> Layout::selectionRects(int selStart, int selEnd) const {
    QVector<QRectF> rects;
    if (selEnd <= selStart) return rects;
    for (const ParaLayout &pl : paras) {
        const int pStart = pl.charStart;
        const int pEnd = pl.charStart + pl.charLength;
        // Overlap with paragraph (including trailing newline if selEnd > pEnd)
        if (selEnd < pStart || selStart > pEnd) continue;
        if (selStart == pEnd && selEnd == pEnd) continue;
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            const int lStart = pStart + line.textStart();
            const int lEnd = lStart + line.textLength();
            const int a = qMax(lStart, selStart);
            const int b = qMin(lEnd, selEnd);
            if (b > a) {
                // Split at run boundaries so each piece follows its run's baseline shift
                QVector<int> pts{a, b};
                for (const TextRun &r : shiftRuns) {
                    const int rs = qMax(a, r.start);
                    const int re = qMin(b, r.start + r.length);
                    if (re > rs) { pts.append(rs); pts.append(re); }
                }
                std::sort(pts.begin(), pts.end());
                pts.erase(std::unique(pts.begin(), pts.end()), pts.end());
                for (int k = 0; k + 1 < pts.size(); ++k) {
                    const double x0 = pl.x + line.cursorToX(pts[k] - pStart);
                    const double x1 = pl.x + line.cursorToX(pts[k + 1] - pStart);
                    rects.append(QRectF(qMin(x0, x1), pl.y - shiftAt(pts[k]) + line.y(), qAbs(x1 - x0), line.height()));
                }
            } else if (li + 1 == pl.layout->lineCount() && selStart <= pEnd && selEnd > pEnd) {
                // Highlight trailing newline on empty or end-of-line selection
                const double x0 = pl.x + line.cursorToX(pl.charLength);
                const int shiftPos = pEnd > pStart ? pEnd - 1 : pEnd;
                rects.append(QRectF(x0, pl.y - shiftAt(shiftPos) + line.y(), 6.0, line.height()));
            }
        }
    }
    return rects;
}

int Layout::hitTest(const QPointF &localPos) const {
    if (paras.isEmpty()) return 0;
    const ParaLayout *bestPara = &paras.first();
    int bestLineIdx = 0;
    double bestDist = 1e18;
    for (const ParaLayout &pl : paras) {
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            // Candidate vertical bands: the line at the object shift, plus the line shifted
            // by each per-run baseline shift (glyphs of shifted runs sit at pl.y - runShift).
            QVector<double> shifts{baselineShift};
            if (!shiftRuns.isEmpty()) {
                const int lStart = pl.charStart + line.textStart();
                const int lEnd = lStart + line.textLength();
                for (int c = lStart; c < qMax(lStart + 1, lEnd); ++c) {
                    const double sh = shiftAt(c);
                    if (!shifts.contains(sh)) shifts.append(sh);
                }
            }
            for (const double sh : shifts) {
                const double top = pl.y - sh + line.y();
                const double bot = top + line.height();
                double dist = 0;
                if (localPos.y() < top) dist = top - localPos.y();
                else if (localPos.y() > bot) dist = localPos.y() - bot;
                if (dist < bestDist - 1e-9) {
                    bestDist = dist;
                    bestPara = &pl;
                    bestLineIdx = li;
                }
            }
        }
    }
    if (bestPara->layout->lineCount() <= 0) return bestPara->charStart;
    const QTextLine line = bestPara->layout->lineAt(bestLineIdx);
    const int localCur = line.xToCursor(localPos.x() - bestPara->x, QTextLine::CursorBetweenCharacters);
    return bestPara->charStart + qBound(0, localCur, bestPara->charLength);
}

int Layout::moveVertical(int pos, int dir, double &preferredX) const {
    if (paras.isEmpty() || dir == 0) return pos;
    struct FlatLine {
        const ParaLayout *para;
        int lineIdx;
    };
    QVector<FlatLine> flat;
    int curFlat = -1;
    for (const ParaLayout &pl : paras) {
        for (int li = 0; li < pl.layout->lineCount(); ++li) {
            const QTextLine line = pl.layout->lineAt(li);
            const int lStart = pl.charStart + line.textStart();
            const int lEnd = lStart + line.textLength();
            if (pos >= lStart && pos <= lEnd) {
                curFlat = flat.size();
            }
            flat.append({&pl, li});
        }
    }
    if (flat.isEmpty()) return pos;
    if (curFlat < 0) curFlat = (dir > 0) ? flat.size() - 1 : 0;
    const FlatLine &cf = flat[curFlat];
    if (std::isnan(preferredX)) {
        const QTextLine curLine = cf.para->layout->lineAt(cf.lineIdx);
        preferredX = cf.para->x + curLine.cursorToX(qBound(0, pos - cf.para->charStart, cf.para->charLength));
    }
    const int nextFlat = curFlat + (dir > 0 ? 1 : -1);
    if (nextFlat < 0) return 0;
    if (nextFlat >= flat.size()) {
        const ParaLayout &last = paras.last();
        return last.charStart + last.charLength;
    }
    const FlatLine &nf = flat[nextFlat];
    const QTextLine nextLine = nf.para->layout->lineAt(nf.lineIdx);
    const int localCur = nextLine.xToCursor(preferredX - nf.para->x, QTextLine::CursorBetweenCharacters);
    return nf.para->charStart + qBound(0, localCur, nf.para->charLength);
}

void Layout::lineBounds(int pos, int &lineStart, int &lineEnd) const {
    lineStart = 0;
    lineEnd = 0;
    if (paras.isEmpty()) return;
    for (const ParaLayout &pl : paras) {
        if (pos >= pl.charStart && pos <= pl.charStart + pl.charLength) {
            const int localPos = pos - pl.charStart;
            QTextLine line = pl.layout->lineForTextPosition(localPos);
            if (!line.isValid() && pl.layout->lineCount() > 0) line = pl.layout->lineAt(pl.layout->lineCount() - 1);
            if (line.isValid()) {
                lineStart = pl.charStart + line.textStart();
                lineEnd = lineStart + line.textLength();
                return;
            }
            lineStart = pl.charStart;
            lineEnd = pl.charStart + pl.charLength;
            return;
        }
    }
    const ParaLayout &last = paras.last();
    lineStart = last.charStart;
    lineEnd = last.charStart + last.charLength;
}

} // namespace textlayout
