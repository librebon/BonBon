#pragma once
#include "Object.h"
#include <QJsonArray>
#include <QTextLayout>
#include <memory>

// Fully resolved character-level style for a text position or run.
struct TextCharStyle {
    QString fontFamily = QStringLiteral("Sans Serif");
    double fontSize = 24;
    bool bold = false;
    bool italic = false;
    bool underline = false;
    double kerning = 0;
    double hScale = 100;
    double baselineShift = 0;
    QColor color = Qt::black;

    QFont toFont(TextAA aa) const;
    bool operator==(const TextCharStyle &o) const {
        return fontFamily == o.fontFamily
            && qFuzzyCompare(fontSize + 1.0, o.fontSize + 1.0)
            && bold == o.bold && italic == o.italic && underline == o.underline
            && qFuzzyCompare(kerning + 1000.0, o.kerning + 1000.0)
            && qFuzzyCompare(hScale + 1000.0, o.hScale + 1000.0)
            && qFuzzyCompare(baselineShift + 1000.0, o.baselineShift + 1000.0)
            && color == o.color;
    }
    bool operator!=(const TextCharStyle &o) const { return !(*this == o); }
};

// Selective property update applied to a text range, typing style, or whole Text object.
struct TextStylePatch {
    bool setFontFamily = false; QString fontFamily;
    bool setFontSize = false;   double fontSize = 24;
    bool setBold = false;       bool bold = false;
    bool setItalic = false;     bool italic = false;
    bool setUnderline = false;  bool underline = false;
    bool setKerning = false;    double kerning = 0;
    bool setHScale = false;     double hScale = 100;
    bool setBaselineShift = false; double baselineShift = 0;
    bool setColor = false;      QColor color;

    bool isEmpty() const {
        return !setFontFamily && !setFontSize && !setBold && !setItalic && !setUnderline
            && !setKerning && !setHScale && !setBaselineShift && !setColor;
    }
};

// Summary of character formatting across a selection range (detects mixed values).
struct TextStyleSummary {
    TextCharStyle style;
    bool mixedFontFamily = false;
    bool mixedFontSize = false;
    bool mixedBold = false;
    bool mixedItalic = false;
    bool mixedUnderline = false;
    bool mixedKerning = false;
    bool mixedHScale = false;
    bool mixedBaselineShift = false;
    bool mixedColor = false;
};

namespace textruns {
TextCharStyle baseStyle(const VObject &o);
TextCharStyle resolveRun(const VObject &o, const TextRun &r);
TextCharStyle styleAt(const VObject &o, int pos);
TextRun runFromStyle(const VObject &o, const TextCharStyle &st, int start, int length);

void normalize(VObject &o);
void applyPatchToStyle(TextCharStyle &st, const TextStylePatch &patch);
TextStyleSummary summarizeStyle(const TextCharStyle &st);
TextStyleSummary summarizeRange(const VObject &o, int start, int len);

void insertText(VObject &o, int pos, const QString &str, const TextCharStyle *typingStyle = nullptr);
void eraseRange(VObject &o, int start, int len);
void applyStyle(VObject &o, int start, int len, const TextStylePatch &patch);
void applyWholeObjectProperty(VObject &o, const TextStylePatch &patch);
void scaleFontSizes(VObject &o, double factor);
void clearRunColors(VObject &o);
void clearRunTextProps(VObject &o);

// Rich clipboard helpers (rebased to 0..len with full resolved overrides)
QVector<TextRun> extractRuns(const VObject &o, int start, int len);
void insertRichText(VObject &o, int pos, const QString &str, const QVector<TextRun> &runs);

// JSON serialization (.lwd v7 optional field & internal rich clipboard)
QJsonArray runsToJson(const QVector<TextRun> &runs);
QVector<TextRun> runsFromJson(const QJsonArray &arr);
}

// Shared QTextLayout-based multi-run layout engine for horizontal text:
// used by Render.cpp, VObject::textPath(), VObject::fitTextBox(), and Canvas in-place editing.
namespace textlayout {
struct ParaLayout {
    int charStart = 0;   // UTF-16 index into VObject::text
    int charLength = 0;  // UTF-16 length excluding '\n'
    double x = 0;        // paragraph left edge (r.left())
    double y = 0;        // paragraph top y in object-local coordinates
    double height = 0;   // laid-out paragraph height
    std::shared_ptr<QTextLayout> layout;
};

struct Layout {
    QVector<ParaLayout> paras;
    QRectF boxRect;      // o.rect.normalized()
    double totalHeight = 0;
    double maxLineWidth = 0;
    double baselineShift = 0;
    QVector<TextRun> shiftRuns;  // runs that override baselineShift (for selection / hit testing)
    int textLength = 0;

    void draw(QPainter &p, const VObject &o) const;
    void drawStrongStroke(QPainter &p, const VObject &o) const;
    QPainterPath toPainterPath(const VObject &o) const;
    QRectF caretRect(const VObject &o, int pos) const;
    double shiftAt(int pos) const;   // baseline shift of the character at pos (per-run aware)
    QVector<QRectF> selectionRects(int selStart, int selEnd) const;
    int hitTest(const QPointF &localPos) const;
    int moveVertical(int pos, int dir, double &preferredX) const;
    void lineBounds(int pos, int &lineStart, int &lineEnd) const;
};

Layout build(const VObject &o, bool unboundedWidth = false);
}
