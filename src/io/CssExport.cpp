#include "CssExport.h"
#include "Brand.h"
#include "DocIO.h"
#include "core/Fills.h"
#include "core/Render.h"
#include "core/TextRuns.h"
#include <QBuffer>
#include <QDir>
#include <QFileInfo>
#include <QSaveFile>
#include <QtMath>
#include <algorithm>
#include <cmath>
#include <functional>

namespace cssexport {
namespace {

QString num(double v) {
    if (std::abs(v) < 1e-6) return QStringLiteral("0");
    QString s = QString::number(v, 'f', 2);
    while (s.contains(QLatin1Char('.')) && (s.endsWith(QLatin1Char('0')) || s.endsWith(QLatin1Char('.'))))
        s.chop(1);
    return s;
}

QString escHtml(const QString &s) { return s.toHtmlEscaped(); }

QString sanitizeClass(const QString &s, const QString &fallback) {
    QString out;
    for (QChar c : s) {
        if (c.isLetterOrNumber() || c == QLatin1Char('-')) out += c.toLower();
        else if (c == QLatin1Char('_') || c.isSpace()) out += QLatin1Char('-');
    }
    while (out.contains(QStringLiteral("--"))) out.replace(QStringLiteral("--"), QStringLiteral("-"));
    while (out.startsWith(QLatin1Char('-'))) out.remove(0, 1);
    while (out.endsWith(QLatin1Char('-'))) out.chop(1);
    if (out.isEmpty() || out.at(0).isDigit()) out.prepend(fallback);
    return out;
}

// Sprite class prefix: same character rules as sanitizeClass, but a trailing '-' separator is kept
// ("sprite-" stays "sprite-"). An empty result falls back to "sprite-".
QString sanitizeClassPrefix(const QString &s) {
    QString body = s.trimmed();
    const bool trailingDash = body.endsWith(QLatin1Char('-')) || body.endsWith(QLatin1Char('_')) || (!body.isEmpty() && body.back().isSpace());
    QString out = body.isEmpty() ? QString() : sanitizeClass(body, QStringLiteral("sprite-"));
    if (out.isEmpty()) return QStringLiteral("sprite-");
    if (trailingDash && !out.endsWith(QLatin1Char('-'))) out += QLatin1Char('-');
    return out;
}

QString quoteFontFamily(const QString &fam) {
    QString f = fam.trimmed();
    if (f.isEmpty()) return QStringLiteral("sans-serif");
    const QString lower = f.toLower();
    if (lower == QLatin1String("sans serif") || lower == QLatin1String("sans-serif"))
        return QStringLiteral("sans-serif");
    if (lower == QLatin1String("serif") || lower == QLatin1String("monospace")
        || lower == QLatin1String("cursive") || lower == QLatin1String("fantasy"))
        return lower;
    QString escaped = f;
    escaped.replace(QLatin1Char('\\'), QStringLiteral("\\\\"));
    escaped.replace(QLatin1Char('\''), QStringLiteral("\\'"));
    return QStringLiteral("'%1', sans-serif").arg(escaped);
}

QColor withAlphaMul(const QColor &c, double factor) {
    QColor out = c;
    out.setAlphaF(qBound(0.0, double(c.alphaF()) * factor, 1.0));
    return out;
}

QString cssGradient(const VObject &o) {
    const QVector<GradStop> stops = fills::effectiveGradient(o);
    QStringList stopStrs;
    for (const GradStop &st : stops)
        stopStrs << QStringLiteral("%1 %2%").arg(cssColor(st.color), num(qBound(0.0, st.pos, 1.0) * 100.0));
    const QRectF r = o.rect.normalized();
    const double w = qMax(1.0, r.width());
    const double h = qMax(1.0, r.height());
    if (o.fillKind == FillKind::Linear || o.fillKind == FillKind::Bars) {
        const double dx = (o.gradP1.x() - o.gradP0.x()) * w;
        const double dy = (o.gradP1.y() - o.gradP0.y()) * h;
        double deg = std::fmod(qRadiansToDegrees(std::atan2(dx, -dy)) + 360.0, 360.0);
        if (std::hypot(dx, dy) < 1e-6) deg = 90.0;
        return QStringLiteral("linear-gradient(%1deg, %2)").arg(num(deg), stopStrs.join(QStringLiteral(", ")));
    }
    if (o.fillKind == FillKind::Radial || o.fillKind == FillKind::Ellipse || o.fillKind == FillKind::Ripples) {
        const double cx = qBound(0.0, o.gradP0.x(), 1.0) * 100.0;
        const double cy = qBound(0.0, o.gradP0.y(), 1.0) * 100.0;
        const QString shape = (o.fillKind == FillKind::Ellipse) ? QStringLiteral("ellipse") : QStringLiteral("circle");
        return QStringLiteral("radial-gradient(%1 at %2% %3%, %4)").arg(shape, num(cx), num(cy), stopStrs.join(QStringLiteral(", ")));
    }
    if (o.fillKind == FillKind::Cone) {
        const double cx = qBound(0.0, o.gradP0.x(), 1.0) * 100.0;
        const double cy = qBound(0.0, o.gradP0.y(), 1.0) * 100.0;
        return QStringLiteral("conic-gradient(at %1% %2%, %3)").arg(num(cx), num(cy), stopStrs.join(QStringLiteral(", ")));
    }
    return QStringLiteral("linear-gradient(90deg, %1)").arg(stopStrs.join(QStringLiteral(", ")));
}

QString cssShadowForEffect(const LiveEffect &e, bool isText) {
    if (!e.enabled) return {};
    const QColor col = withAlphaMul(e.color, e.opacity / 100.0);
    const double rad = qDegreesToRadians(e.angle);
    const double dx = std::cos(rad) * e.distance;
    const double dy = -std::sin(rad) * e.distance;
    switch (e.type) {
    case EffectType::DropShadow:
        return QStringLiteral("%1px %2px %3px %4").arg(num(dx), num(dy), num(qMax(0.0, e.softness)), cssColor(col));
    case EffectType::InnerShadow:
        if (isText) return {};
        return QStringLiteral("inset %1px %2px %3px %4").arg(num(dx), num(dy), num(qMax(0.0, e.softness)), cssColor(col));
    case EffectType::OuterGlow:
        if (isText)
            return QStringLiteral("0 0 %1px %2").arg(num(qMax(0.0, e.softness + e.width)), cssColor(col));
        return QStringLiteral("0 0 %1px %2px %3").arg(num(qMax(0.0, e.softness)), num(qMax(0.0, e.width)), cssColor(col));
    case EffectType::InnerGlow:
        if (isText) return {};
        return QStringLiteral("inset 0 0 %1px %2px %3").arg(num(qMax(0.0, e.softness)), num(qMax(0.0, e.width)), cssColor(col));
    default:
        return {};
    }
}

QString cssFilterForEffect(const LiveEffect &e) {
    if (!e.enabled) return {};
    switch (e.type) {
    case EffectType::GaussianBlur:
        return QStringLiteral("blur(%1px)").arg(num(qMax(0.0, e.softness)));
    case EffectType::Blur:
        return QStringLiteral("blur(1.5px)");
    case EffectType::BlurMore:
        return QStringLiteral("blur(3px)");
    default:
        return {};
    }
}

bool effectSupportedInCss(const LiveEffect &e, bool isText) {
    if (!e.enabled) return true;
    switch (e.type) {
    case EffectType::DropShadow:
    case EffectType::OuterGlow:
    case EffectType::GaussianBlur:
    case EffectType::Blur:
    case EffectType::BlurMore:
        return true;
    case EffectType::InnerShadow:
    case EffectType::InnerGlow:
        return !isText;
    default:
        return false;
    }
}

bool hasPixelOnlyFeatures(const VObject &o) {
    const bool isText = o.type == ObjType::Text;
    for (const LiveEffect &e : o.effects)
        if (!effectSupportedInCss(e, isText)) return true;
    if (o.feather > 0.0) return true;
    if (!o.texture.isEmpty() && o.textureAmount > 0) return true;
    if (o.strokeOn && !o.strokeTexture.isEmpty() && o.strokeTextureAmount > 0) return true;
    if (o.fillOn && (o.fillKind == FillKind::Pattern || o.fillKind == FillKind::WebDither
                     || o.fillKind == FillKind::Contour || o.fillKind == FillKind::Satin
                     || o.fillKind == FillKind::Starburst || o.fillKind == FillKind::Waves
                     || o.fillKind == FillKind::Rectangle))
        return true;
    if (o.blend != BlendMode::Normal && cssBlendMode(o.blend).isEmpty()) return true;
    return false;
}

QString cssTransformMatrix(const QTransform &t) {
    return QStringLiteral("matrix(%1, %2, %3, %4, %5, %6)")
        .arg(num(t.m11()), num(t.m12()), num(t.m21()), num(t.m22()), num(t.dx()), num(t.dy()));
}

QString alignCss(int textAlign) {
    switch (textAlign) {
    case 1: return QStringLiteral("center");
    case 2: return QStringLiteral("right");
    case 3: return QStringLiteral("justify");
    default: return QStringLiteral("left");
    }
}

QString pngBase64DataUri(const QImage &img) {
    QByteArray ba;
    QBuffer buf(&ba);
    buf.open(QIODevice::WriteOnly);
    if (img.format() == QImage::Format_ARGB32) img.save(&buf, "PNG");
    else img.convertToFormat(QImage::Format_ARGB32).save(&buf, "PNG");
    return QStringLiteral("data:image/png;base64,") + QString::fromLatin1(ba.toBase64());
}

QStringList objectDeclarations(const VObject &o, bool includePosition) {
    QStringList d;
    const QRectF r = o.rect.normalized();
    const bool isText = o.type == ObjType::Text;

    if (includePosition) {
        d << QStringLiteral("position: absolute");
        if (o.type == ObjType::Line) {
            const double dx = o.p2.x() - o.p1.x();
            const double dy = o.p2.y() - o.p1.y();
            const double len = std::hypot(dx, dy);
            const double deg = qRadiansToDegrees(std::atan2(dy, dx));
            const double sw = qMax(1.0, o.strokeWidth);
            d << QStringLiteral("left: %1px").arg(num(o.p1.x()));
            d << QStringLiteral("top: %1px").arg(num(o.p1.y() - sw / 2.0));
            d << QStringLiteral("width: %1px").arg(num(len));
            d << QStringLiteral("height: %1px").arg(num(sw));
            if (std::abs(deg) > 1e-4) {
                d << QStringLiteral("transform-origin: 0 50%");
                d << QStringLiteral("transform: rotate(%1deg)").arg(num(deg));
            }
        } else if (o.hasXform()) {
            const QTransform m = QTransform::fromTranslate(r.left(), r.top()) * o.xform;
            d << QStringLiteral("left: 0");
            d << QStringLiteral("top: 0");
            d << QStringLiteral("width: %1px").arg(num(r.width()));
            d << QStringLiteral("height: %1px").arg(num(r.height()));
            d << QStringLiteral("transform-origin: 0 0");
            d << QStringLiteral("transform: %1").arg(cssTransformMatrix(m));
        } else {
            d << QStringLiteral("left: %1px").arg(num(r.left()));
            d << QStringLiteral("top: %1px").arg(num(r.top()));
            d << QStringLiteral("width: %1px").arg(num(r.width()));
            d << QStringLiteral("height: %1px").arg(num(r.height()));
        }
    } else if (o.hasXform() && o.type != ObjType::Line) {
        // Copy as CSS: express the transform in the element's own box (origin = box top-left),
        // dropping the document-space translation so pasting it does not move the element.
        // local = T(r.topLeft) * xform * T(-mapped top-left)
        const QTransform m = QTransform::fromTranslate(r.left(), r.top()) * o.xform;
        const QTransform local(m.m11(), m.m12(), m.m21(), m.m22(), 0.0, 0.0);
        if (!local.isIdentity()) {
            d << QStringLiteral("transform-origin: 0 0");
            d << QStringLiteral("transform: %1").arg(cssTransformMatrix(local));
        }
    } else if (o.hasXform()) {
        const QTransform local(o.xform.m11(), o.xform.m12(), o.xform.m21(), o.xform.m22(), 0.0, 0.0);
        if (!local.isIdentity()) {
            d << QStringLiteral("transform-origin: 0 50%");
            d << QStringLiteral("transform: %1").arg(cssTransformMatrix(local));
        }
    }

    if (o.type == ObjType::Line) {
        if (o.strokeOn && o.strokeWidth > 0)
            d << QStringLiteral("background: %1").arg(cssColor(o.stroke));
    } else if (!isText) {
        if (o.fillOn) {
            if (fills::isGradient(o.fillKind))
                d << QStringLiteral("background: %1").arg(cssGradient(o));
            else
                d << QStringLiteral("background: %1").arg(cssColor(o.fill));
        }
        if (o.strokeOn && o.strokeWidth > 0) {
            const QString strokeCss = QStringLiteral("%1px solid %2").arg(num(o.strokeWidth), cssColor(o.stroke));
            if (o.strokeAlign == 2) {
                // outside stroke: outline is drawn outside the border edge
                d << QStringLiteral("outline: %1").arg(strokeCss);
                d << QStringLiteral("outline-offset: 0");
            } else {
                // inside stroke, and centred stroke (kept as a border, as before)
                d << QStringLiteral("border: %1").arg(strokeCss);
                d << QStringLiteral("box-sizing: border-box");
            }
        }
        if (o.type == ObjType::Rect && o.roundness > 0) {
            const double rad = (qBound(0.0, o.roundness, 100.0) / 100.0) * qMin(r.width(), r.height()) / 2.0;
            d << QStringLiteral("border-radius: %1px").arg(num(rad));
        } else if (o.type == ObjType::Ellipse) {
            d << QStringLiteral("border-radius: 50%");
        }
    } else {
        d << QStringLiteral("font-family: %1").arg(quoteFontFamily(o.fontFamily));
        d << QStringLiteral("font-size: %1px").arg(num(o.fontSize));
        if (o.bold) d << QStringLiteral("font-weight: 700");
        if (o.italic) d << QStringLiteral("font-style: italic");
        if (o.underline) d << QStringLiteral("text-decoration: underline");
        if (o.fillOn) d << QStringLiteral("color: %1").arg(cssColor(o.fill));
        if (o.strokeOn && o.strokeWidth > 0)
            d << QStringLiteral("-webkit-text-stroke: %1px %2").arg(num(o.strokeWidth), cssColor(o.stroke));
        if (std::abs(o.kerning) > 1e-4)
            d << QStringLiteral("letter-spacing: %1em").arg(num(o.kerning / 100.0));
        if (std::abs(o.leading - 100.0) > 1e-4)
            d << QStringLiteral("line-height: %1%").arg(num(o.leading));
        if (o.textAlign != 0)
            d << QStringLiteral("text-align: %1").arg(alignCss(o.textAlign));
        if (std::abs(o.paraIndent) > 1e-4)
            d << QStringLiteral("text-indent: %1px").arg(num(o.paraIndent));
        if (o.textDirection == 1)
            d << QStringLiteral("direction: rtl");
        if (includePosition) {
            d << (o.textFixedWidth
                      ? QStringLiteral("white-space: pre-wrap; word-wrap: break-word")
                      : QStringLiteral("white-space: pre"));
        }
    }

    QStringList shadows, filters;
    for (const LiveEffect &e : o.effects) {
        const QString sh = cssShadowForEffect(e, isText);
        if (!sh.isEmpty()) shadows << sh;
        const QString fl = cssFilterForEffect(e);
        if (!fl.isEmpty()) filters << fl;
    }
    if (!shadows.isEmpty()) {
        d << QStringLiteral("%1: %2").arg(isText ? QStringLiteral("text-shadow") : QStringLiteral("box-shadow"),
                                          shadows.join(QStringLiteral(", ")));
    }
    if (!filters.isEmpty())
        d << QStringLiteral("filter: %1").arg(filters.join(QLatin1Char(' ')));

    if (o.opacity < 100)
        d << QStringLiteral("opacity: %1").arg(num(qBound(0, o.opacity, 100) / 100.0));
    const QString bm = cssBlendMode(o.blend);
    if (!bm.isEmpty())
        d << QStringLiteral("mix-blend-mode: %1").arg(bm);

    return d;
}

QString renderRichTextSpans(const VObject &o) {
    const QString &txt = o.text;
    const int n = txt.size();
    if (n == 0) return {};
    QVector<int> cuts{0, n};
    for (const TextRun &r : o.textRuns) {
        const int a = qBound(0, r.start, n);
        const int b = qBound(0, r.start + r.length, n);
        if (a < b) { cuts << a << b; }
    }
    std::sort(cuts.begin(), cuts.end());
    cuts.erase(std::unique(cuts.begin(), cuts.end()), cuts.end());

    const TextCharStyle base = textruns::baseStyle(o);
    QString html;
    for (int i = 0; i + 1 < cuts.size(); ++i) {
        const int a = cuts[i], b = cuts[i + 1];
        if (a >= b) continue;
        const TextCharStyle st = textruns::styleAt(o, a);
        const QString seg = escHtml(txt.mid(a, b - a));
        QStringList sd;
        if (st.fontFamily != base.fontFamily)
            sd << QStringLiteral("font-family:%1").arg(quoteFontFamily(st.fontFamily));
        if (!qFuzzyCompare(st.fontSize + 1.0, base.fontSize + 1.0))
            sd << QStringLiteral("font-size:%1px").arg(num(st.fontSize));
        if (st.bold != base.bold)
            sd << QStringLiteral("font-weight:%1").arg(st.bold ? 700 : 400);
        if (st.italic != base.italic)
            sd << QStringLiteral("font-style:%1").arg(st.italic ? QStringLiteral("italic") : QStringLiteral("normal"));
        if (st.underline != base.underline)
            sd << QStringLiteral("text-decoration:%1").arg(st.underline ? QStringLiteral("underline") : QStringLiteral("none"));
        if (st.color != base.color && st.color.isValid())
            sd << QStringLiteral("color:%1").arg(cssColor(st.color));
        if (!qFuzzyCompare(st.kerning + 1000.0, base.kerning + 1000.0))
            sd << QStringLiteral("letter-spacing:%1em").arg(num(st.kerning / 100.0));
        if (std::abs(st.baselineShift) > 1e-4)
            sd << QStringLiteral("position:relative;top:%1px").arg(num(-st.baselineShift));
        if (std::abs(st.hScale - 100.0) > 1e-4)
            sd << QStringLiteral("display:inline-block;transform:scaleX(%1);transform-origin:0 50%").arg(num(st.hScale / 100.0));

        if (sd.isEmpty() && o.textRuns.isEmpty())
            html += seg;
        else if (sd.isEmpty())
            html += QStringLiteral("<span>%1</span>").arg(seg);
        else
            html += QStringLiteral("<span style=\"%1\">%2</span>").arg(sd.join(QLatin1Char(';')), seg);
    }
    return html;
}

} // namespace

QString cssColor(const QColor &c) {
    if (!c.isValid()) return QStringLiteral("transparent");
    if (c.alpha() == 0) return QStringLiteral("transparent");
    if (c.alpha() == 255) return c.name(QColor::HexRgb);
    return QStringLiteral("rgba(%1, %2, %3, %4)").arg(c.red()).arg(c.green()).arg(c.blue()).arg(num(c.alphaF()));
}

QString cssBlendMode(BlendMode m) {
    switch (m) {
    case BlendMode::Multiply:   return QStringLiteral("multiply");
    case BlendMode::Screen:     return QStringLiteral("screen");
    case BlendMode::Overlay:    return QStringLiteral("overlay");
    case BlendMode::Darken:     return QStringLiteral("darken");
    case BlendMode::Lighten:    return QStringLiteral("lighten");
    case BlendMode::Difference: return QStringLiteral("difference");
    case BlendMode::ColorDodge: return QStringLiteral("color-dodge");
    case BlendMode::ColorBurn:  return QStringLiteral("color-burn");
    case BlendMode::HardLight:  return QStringLiteral("hard-light");
    case BlendMode::SoftLight:  return QStringLiteral("soft-light");
    case BlendMode::Exclusion:  return QStringLiteral("exclusion");
    case BlendMode::Hue:        return QStringLiteral("hue");
    case BlendMode::Saturation: return QStringLiteral("saturation");
    case BlendMode::Color:      return QStringLiteral("color");
    case BlendMode::Luminosity: return QStringLiteral("luminosity");
    default:                    return {};
    }
}

QString cssForObject(const VObject &o, bool includePosition) {
    const QStringList decls = objectDeclarations(o, includePosition);
    if (decls.isEmpty()) return {};
    return decls.join(QStringLiteral(";\n")) + QStringLiteral(";");
}

QString cssForSelection(const QVector<const VObject *> &objs) {
    if (objs.isEmpty()) return {};
    if (objs.size() == 1) return cssForObject(*objs[0], false);
    QStringList blocks;
    QSet<QString> used;
    for (int i = 0; i < objs.size(); ++i) {
        const VObject *o = objs[i];
        if (!o) continue;
        QString cls = sanitizeClass(o->name.isEmpty() ? o->displayName() : o->name, QStringLiteral("obj-"));
        QString uniq = cls;
        for (int k = 2; used.contains(uniq); ++k) uniq = QStringLiteral("%1-%2").arg(cls).arg(k);
        used.insert(uniq);
        const QStringList decls = objectDeclarations(*o, false);
        if (decls.isEmpty()) continue;
        QString block = QStringLiteral(".%1 {\n").arg(uniq);
        for (const QString &d : decls) block += QStringLiteral("  %1;\n").arg(d);
        block += QStringLiteral("}");
        blocks << block;
    }
    return blocks.join(QStringLiteral("\n\n"));
}

QString cssForSelection(const QVector<VObject *> &objs) {
    QVector<const VObject *> c;
    c.reserve(objs.size());
    for (const VObject *o : objs) c.append(o);
    return cssForSelection(c);
}

QString cssVariables(const Document &doc, int frame, const CssVarsOptions &o) {
    const int fi = (frame < 0 || frame >= doc.s.frames.size()) ? qBound(0, doc.curFrame, qMax(0, int(doc.s.frames.size()) - 1)) : frame;
    QStringList colors, fonts, shadows;
    QSet<QString> seenColors, seenFonts, seenShadows;
    auto addColor = [&](const QColor &c) {
        if (!c.isValid() || c.alpha() == 0) return;
        const QString v = cssColor(c);
        if (!seenColors.contains(v)) { seenColors.insert(v); colors << v; }
    };
    auto addFont = [&](const QString &fam) {
        const QString v = quoteFontFamily(fam);
        if (!seenFonts.contains(v)) { seenFonts.insert(v); fonts << v; }
    };
    auto addShadow = [&](const LiveEffect &e, bool isText) {
        const QString v = cssShadowForEffect(e, isText);
        if (!v.isEmpty() && !seenShadows.contains(v)) { seenShadows.insert(v); shadows << v; }
    };

    if (o.includeColors && doc.s.canvasColor.alpha() > 0)
        addColor(doc.s.canvasColor);
    if (o.includeColors && o.includeCustomPalette) {
        for (QRgb rgb : doc.exportOptions.customPalette)
            addColor(QColor::fromRgba(rgb));
    }

    auto visit = [&](const VObject &obj) {
        if (!obj.visible || obj.isWeb()) return;
        if (o.includeColors) {
            if (obj.fillOn) {
                if (fills::isGradient(obj.fillKind)) {
                    for (const GradStop &st : fills::effectiveGradient(obj)) addColor(st.color);
                } else {
                    addColor(obj.fill);
                }
            }
            if (obj.strokeOn && obj.strokeWidth > 0) addColor(obj.stroke);
            if (obj.type == ObjType::Text) {
                for (const TextRun &r : obj.textRuns)
                    if (r.color.isValid()) addColor(r.color);
            }
        }
        if (o.includeFonts && obj.type == ObjType::Text) {
            addFont(obj.fontFamily);
            for (const TextRun &r : obj.textRuns)
                if (!r.fontFamily.isEmpty()) addFont(r.fontFamily);
        }
        if (o.includeShadows) {
            const bool isText = obj.type == ObjType::Text;
            for (const LiveEffect &e : obj.effects) addShadow(e, isText);
        }
    };

    if (fi >= 0 && fi < doc.s.frames.size()) {
        const Frame &fr = doc.s.frames[fi];
        for (int li = 0; li < doc.s.layers.size() && li < fr.layers.size(); ++li) {
            if (!doc.s.layers[li].visible || doc.s.layers[li].web) continue;
            for (const VObject &top : fr.layers[li]) top.forEachNested(visit);
        }
    }

    const QString pre = o.prefix;
    QString out;
    out += QStringLiteral("/* CSS Variables exported by %1 %2 */\n:root {\n")
               .arg(QStringLiteral(LW_PRODUCT_NAME), QStringLiteral(LW_VERSION));
    if (o.includeColors && !colors.isEmpty()) {
        out += QStringLiteral("  /* Colours / Swatches */\n");
        for (int i = 0; i < colors.size(); ++i)
            out += QStringLiteral("  --%1color-%2: %3;\n").arg(pre).arg(i + 1).arg(colors[i]);
    }
    if (o.includeFonts && !fonts.isEmpty()) {
        out += QStringLiteral("  /* Fonts */\n");
        for (int i = 0; i < fonts.size(); ++i)
            out += QStringLiteral("  --%1font-%2: %3;\n").arg(pre).arg(i + 1).arg(fonts[i]);
    }
    if (o.includeShadows && !shadows.isEmpty()) {
        out += QStringLiteral("  /* Shadows */\n");
        for (int i = 0; i < shadows.size(); ++i)
            out += QStringLiteral("  --%1shadow-%2: %3;\n").arg(pre).arg(i + 1).arg(shadows[i]);
    }
    out += QStringLiteral("}\n");
    return out;
}

bool exportCssVariables(const Document &doc, const QString &cssPath, int frame,
                        const CssVarsOptions &o, QString *err) {
    QSaveFile f(cssPath);
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(cssVariables(doc, frame, o).toUtf8());
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}

QString canvasToHtml(const Document &doc, int frame, const CanvasHtmlOptions &o) {
    const int fi = (frame < 0 || frame >= doc.s.frames.size()) ? qBound(0, doc.curFrame, qMax(0, int(doc.s.frames.size()) - 1)) : frame;
    const QString title = o.title.isEmpty() ? doc.title() : o.title;
    const QRect canvasRect(0, 0, qMax(1, doc.s.width), qMax(1, doc.s.height));

    QStringList cssRules;
    QStringList bodyItems;
    QSet<QString> usedClasses;
    auto nextClass = [&](const VObject &obj) {
        QString base = sanitizeClass(obj.name.isEmpty() ? objTypeKey(obj.type) : obj.name, QStringLiteral("el-"));
        QString cls = QStringLiteral("lw-%1").arg(base);
        QString uniq = cls;
        for (int k = 2; usedClasses.contains(uniq); ++k) uniq = QStringLiteral("%1-%2").arg(cls).arg(k);
        usedClasses.insert(uniq);
        return uniq;
    };

    SymbolScope scope(&doc.s.symbols);

    auto emitBitmapImg = [&](const VObject &obj, const QString &cls) {
        QRect area;
        const QImage img = render::renderObject(obj, &area, canvasRect);
        if (img.isNull() || area.isEmpty()) return;
        const QString uri = pngBase64DataUri(img);
        QStringList d;
        d << QStringLiteral("position: absolute")
          << QStringLiteral("left: %1px").arg(area.left())
          << QStringLiteral("top: %1px").arg(area.top())
          << QStringLiteral("width: %1px").arg(area.width())
          << QStringLiteral("height: %1px").arg(area.height())
          << QStringLiteral("display: block");
        if (obj.opacity < 100) d << QStringLiteral("opacity: %1").arg(num(qBound(0, obj.opacity, 100) / 100.0));
        const QString bm = cssBlendMode(obj.blend);
        if (!bm.isEmpty()) d << QStringLiteral("mix-blend-mode: %1").arg(bm);
        cssRules << QStringLiteral(".%1 { %2; }").arg(cls, d.join(QStringLiteral("; ")));
        bodyItems << QStringLiteral("  <img class=\"%1\" src=\"%2\" width=\"%3\" height=\"%4\" alt=\"%5\">")
                         .arg(cls, uri).arg(area.width()).arg(area.height()).arg(escHtml(obj.displayName()));
    };

    auto emitInlineSvg = [&](const VObject &obj, const QString &cls) {
        QRectF vb;
        const QString svg = docio::objectToSvg(obj, doc.s.symbols, &vb, cls + QLatin1Char('-'));
        QStringList d;
        d << QStringLiteral("position: absolute")
          << QStringLiteral("left: %1px").arg(num(vb.left()))
          << QStringLiteral("top: %1px").arg(num(vb.top()))
          << QStringLiteral("width: %1px").arg(num(vb.width()))
          << QStringLiteral("height: %1px").arg(num(vb.height()))
          << QStringLiteral("overflow: visible")
          << QStringLiteral("pointer-events: none");
        cssRules << QStringLiteral(".%1 { %2; }").arg(cls, d.join(QStringLiteral("; ")));
        bodyItems << QStringLiteral("  <div class=\"%1\">%2</div>").arg(cls, svg);
    };

    std::function<void(const VObject &)> emitObj = [&](const VObject &obj) {
        if (!obj.visible || obj.opacity <= 0 || obj.isWeb()) return;

        if (obj.type == ObjType::Group) {
            bool anyFx = false;
            for (const LiveEffect &e : obj.effects) anyFx |= e.enabled;
            if (!obj.maskActive() && !anyFx && obj.opacity >= 100 && obj.blend == BlendMode::Normal) {
                for (const VObject &child : obj.children) emitObj(child);
                return;
            }
            emitBitmapImg(obj, nextClass(obj));
            return;
        }

        const QString cls = nextClass(obj);

        if (obj.type == ObjType::Bitmap || obj.type == ObjType::Instance) {
            emitBitmapImg(obj, cls);
            return;
        }

        if (hasPixelOnlyFeatures(obj)) {
            emitBitmapImg(obj, cls);
            return;
        }

        if (obj.type == ObjType::Path || obj.type == ObjType::AutoShape
            || (obj.type == ObjType::Text && (obj.textOnPath || obj.textOrientation != 0))) {
            emitInlineSvg(obj, cls);
            return;
        }

        const QStringList decls = objectDeclarations(obj, true);
        cssRules << QStringLiteral(".%1 { %2; }").arg(cls, decls.join(QStringLiteral("; ")));
        if (obj.type == ObjType::Text) {
            bodyItems << QStringLiteral("  <div class=\"%1\">%2</div>").arg(cls, renderRichTextSpans(obj));
        } else {
            bodyItems << QStringLiteral("  <div class=\"%1\"></div>").arg(cls);
        }
    };

    if (fi >= 0 && fi < doc.s.frames.size()) {
        const Frame &fr = doc.s.frames[fi];
        for (int li = 0; li < doc.s.layers.size() && li < fr.layers.size(); ++li) {
            if (!doc.s.layers[li].visible || doc.s.layers[li].web) continue;
            for (const VObject &obj : fr.layers[li]) emitObj(obj);
        }
    }

    QString html;
    html += QStringLiteral("<!DOCTYPE html>\n<html lang=\"en\">\n<head>\n<meta charset=\"utf-8\">\n"
                           "<meta name=\"viewport\" content=\"width=device-width, initial-scale=1\">\n"
                           "<title>%1</title>\n"
                           "<!-- Generated by %2 %3 -->\n<style>\n")
                .arg(escHtml(title), QStringLiteral(LW_PRODUCT_NAME), QStringLiteral(LW_VERSION));
    if (o.includeCssVariables) {
        html += cssVariables(doc, fi);
        html += QLatin1Char('\n');
    }
    html += QStringLiteral("*, *::before, *::after { box-sizing: border-box; }\n");
    if (o.centerCanvas) {
        html += QStringLiteral("body { margin: 0; min-height: 100vh; display: flex; align-items: center; justify-content: center; background: #f0f0f0; }\n");
    } else {
        html += QStringLiteral("body { margin: 0; }\n");
    }
    html += QStringLiteral(".lw-canvas { position: relative; width: %1px; height: %2px; overflow: hidden; background: %3; }\n")
                .arg(canvasRect.width()).arg(canvasRect.height()).arg(cssColor(doc.s.canvasColor));
    for (const QString &rule : cssRules) html += rule + QLatin1Char('\n');
    html += QStringLiteral("</style>\n</head>\n<body>\n<div class=\"lw-canvas\">\n");
    for (const QString &item : bodyItems) html += item + QLatin1Char('\n');
    html += QStringLiteral("</div>\n</body>\n</html>\n");
    return html;
}

bool exportCanvasHtml(const Document &doc, const QString &htmlPath, int frame,
                      const CanvasHtmlOptions &o, QString *err) {
    QSaveFile f(htmlPath);
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(canvasToHtml(doc, frame, o).toUtf8());
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    return true;
}


bool exportSpriteSheet(const Document &doc, const QString &cssPath, int frame,
                       const SpriteOptions &o, SpriteResult *res, QString *err) {
    const int fi = (frame < 0 || frame >= doc.s.frames.size())
                       ? qBound(0, doc.curFrame, qMax(0, int(doc.s.frames.size()) - 1))
                       : frame;
    const QString classPrefix = sanitizeClassPrefix(o.classPrefix);
    const int web = doc.webLayer();
    const QSize canvas(doc.s.width, doc.s.height);
    QVector<SpriteEntry> entries;
    QSet<QString> usedNames;
    if (web >= 0 && !doc.s.frames.isEmpty()) {
        int idx = 0;
        for (const VObject &obj : doc.s.frames[0].layers[web]) {
            if (obj.type != ObjType::Slice || !obj.visible) continue;
            const QRectF b = obj.bounds();
            const QRect r = QRect(QPoint(qRound(b.left()), qRound(b.top())),
                                  QPoint(qRound(b.right()) - 1, qRound(b.bottom()) - 1))
                                .intersected(QRect(QPoint(0, 0), canvas));
            if (r.isEmpty()) continue;
            ++idx;
            const QString rawName = obj.name.isEmpty() ? QStringLiteral("slice-%1").arg(idx) : obj.name;
            QString cls = sanitizeClass(rawName, QStringLiteral("item-"));
            QString uniq = cls;
            for (int k = 2; usedNames.contains(uniq); ++k) uniq = QStringLiteral("%1-%2").arg(cls).arg(k);
            usedNames.insert(uniq);
            SpriteEntry e;
            e.name = rawName;
            e.className = classPrefix + uniq;
            e.srcRect = r;
            entries << e;
        }
    }
    if (entries.isEmpty()) {
        if (err) *err = QStringLiteral("The document has no visible slices.");
        return false;
    }

    const int pad = qBound(0, o.padding, 64);
    QVector<int> order(entries.size());
    for (int i = 0; i < entries.size(); ++i) order[i] = i;
    std::sort(order.begin(), order.end(), [&](int a, int b) {
        if (entries[a].srcRect.height() != entries[b].srcRect.height())
            return entries[a].srcRect.height() > entries[b].srcRect.height();
        return entries[a].srcRect.width() > entries[b].srcRect.width();
    });

    qint64 totalArea = 0;
    int maxW = 0;
    for (const SpriteEntry &e : entries) {
        const int w = e.srcRect.width() + pad;
        const int h = e.srcRect.height() + pad;
        totalArea += qint64(w) * qint64(h);
        if (w > maxW) maxW = w;
    }
    const int targetW = qMax(maxW + pad, int(std::ceil(std::sqrt(double(totalArea) * 1.25))));

    int curX = pad, curY = pad, shelfH = 0;
    int atlasW = 0, atlasH = 0;
    for (int idx : order) {
        SpriteEntry &e = entries[idx];
        const int w = e.srcRect.width(), h = e.srcRect.height();
        if (curX > pad && curX + w + pad > targetW) {
            curX = pad;
            curY += shelfH + pad;
            shelfH = 0;
        }
        e.dstPos = QPoint(curX, curY);
        curX += w + pad;
        if (h > shelfH) shelfH = h;
        if (curX > atlasW) atlasW = curX;
        if (curY + shelfH + pad > atlasH) atlasH = curY + shelfH + pad;
    }
    atlasW = qMax(1, atlasW);
    atlasH = qMax(1, atlasH);

    const QImage rendered = doc.render(fi, true);
    QImage atlas(atlasW, atlasH, QImage::Format_ARGB32_Premultiplied);
    atlas.fill(Qt::transparent);
    {
        QPainter p(&atlas);
        for (const SpriteEntry &e : entries)
            p.drawImage(e.dstPos, rendered, e.srcRect);
    }

    QFileInfo ci(cssPath);
    QDir dir = ci.absoluteDir();
    if (!dir.mkpath(QStringLiteral("."))) {
        if (err) *err = QStringLiteral("cannot create %1").arg(dir.absolutePath());
        return false;
    }
    ExportOptions eo;
    eo.format = ImageIO::available(o.format) ? o.format : Fmt::PNG;
    eo.quality = qBound(1, o.quality, 100);
    eo.animated = false;
    const QString ext = ImageIO::extension(eo.format);
    const QString imgBase = o.imageBaseName.isEmpty()
                                ? (ci.completeBaseName().isEmpty() ? QStringLiteral("sprites") : ci.completeBaseName())
                                : o.imageBaseName;
    const QString img1xName = imgBase + QLatin1Char('.') + ext;
    const QString img1xPath = dir.filePath(img1xName);

    QStringList written;
    {
        ImageSeq seq;
        seq.width = atlasW; seq.height = atlasH;
        seq.frames.append({atlas, 100});
        QString why;
        if (!ImageIO::write(img1xPath, seq, eo, &why)) {
            if (err) *err = QStringLiteral("%1: %2").arg(img1xPath, why);
            return false;
        }
        written << img1xPath;
    }

    QString img2xName;
    if (o.retina2x) {
        // Render the whole document once at 2x, then blit each sprite's rect (like the 1x path).
        QImage rendered2x(qMax(1, doc.s.width) * 2, qMax(1, doc.s.height) * 2, QImage::Format_ARGB32_Premultiplied);
        rendered2x.fill(Qt::transparent);
        {
            QPainter p(&rendered2x);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            p.scale(2.0, 2.0);
            p.fillRect(QRectF(0, 0, doc.s.width, doc.s.height), doc.s.canvasColor);
            SymbolScope scope(&doc.s.symbols);
            const QRect clip(0, 0, doc.s.width, doc.s.height);
            if (fi >= 0 && fi < doc.s.frames.size()) {
                const Frame &fr = doc.s.frames[fi];
                for (int li = 0; li < doc.s.layers.size() && li < fr.layers.size(); ++li) {
                    if (!doc.s.layers[li].visible || doc.s.layers[li].web) continue;
                    for (const VObject &obj : fr.layers[li])
                        render::drawObject(p, obj, clip);
                }
            }
        }
        QImage atlas2x(atlasW * 2, atlasH * 2, QImage::Format_ARGB32_Premultiplied);
        atlas2x.fill(Qt::transparent);
        {
            QPainter p(&atlas2x);
            for (const SpriteEntry &e : entries) {
                const QRect src2x(e.srcRect.x() * 2, e.srcRect.y() * 2, e.srcRect.width() * 2, e.srcRect.height() * 2);
                p.drawImage(QPoint(e.dstPos.x() * 2, e.dstPos.y() * 2), rendered2x, src2x);
            }
        }
        img2xName = imgBase + QStringLiteral("@2x.") + ext;
        const QString img2xPath = dir.filePath(img2xName);
        ImageSeq seq;
        seq.width = atlas2x.width(); seq.height = atlas2x.height();
        seq.frames.append({atlas2x, 100});
        QString why;
        if (!ImageIO::write(img2xPath, seq, eo, &why)) {
            if (err) *err = QStringLiteral("%1: %2").arg(img2xPath, why);
            return false;
        }
        written << img2xPath;
    }

    QString css;
    css += QStringLiteral("/* CSS Sprite Sheet exported by %1 %2 */\n")
               .arg(QStringLiteral(LW_PRODUCT_NAME), QStringLiteral(LW_VERSION));
    QStringList allSelectors;
    for (const SpriteEntry &e : entries) allSelectors << (QLatin1Char('.') + e.className);
    css += allSelectors.join(QStringLiteral(",\n"))
         + QStringLiteral(" {\n  display: inline-block;\n  background-image: url('%1');\n"
                          "  background-repeat: no-repeat;\n  background-size: %2px %3px;\n}\n\n")
               .arg(img1xName).arg(atlasW).arg(atlasH);
    for (const SpriteEntry &e : entries) {
        css += QStringLiteral(".%1 {\n  width: %2px;\n  height: %3px;\n  background-position: %4px %5px;\n}\n")
                   .arg(e.className).arg(e.srcRect.width()).arg(e.srcRect.height())
                   .arg(-e.dstPos.x()).arg(-e.dstPos.y());
    }
    if (o.retina2x && !img2xName.isEmpty()) {
        css += QStringLiteral("\n@media (-webkit-min-device-pixel-ratio: 2), (min-resolution: 192dpi) {\n  ")
             + allSelectors.join(QStringLiteral(",\n  "))
             + QStringLiteral(" {\n    background-image: url('%1');\n  }\n}\n").arg(img2xName);
    }

    QSaveFile f(cssPath);
    if (!f.open(QIODevice::WriteOnly)) {
        if (err) *err = f.errorString();
        return false;
    }
    f.write(css.toUtf8());
    if (!f.commit()) {
        if (err) *err = f.errorString();
        return false;
    }
    written.prepend(cssPath);

    if (res) {
        res->atlasSize = QSize(atlasW, atlasH);
        res->entries = entries;
        res->writtenFiles = written;
        res->css = css;
    }
    return true;
}

const QVector<SocialPreset> &socialPresets() {
    static const QVector<SocialPreset> kSocial = {
        {"Open Graph (Facebook / LinkedIn)", 1200, 630, "summary_large_image"},
        {"Twitter / X Large Card", 1200, 675, "summary_large_image"},
        {"Twitter / X Summary / Square", 1200, 1200, "summary"},
        {"Instagram Post (Portrait)", 1080, 1350, "summary_large_image"},
        {"YouTube Thumbnail", 1280, 720, "summary_large_image"},
    };
    return kSocial;
}

QString socialMetaSnippet(const SocialMetaOptions &o) {
    QString s;
    const QString ogType = o.ogType.isEmpty() ? QStringLiteral("website") : o.ogType;
    const QString twCard = o.twitterCard.isEmpty() ? QStringLiteral("summary_large_image") : o.twitterCard;
    s += QStringLiteral("<!-- Open Graph -->\n");
    s += QStringLiteral("<meta property=\"og:type\" content=\"%1\">\n").arg(escHtml(ogType));
    if (!o.title.isEmpty())
        s += QStringLiteral("<meta property=\"og:title\" content=\"%1\">\n").arg(escHtml(o.title));
    if (!o.description.isEmpty())
        s += QStringLiteral("<meta property=\"og:description\" content=\"%1\">\n").arg(escHtml(o.description));
    if (!o.pageUrl.isEmpty())
        s += QStringLiteral("<meta property=\"og:url\" content=\"%1\">\n").arg(escHtml(o.pageUrl));
    if (!o.imageUrl.isEmpty()) {
        s += QStringLiteral("<meta property=\"og:image\" content=\"%1\">\n").arg(escHtml(o.imageUrl));
        if (o.width > 0)
            s += QStringLiteral("<meta property=\"og:image:width\" content=\"%1\">\n").arg(o.width);
        if (o.height > 0)
            s += QStringLiteral("<meta property=\"og:image:height\" content=\"%1\">\n").arg(o.height);
    }
    s += QStringLiteral("<!-- Twitter / X Card -->\n");
    s += QStringLiteral("<meta name=\"twitter:card\" content=\"%1\">\n").arg(escHtml(twCard));
    if (!o.title.isEmpty())
        s += QStringLiteral("<meta name=\"twitter:title\" content=\"%1\">\n").arg(escHtml(o.title));
    if (!o.description.isEmpty())
        s += QStringLiteral("<meta name=\"twitter:description\" content=\"%1\">\n").arg(escHtml(o.description));
    if (!o.imageUrl.isEmpty())
        s += QStringLiteral("<meta name=\"twitter:image\" content=\"%1\">\n").arg(escHtml(o.imageUrl));
    return s;
}

bool exportSocialShareImage(const Document &doc, int frame, const QString &imagePath,
                            int targetW, int targetH, const ExportOptions &eo,
                            const SocialMetaOptions &metaIn, QString *snippetOut, QString *err) {
    const int fi = (frame < 0 || frame >= doc.s.frames.size())
                       ? qBound(0, doc.curFrame, qMax(0, int(doc.s.frames.size()) - 1))
                       : frame;
    targetW = qMax(1, targetW);
    targetH = qMax(1, targetH);

    QImage out(targetW, targetH, QImage::Format_ARGB32_Premultiplied);
    out.fill(doc.s.canvasColor.alpha() > 0 ? doc.s.canvasColor : QColor(Qt::white));
    if (fi >= 0 && fi < doc.s.frames.size() && doc.s.width > 0 && doc.s.height > 0) {
        const double sx = double(targetW) / double(doc.s.width);
        const double sy = double(targetH) / double(doc.s.height);
        const double sc = qMax(sx, sy);
        const double ox = (double(targetW) - double(doc.s.width) * sc) * 0.5;
        const double oy = (double(targetH) - double(doc.s.height) * sc) * 0.5;
        QPainter p(&out);
        p.setRenderHint(QPainter::Antialiasing, true);
        p.setRenderHint(QPainter::SmoothPixmapTransform, true);
        p.translate(ox, oy);
        p.scale(sc, sc);
        SymbolScope scope(&doc.s.symbols);
        const Frame &fr = doc.s.frames[fi];
        const QRect clip(0, 0, doc.s.width, doc.s.height);
        for (int li = 0; li < doc.s.layers.size() && li < fr.layers.size(); ++li) {
            if (!doc.s.layers[li].visible || doc.s.layers[li].web) continue;
            for (const VObject &obj : fr.layers[li])
                render::drawObject(p, obj, clip);
        }
    }

    ExportOptions e = eo;
    e.animated = false;
    if (!ImageIO::available(e.format)) e.format = Fmt::PNG;
    ImageSeq seq;
    seq.width = targetW;
    seq.height = targetH;
    seq.frames.append({out, 100});
    QString why;
    if (!ImageIO::write(imagePath, seq, e, &why)) {
        if (err) *err = QStringLiteral("%1: %2").arg(imagePath, why);
        return false;
    }

    SocialMetaOptions meta = metaIn;
    meta.width = targetW;
    meta.height = targetH;
    if (meta.imageUrl.isEmpty()) meta.imageUrl = QFileInfo(imagePath).fileName();
    if (meta.title.isEmpty()) meta.title = doc.title();
    const QString snippet = socialMetaSnippet(meta);
    if (snippetOut) *snippetOut = snippet;

    const QFileInfo fiPath(imagePath);
    const QString metaPath = fiPath.absoluteDir().filePath(fiPath.completeBaseName() + QStringLiteral("-meta.html"));
    QSaveFile mf(metaPath);
    if (!mf.open(QIODevice::WriteOnly)) {
        if (err) *err = QStringLiteral("%1: %2").arg(metaPath, mf.errorString());
        return false;
    }
    mf.write(snippet.toUtf8());
    if (!mf.commit()) {
        if (err) *err = QStringLiteral("%1: %2").arg(metaPath, mf.errorString());
        return false;
    }
    return true;
}

} // namespace cssexport
