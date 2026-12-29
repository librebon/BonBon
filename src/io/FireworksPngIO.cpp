#include "FireworksPngIO.h"
#include "core/Render.h"
#include <QBuffer>
#include <QHash>
#include <QPainter>
#include <QtEndian>
#include <zlib.h>
#include <cmath>
#include <cstring>
#include <limits>

namespace fwpng {

// ------------------------------------------------------------------ zlib
static QByteArray inflateAll(const QByteArray &in, bool *ok, qint64 limit = 512LL * 1024 * 1024) {
    *ok = false;
    QByteArray out;
    if (in.isEmpty()) return out;
    z_stream zs;
    std::memset(&zs, 0, sizeof zs);
    if (inflateInit(&zs) != Z_OK) return out;
    zs.next_in = reinterpret_cast<Bytef *>(const_cast<char *>(in.constData()));
    zs.avail_in = uInt(in.size());
    char buf[65536];
    int ret = Z_OK;
    while (ret != Z_STREAM_END) {
        zs.next_out = reinterpret_cast<Bytef *>(buf);
        zs.avail_out = sizeof buf;
        ret = inflate(&zs, Z_NO_FLUSH);
        const qsizetype got = qsizetype(sizeof buf) - qsizetype(zs.avail_out);
        if (got > 0) out.append(buf, got);
        if (out.size() > limit) { inflateEnd(&zs); out.clear(); return out; }
        if (ret == Z_STREAM_END) break;
        if (ret != Z_OK) { inflateEnd(&zs); out.clear(); return out; }
        if (got == 0 && zs.avail_in == 0) { inflateEnd(&zs); out.clear(); return out; }
    }
    inflateEnd(&zs);
    *ok = true;
    return out;
}

// ------------------------------------------------------------------ PNG chunks
struct Chunk { QByteArray type; QByteArray data; };

static bool readChunks(const QByteArray &d, QVector<Chunk> &out) {
    if (d.size() < 8 || !d.startsWith(QByteArray("\x89PNG\r\n\x1a\n", 8))) return false;
    qsizetype p = 8;
    while (p + 12 <= d.size()) {
        const quint32 n = qFromBigEndian<quint32>(d.constData() + p);
        if (n > quint32(std::numeric_limits<qint32>::max())) return false;
        if (p + 12 + qsizetype(n) > d.size()) return false;
        Chunk c;
        c.type = d.mid(p + 4, 4);
        c.data = d.mid(p + 8, qsizetype(n));
        out.append(c);
        p += 12 + qsizetype(n);
        if (c.type == "IEND") break;
    }
    return !out.isEmpty() && out.first().type == "IHDR";
}

bool isFireworksPng(const QByteArray &png) {
    QVector<Chunk> ch;
    if (!readChunks(png, ch)) return false;
    bool ts = false, fw = false;
    for (const Chunk &c : ch) {
        if (c.type == "mkTS") ts = true;
        if (c.type == "mkBF" || c.type == "mkBT" || c.type == "mkBS") fw = true;
    }
    return ts && fw;
}

// ------------------------------------------------------------------ mkTS tree
struct Node {
    QByteArray name;
    char typ = 'v';
    QVector<Node> kids;
    qint64 i = 0;
    double f = 0;
    bool b = false;
    QString s;

    const Node *child(const char *k) const {
        for (const Node &c : kids) if (c.name == k) return &c;
        return nullptr;
    }
    bool has(const char *k) const { return child(k) != nullptr; }
    double num(const char *k, double def = 0) const {
        const Node *c = child(k);
        if (!c) return def;
        if (c->typ == 'f') return c->f;
        if (c->typ == 'i') return double(c->i);
        if (c->typ == 'b') return c->b ? 1 : 0;
        return def;
    }
    qint64 integer(const char *k, qint64 def = 0) const {
        const Node *c = child(k);
        if (!c) return def;
        if (c->typ == 'i') return c->i;
        if (c->typ == 'f') return qint64(c->f);
        if (c->typ == 'b') return c->b ? 1 : 0;
        return def;
    }
    bool boolean(const char *k, bool def = false) const {
        const Node *c = child(k);
        if (!c) return def;
        if (c->typ == 'b') return c->b;
        if (c->typ == 'i') return c->i != 0;
        return def;
    }
    QString str(const char *k, const QString &def = QString()) const {
        const Node *c = child(k);
        return c && c->typ == 's' ? c->s : def;
    }
};

class TreeParser {
public:
    explicit TreeParser(const QByteArray &d) : m_d(d) {}
    bool parse(Node &root) {
        // the stream is a sequence of roots; the document is the first "MKB" (or first) container
        QVector<Node> roots;
        while (m_p < m_d.size()) {
            Node n;
            if (!node(n, 0)) return false;
            roots.append(n);
            if (roots.size() > 64) break;
        }
        if (roots.isEmpty()) { m_err = QStringLiteral("empty Fireworks object tree"); return false; }
        for (const Node &r : roots) if (r.name == "MKB") { root = r; return true; }
        root = roots.first();
        return true;
    }
    QString error() const { return m_err; }

private:
    bool fail(const char *why) { if (m_err.isEmpty()) m_err = QStringLiteral("malformed Fireworks object tree (%1 at byte %2)").arg(QLatin1String(why)).arg(m_p); return false; }
    bool node(Node &n, int depth) {
        if (depth > 128) return fail("too deep");
        if (m_p + 5 > m_d.size()) return fail("truncated");
        n.name = m_d.mid(m_p, 3);
        n.typ = m_d.at(m_p + 3);
        if (m_d.at(m_p + 4) != '{') return fail("expected '{'");
        m_p += 5;
        switch (n.typ) {
        case 'v':
            while (true) {
                if (m_p >= m_d.size()) return fail("unterminated container");
                if (m_d.at(m_p) == '}') { ++m_p; return true; }
                Node c;
                if (!node(c, depth + 1)) return false;
                n.kids.append(c);
                if (n.kids.size() > 4000000) return fail("too many nodes");
            }
        case 's': {
            if (m_p + 2 > m_d.size()) return fail("truncated string");
            const int len = (uchar(m_d.at(m_p)) << 8) | uchar(m_d.at(m_p + 1));
            m_p += 2;
            if (m_p + qsizetype(2) * len + 1 > m_d.size()) return fail("truncated string");
            n.s.resize(len);
            for (int k = 0; k < len; ++k)
                n.s[k] = QChar(ushort((uchar(m_d.at(m_p + qsizetype(2) * k)) << 8) | uchar(m_d.at(m_p + qsizetype(2) * k + 1))));
            m_p += qsizetype(2) * len;
            if (m_d.at(m_p) != '}') return fail("unterminated string");
            ++m_p;
            return true;
        }
        case 'i': case 'f': case 'b': {
            const qsizetype e = m_d.indexOf('}', m_p);
            if (e < 0 || e - m_p > 64) return fail("unterminated value");
            const QByteArray raw = m_d.mid(m_p, e - m_p).trimmed();
            m_p = e + 1;
            if (n.typ == 'f') {
                bool ok = false;
                n.f = raw.toDouble(&ok);
                if (!ok || !std::isfinite(n.f)) n.f = 0;
            } else {
                bool ok = false;
                n.i = raw.toLongLong(&ok, 16);
                if (!ok) n.i = 0;
                n.b = n.i != 0;
            }
            return true;
        }
        default:
            return fail("unknown node type");
        }
    }
    const QByteArray &m_d;
    qsizetype m_p = 0;
    QString m_err;
};

// ------------------------------------------------------------------ tiles
struct Tiles {
    QHash<quint32, QByteArray> raw;   // tile id -> 128*128*4 straight ARGB bytes
};

static const int kTile = 128;

static void readTiles(const QVector<Chunk> &ch, Tiles &t) {
    for (const Chunk &c : ch) {
        if (c.type != "mkBT" || c.data.size() <= 76) continue;
        if (uchar(c.data.at(0)) != 0xfa || uchar(c.data.at(1)) != 0xce || uchar(c.data.at(2)) != 0xca || uchar(c.data.at(3)) != 0xfe) continue;
        const quint32 id = qFromBigEndian<quint32>(c.data.constData() + 4);
        bool ok = false;
        QByteArray px = inflateAll(c.data.mid(76), &ok, kTile * kTile * 4 + 16);
        if (!ok || px.size() < kTile * kTile * 4) continue;
        px.truncate(kTile * kTile * 4);
        t.raw.insert(id, px);
    }
}

static inline QRgb argbToRgb(quint32 v) {
    return qRgba(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255), int((v >> 24) & 255));
}

// Assemble an IMG / MSK node's TIL list into a straight-alpha ARGB32 image of WPX x HPX.
static QImage assembleImage(const Node &img, const Tiles &tiles, bool *ok) {
    *ok = false;
    const qint64 w = img.integer("WPX"), h = img.integer("HPX");
    qint64 tsz = img.integer("TSZ", kTile);
    if (tsz <= 0 || tsz > kTile) tsz = kTile;
    if (w <= 0 || h <= 0 || w > 65535 || h > 65535 || w * h > 256LL * 1024 * 1024) return QImage();
    const Node *til = img.child("TIL");
    if (!til) return QImage();
    QImage out(int(w), int(h), QImage::Format_ARGB32);
    out.fill(Qt::transparent);
    const int cols = int((w + tsz - 1) / tsz);
    const int rows = int((h + tsz - 1) / tsz);
    if (til->kids.size() < qsizetype(cols) * rows) {
        // tolerate short lists: missing tiles stay transparent
    }
    for (int i = 0; i < til->kids.size() && i < qsizetype(cols) * rows; ++i) {
        const Node &e = til->kids[i];
        const int tx = (i % cols) * int(tsz), ty = (i / cols) * int(tsz);
        const int cw = int(qMin<qint64>(tsz, w - tx)), chh = int(qMin<qint64>(tsz, h - ty));
        if (cw <= 0 || chh <= 0) continue;
        if (e.name == "TID") {
            auto it = tiles.raw.constFind(quint32(e.i));
            if (it == tiles.raw.constEnd()) continue;
            const uchar *src = reinterpret_cast<const uchar *>(it->constData());
            for (int y = 0; y < chh; ++y) {
                QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(ty + y)) + tx;
                const uchar *s = src + qsizetype(y) * kTile * 4;
                for (int x = 0; x < cw; ++x, s += 4)
                    dst[x] = qRgba(s[1], s[2], s[3], s[0]);
            }
        } else if (e.name == "TMC") {
            const QRgb c = argbToRgb(quint32(e.i));
            for (int y = 0; y < chh; ++y) {
                QRgb *dst = reinterpret_cast<QRgb *>(out.scanLine(ty + y)) + tx;
                for (int x = 0; x < cw; ++x) dst[x] = c;
            }
        }
    }
    *ok = true;
    return out;
}

// ------------------------------------------------------------------ helpers
static QColor argbColor(qint64 v) {
    const quint32 u = quint32(v);
    return QColor(int((u >> 16) & 255), int((u >> 8) & 255), int(u & 255), int((u >> 24) & 255));
}

static QColor parseHexColor(const QString &s, bool *hasAlpha = nullptr) {
    QString t = s.trimmed();
    if (t.startsWith('#')) t = t.mid(1);
    bool ok = false;
    const quint32 v = t.toUInt(&ok, 16);
    if (hasAlpha) *hasAlpha = t.size() > 6;
    if (!ok) return QColor();
    // effect colours are written #RRGGBB or #RRGGBBAA
    if (t.size() > 6) return QColor(int((v >> 24) & 255), int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
    return QColor(int((v >> 16) & 255), int((v >> 8) & 255), int(v & 255));
}

static void blitStraight(QImage &dst, const QImage &srcStraight, int x, int y) {
    QPainter p(&dst);
    p.drawImage(x, y, srcStraight.convertToFormat(QImage::Format_ARGB32_Premultiplied));
}

struct ObjResult {
    bool hasNative = false;
    VObject native;
    bool hasPixels = false;
    QImage pixels;       // straight ARGB32
    QPoint pixelPos;
    QByteArray fwType;   // mkTS node name (IMG, TXT, PTH, GRP, URL, ...)
    bool visible = true; // the object's own VIS flag (absent = visible)
};

static BlendMode blendFromFw(qint64 v);

static void applyEffects(const Node &obj, VObject &o, QStringList &notes) {
    const Node *efl = obj.child("EFL");
    if (!efl) return;
    for (const Node &eps : efl->kids) {
        if (eps.name != "EPS") continue;
        QHash<QString, QString> kv;
        for (const Node &d : eps.kids) if (d.name == "DCE") kv.insert(d.str("DCK"), d.str("DCV"));
        const QString ui = kv.value(QStringLiteral("mkbFile_WriteOnly_TemporaryEffectUiName"));
        const QString id = kv.value(QStringLiteral("EffectMoaID")).toLower();
        auto num = [&](const char *k, double def) { bool ok = false; double v = kv.value(QLatin1String(k)).toDouble(&ok); return ok ? v : def; };
        LiveEffect e;
        bool known = true;
        if (ui == QLatin1String("Drop Shadow") || id.startsWith(QLatin1String("{a7944db8"))) {
            e = LiveEffect::make(EffectType::DropShadow);
            bool ha = false;
            QColor c = parseHexColor(kv.value(QStringLiteral("ShadowColor")), &ha);
            if (c.isValid()) { e.color = QColor(c.red(), c.green(), c.blue()); e.opacity = ha ? qRound(c.alpha() * 100.0 / 255.0) : 100; }
            e.softness = num("ShadowBlur", 4);
            e.distance = num("ShadowDistance", 7);
            e.angle = num("ShadowAngle", 315);
        } else if (ui == QLatin1String("Inner Shadow") || id.startsWith(QLatin1String("{5600f702"))) {
            e = LiveEffect::make(EffectType::InnerShadow);
            bool ha = false;
            QColor c = parseHexColor(kv.value(QStringLiteral("ShadowColor")), &ha);
            if (c.isValid()) { e.color = QColor(c.red(), c.green(), c.blue()); e.opacity = ha ? qRound(c.alpha() * 100.0 / 255.0) : 100; }
            e.softness = num("ShadowBlur", 4);
            e.distance = num("ShadowDistance", 7);
            e.angle = num("ShadowAngle", 315);
        } else if (ui == QLatin1String("Glow") || ui == QLatin1String("Inner Glow") || id.startsWith(QLatin1String("{2ba87123"))
                   || (id.startsWith(QLatin1String("{7fe61102")) && kv.value(QStringLiteral("BevelType")) == QLatin1String("4"))) {
            const bool inner = ui == QLatin1String("Inner Glow") || id.startsWith(QLatin1String("{2ba87123"));
            e = LiveEffect::make(inner ? EffectType::InnerGlow : EffectType::OuterGlow);
            e.width = num("GlowWidth", inner ? 4 : 5);
            e.softness = num("MaskSoftness", 3);
            e.opacity = qBound(0, qRound(num("BevelContrast", 65)), 100);
            QColor c = parseHexColor(kv.value(QStringLiteral("OuterBevelColor")));
            if (c.isValid()) e.color = QColor(c.red(), c.green(), c.blue());
            const double off = num("GlowStartDistance", 0);
            if (off > 0) e.distance = off;
        } else if (id.startsWith(QLatin1String("{7fe61102")) && kv.contains(QStringLiteral("BevelType"))) {
            const QString bt = kv.value(QStringLiteral("BevelType"));
            EffectType t = EffectType::InnerBevel;
            if (bt == QLatin1String("1") || ui == QLatin1String("Outer Bevel")) t = EffectType::OuterBevel;
            else if (bt == QLatin1String("2") || ui == QLatin1String("Raised Emboss")) t = EffectType::RaisedEmboss;
            else if (bt == QLatin1String("3") || ui == QLatin1String("Inset Emboss")) t = EffectType::InsetEmboss;
            e = LiveEffect::make(t);
            e.width = num("BevelWidth", 10);
            e.softness = num("MaskSoftness", 3);
            e.angle = num("LightAngle", 135);
            e.opacity = qBound(0, qRound(num("BevelContrast", 75)), 100);
        } else if (ui == QLatin1String("Gaussian Blur...") || id.startsWith(QLatin1String("{d04ef8c0"))) {
            e = LiveEffect::make(EffectType::GaussianBlur);
            e.softness = num("gaussian_blur_radius", 4);
        } else if (ui == QLatin1String("Blur") || id.startsWith(QLatin1String("{f1cfce41"))) {
            e = LiveEffect::make(EffectType::Blur);
        } else if (ui == QLatin1String("Blur More") || id.startsWith(QLatin1String("{f1cfce42"))) {
            e = LiveEffect::make(EffectType::BlurMore);
        } else if (ui.startsWith(QLatin1String("Motion Blur")) || id.startsWith(QLatin1String("{538016b6"))) {
            e = LiveEffect::make(EffectType::MotionBlur);
            e.angle = num("motion_blur_angle", 0);
            e.distance = num("motion_blur_distance", 10);
        } else if (ui.startsWith(QLatin1String("Radial Blur")) || id.startsWith(QLatin1String("{d1c33142"))) {
            e = LiveEffect::make(EffectType::RadialBlur);
            e.amount = num("radial_blur_amount", 30);
            e.quality = qBound(1, qRound(num("radial_blur_quality", 20)), 100);
        } else if (ui.startsWith(QLatin1String("Zoom Blur")) || id.startsWith(QLatin1String("{94dbd663"))) {
            e = LiveEffect::make(EffectType::ZoomBlur);
            e.amount = num("zoom_blur_amount", 30);
            e.quality = qBound(1, qRound(num("zoom_blur_quality", 20)), 100);
        } else if (ui.startsWith(QLatin1String("Brightness/Contrast")) || id.startsWith(QLatin1String("{3439b08c"))) {
            e = LiveEffect::make(EffectType::BrightnessContrast);
            e.brightness = num("brightness_amount", 0);
            e.contrast = num("contrast_amount", 0);
        } else if (ui.startsWith(QLatin1String("Hue/Saturation")) || id.startsWith(QLatin1String("{3439b08d"))) {
            e = LiveEffect::make(EffectType::HueSaturation);
            e.hue = num("hue_amount", 0);
            e.saturation = num("saturation_amount", 0);
            e.lightness = num("lightness_amount", 0);
            e.colorize = kv.value(QStringLiteral("hls_colorize")) == QLatin1String("true");
        } else if (ui == QLatin1String("Invert") || id.startsWith(QLatin1String("{d2541291"))) {
            e = LiveEffect::make(EffectType::Invert);
        } else if (ui.startsWith(QLatin1String("Levels")) || id.startsWith(QLatin1String("{d04ef8c2"))) {
            e = LiveEffect::make(EffectType::Levels);
            auto ch = [&](int i, const char *lo, const char *hi, const char *dlo, const char *dhi, const char *g) {
                e.levels[i].inBlack = qBound(0, qRound(num(lo, 0)), 255);
                e.levels[i].inWhite = qBound(0, qRound(num(hi, 255)), 255);
                e.levels[i].outBlack = qBound(0, qRound(num(dlo, 0)), 255);
                e.levels[i].outWhite = qBound(0, qRound(num(dhi, 255)), 255);
                e.levels[i].gamma = num(g, 1);
            };
            ch(ChRGB, "source_low_rgb", "source_high_rgb", "dest_low_rgb", "dest_high_rgb", "gamma_rgb");
            ch(ChRed, "source_low_red", "source_high_red", "dest_low_red", "dest_high_red", "gamma_red");
            ch(ChGreen, "source_low_green", "source_high_green", "dest_low_green", "dest_high_green", "gamma_green");
            ch(ChBlue, "source_low_blue", "source_high_blue", "dest_low_blue", "dest_high_blue", "gamma_blue");
        } else if (ui == QLatin1String("Auto Levels") || id.startsWith(QLatin1String("{d04ef8c1"))) {
            e = LiveEffect::make(EffectType::AutoLevels);
        } else if (ui == QLatin1String("Sharpen") || id.startsWith(QLatin1String("{c20952b1"))) {
            e = LiveEffect::make(EffectType::Sharpen);
        } else if (ui == QLatin1String("Sharpen More") || id.startsWith(QLatin1String("{1f2f2591"))) {
            e = LiveEffect::make(EffectType::SharpenMore);
        } else if (ui.startsWith(QLatin1String("Unsharp Mask")) || id.startsWith(QLatin1String("{f1cfce44"))) {
            e = LiveEffect::make(EffectType::UnsharpMask);
            e.softness = num("unsharp_mask_radius", 1);
            e.amount = num("unsharp_mask_amount", 50);
            e.threshold = qRound(num("unsharp_mask_threshold", 0));
        } else if (ui.startsWith(QLatin1String("Add Noise")) || id.startsWith(QLatin1String("{e4c0f4bc"))) {
            e = LiveEffect::make(EffectType::Noise);
            e.amount = num("add_noise_amount", 15);
            e.colorNoise = kv.value(QStringLiteral("add_noise_use_color")) == QLatin1String("true");
        } else if (ui == QLatin1String("Color Fill") || id.startsWith(QLatin1String("{dd54adc0"))) {
            e = LiveEffect::make(EffectType::ColorFill);
            QColor c = parseHexColor(kv.value(QStringLiteral("Color")));
            if (c.isValid()) e.color = QColor(c.red(), c.green(), c.blue());
            e.opacity = qBound(0, qRound(num("Opacity", 100)), 100);
            e.blend = blendFromFw(qint64(num("Blendmode", 0)));
        } else if (ui == QLatin1String("Find Edges") || id.startsWith(QLatin1String("{fc7093f1"))) {
            e = LiveEffect::make(EffectType::FindEdges);
        } else if (ui == QLatin1String("Convert to Alpha") || id.startsWith(QLatin1String("{2932d5a2"))) {
            e = LiveEffect::make(EffectType::ConvertToAlpha);
        } else if (ui.startsWith(QLatin1String("Curves")) || id.startsWith(QLatin1String("{3439b08e"))) {
            e = LiveEffect::make(EffectType::Curves);
        } else {
            known = false;
        }
        if (!known) {
            notes << QStringLiteral("Live Effect \"%1\" is not imported").arg(ui.isEmpty() ? id : ui);
            continue;
        }
        if (kv.value(QStringLiteral("EffectIsVisible"), QStringLiteral("true")) == QLatin1String("false")) e.enabled = false;
        o.effects.append(e);
    }
}


static BlendMode blendFromFw(qint64 v) {
    switch (int(v)) {
    case 0x2: return BlendMode::Multiply;
    case 0x3: return BlendMode::Difference;
    case 0x4: return BlendMode::Overlay;
    case 0x5: return BlendMode::Screen;
    case 0x9: return BlendMode::Darken;
    case 0xa: return BlendMode::Lighten;
    case 0xb: return BlendMode::Hue;
    case 0xc: return BlendMode::Saturation;
    case 0xd: return BlendMode::Color;
    case 0xe: return BlendMode::Luminosity;
    case 0x11: return BlendMode::Invert;
    case 0x19: return BlendMode::Erase;
    case 0x1d: return BlendMode::Tint;
    default: return BlendMode::Normal;
    }
}

static void applyBlendOpacity(const Node &obj, VObject &o) {
    if (obj.has("BLD")) o.blend = blendFromFw(obj.integer("BLD"));
    if (obj.has("OPA")) o.opacity = qBound(0, qRound(obj.num("OPA") / 10.0), 100);
}

static void applyGradientHandles(const Node &obj, VObject &o) {
    if (o.fillKind == FillKind::Solid || o.fillKind == FillKind::Pattern || o.fillKind == FillKind::WebDither) return;
    if (!obj.has("PSX") && !obj.has("PEX")) return;
    const QRectF b = o.bounds().normalized();
    if (b.width() <= 0 || b.height() <= 0) return;
    auto norm = [&](double x, double y) {
        return QPointF((x - b.left()) / b.width(), (y - b.top()) / b.height());
    };
    o.gradP0 = norm(obj.num("PSX"), obj.num("PSY"));
    o.gradP1 = norm(obj.num("PEX"), obj.num("PEY"));
    o.gradP2 = norm(obj.num("PFX"), obj.num("PFY"));
}

static FillKind fillKindFor(const QString &cat) {
    if (cat == QLatin1String("fc_Linear")) return FillKind::Linear;
    if (cat == QLatin1String("fc_Radial") || cat == QLatin1String("fc_Circular")) return FillKind::Radial;
    if (cat == QLatin1String("fc_Conical")) return FillKind::Cone;
    if (cat == QLatin1String("fc_Rectangular")) return FillKind::Rectangle;
    if (cat == QLatin1String("fc_Ellipse") || cat == QLatin1String("fc_Elliptical")) return FillKind::Ellipse;
    if (cat == QLatin1String("fc_Contour") || cat == QLatin1String("fc_ContourGrad")) return FillKind::Contour;
    if (cat == QLatin1String("fc_Satin")) return FillKind::Satin;
    if (cat == QLatin1String("fc_Starburst")) return FillKind::Starburst;
    if (cat == QLatin1String("fc_Bars")) return FillKind::Bars;
    if (cat == QLatin1String("fc_Ripples") || cat == QLatin1String("fc_Ripple")) return FillKind::Ripples;
    if (cat == QLatin1String("fc_Waves")) return FillKind::Waves;
    if (cat == QLatin1String("fc_Pattern")) return FillKind::Pattern;
    if (cat == QLatin1String("fc_WebDither")) return FillKind::WebDither;
    return FillKind::Solid;
}

// PAT: fill colour / category / gradient. Returns false when the fill is "none".
static void applyPaint(const Node &obj, VObject &o) {
    o.strokeOn = false;
    const Node *pat = obj.child("PAT");
    if (!pat) { o.fillOn = true; return; }
    if (const Node *bpl = pat->child("BPL")) {
        const QString bcat = bpl->str("CAT");
        if (bcat != QLatin1String("bc_None")) {
            o.strokeOn = true;
            if (pat->has("BCL")) o.stroke = argbColor(pat->integer("BCL"));
            const qint64 dia = bpl->integer("BDI", 1);
            o.strokeWidth = dia > 0 ? double(dia) : 1.0;
            const qint64 brp = obj.integer("BRP", 1);
            // BRP: 0 inside, 1 centre, 2 outside (Bonbon: 0 centred, 1 inside, 2 outside)
            if (brp == 0) o.strokeAlign = 1;
            else if (brp == 2) o.strokeAlign = 2;
            else o.strokeAlign = 0;
        }
    }
    if (pat->has("FCL")) o.fill = argbColor(pat->integer("FCL"));
    const Node *fpl = pat->child("FPL");
    if (!fpl) return;
    const QString cat = fpl->str("CAT");
    if (cat == QLatin1String("fc_None")) { o.fillOn = false; return; }
    o.fillKind = fillKindFor(cat);
    if (o.fillKind != FillKind::Solid) {
        const Node *fgl = fpl->child("FGL");
        const Node *fgv = fgl ? fgl->child("FGV") : nullptr;
        if (fgv) {
            for (const Node &g : fgv->kids) {
                if (g.name != "FGI") continue;
                GradStop st;
                st.pos = qBound(0.0, g.num("FGP"), 1.0);
                st.color = argbColor(g.integer("FGC", 0xff000000));
                o.gradient.append(st);
            }
        }
    }
    const qint64 edge = fpl->integer("FEF", 0);
    if (edge == 1) o.antialias = false;
    // FEF 2 = feather; amount in FSH? left as default
}

struct Contour {
    QPolygonF pts, hin, hout;
    bool closed = true;
    bool curved = false;
};

static void readContours(const Node &obj, QVector<Contour> &out) {
    const Node *pbl = obj.child("PBL");
    if (!pbl) return;
    for (const Node &pbp : pbl->kids) {
        if (pbp.name != "PBP") continue;
        Contour c;
        c.closed = pbp.boolean("ISC", true);
        for (const Node &pbt : pbp.kids) {
            if (pbt.name != "PBT") continue;
            const QPointF p(pbt.num("XLC"), pbt.num("YLC"));
            QPointF hin = p, hout = p;
            // Fireworks MX 2004 stores Bezier handles as predecessor / successor coordinates.
            // A missing axis stays on the anchor (horizontal or vertical tangent).
            if (pbt.has("XPC") || pbt.has("YPC") || pbt.has("XSC") || pbt.has("YSC") || pbt.boolean("CRV")) {
                hin = QPointF(pbt.has("XPC") ? pbt.num("XPC") : p.x(), pbt.has("YPC") ? pbt.num("YPC") : p.y());
                hout = QPointF(pbt.has("XSC") ? pbt.num("XSC") : p.x(), pbt.has("YSC") ? pbt.num("YSC") : p.y());
            }
            if (const Node *bzl = pbt.child("BZL")) {
                if (const Node *baz = bzl->child("BAZ")) {
                    // handles: pairs of (XLC, YLC) children, incoming then outgoing (when present)
                    QVector<QPointF> hs;
                    QPointF cur;
                    bool haveX = false;
                    for (const Node &h : baz->kids) {
                        if (h.name == "XLC") { cur.setX(h.f); haveX = true; }
                        else if (h.name == "YLC" && haveX) { cur.setY(h.typ == 'f' ? h.f : double(h.i)); hs.append(cur); haveX = false; }
                    }
                    if (hs.size() >= 1) hin = hs[0];
                    if (hs.size() >= 2) hout = hs[1];
                    if (hs.size() == 1) hout = hs[0];
                }
            }
            c.pts << p;
            c.hin << hin;
            c.hout << hout;
            if (hin != p || hout != p) c.curved = true;
        }
        if (!c.pts.isEmpty()) out.append(c);
    }
}

static bool isAxisRect(const QVector<Contour> &cs, QRectF *r) {
    if (cs.size() != 1 || !cs[0].closed || cs[0].curved) return false;
    QPolygonF p = cs[0].pts;
    if (p.size() == 5 && p.first() == p.last()) p.removeLast();
    if (p.size() != 4) return false;
    for (int i = 0; i < 4; ++i) {
        const QPointF a = p[i], b = p[(i + 1) % 4];
        if (!qFuzzyCompare(a.x() + 1, b.x() + 1) && !qFuzzyCompare(a.y() + 1, b.y() + 1)) return false;
    }
    *r = p.boundingRect();
    return r->width() > 0 && r->height() > 0;
}

static void importPath(const Node &obj, ObjResult &res, QStringList &notes) {
    QVector<Contour> cs;
    readContours(obj, cs);
    if (cs.isEmpty()) return;
    // PBT anchor points are already in document coordinates (the PRI/MTX primitive matrix is
    // not applied again).
    VObject o;
    applyPaint(obj, o);
    if (obj.has("OPA")) o.opacity = qBound(0, qRound(obj.num("OPA") / 10.0), 100);
    QRectF rr;
    const Node *pri = obj.child("PRI");
    const Node *rct = pri ? pri->child("RCT") : nullptr;
    const double roundness = rct ? rct->num("RDS") : 0;
    if (isAxisRect(cs, &rr) && qFuzzyIsNull(roundness)) {
        o.type = ObjType::Rect;
        o.rect = rr;
    } else if (isAxisRect(cs, &rr)) {
        o.type = ObjType::Rect;
        o.rect = rr;
        o.roundness = qBound(0.0, roundness, 100.0);
    } else {
        o.type = ObjType::Path;
        bool allClosed = true, anyCurved = false;
        for (int i = 0; i < cs.size(); ++i) {
            if (i > 0) o.contours.append(int(o.points.size()));
            o.points << cs[i].pts;
            o.hIn << cs[i].hin;
            o.hOut << cs[i].hout;
            allClosed = allClosed && cs[i].closed;
            anyCurved = anyCurved || cs[i].curved;
        }
        o.closed = allClosed;
        if (!anyCurved) { o.hIn.clear(); o.hOut.clear(); }
        else o.dropTrivialHandles();
    }
    applyBlendOpacity(obj, o);
    applyGradientHandles(obj, o);
    applyEffects(obj, o, notes);
    res.native = o;
    res.hasNative = true;
}

static void importText(const Node &obj, const Tiles &tiles, ObjResult &res, QStringList &notes) {
    VObject o;
    o.type = ObjType::Text;
    o.rect = QRectF(QPointF(obj.num("LFT"), obj.num("TOP")), QPointF(obj.num("RIT"), obj.num("BOT"))).normalized();
    // Bonbon auto-width text box: fitTextBox() sizes it to the laid-out text (see recomputeBounds).
    o.textFixedWidth = false;
    applyPaint(obj, o);
    o.strokeOn = false;
    applyBlendOpacity(obj, o);
    struct Style {
        QString font;
        double size = 24;
        bool bold = false, italic = false, underline = false;
        double hscale = 1, kern = 0, baseline = 0;
        QColor color;
    };
    Style base;
    base.font = obj.str("FON", QStringLiteral("Arial"));
    base.size = obj.num("PTS", 24);
    base.bold = obj.boolean("BOL");
    base.italic = obj.boolean("ITL");
    base.underline = obj.boolean("UND");
    base.hscale = obj.num("HSC", 1);
    base.kern = obj.num("KRN", 0);
    base.baseline = obj.num("BLS", 0);
    base.color = o.fill;
    o.fontFamily = base.font;
    o.fontSize = base.size;
    o.bold = base.bold;
    o.italic = base.italic;
    o.underline = base.underline;
    o.hScale = base.hscale * 100.0;
    o.kerning = base.kern;
    o.baselineShift = base.baseline;
    o.leading = obj.num("LED", 1) * 100.0;
    const int jst = int(obj.integer("JST", 0));
    o.textAlign = qBound(0, jst, 3);
    o.paraIndent = obj.num("PIN", 0);
    o.paraSpaceBefore = obj.num("PSB", 0);
    o.paraSpaceAfter = obj.num("PSA", 0);

    QString text;
    struct Span { int start; int len; Style st; };
    QVector<Span> spans;
    Style cur = base;
    auto same = [](const Style &a, const Style &b) {
        return a.font == b.font && qFuzzyCompare(a.size + 1, b.size + 1) && a.bold == b.bold && a.italic == b.italic
            && a.underline == b.underline && qFuzzyCompare(a.hscale + 1, b.hscale + 1) && qFuzzyCompare(a.kern + 1, b.kern + 1)
            && qFuzzyCompare(a.baseline + 1, b.baseline + 1) && a.color == b.color;
    };
    if (const Node *tfs = obj.child("TFS")) {
        for (const Node &t : tfs->kids) {
            if (t.name == "TRN") {
                QString s = t.s;
                s.replace(QLatin1Char('\r'), QLatin1Char('\n'));
                const int start = int(text.size());
                text += s;
                if (!spans.isEmpty() && same(spans.last().st, cur) && spans.last().start + spans.last().len == start)
                    spans.last().len += int(s.size());
                else
                    spans.append({start, int(s.size()), cur});
            } else if (t.name == "FON") cur.font = t.s;
            else if (t.name == "PTS") cur.size = t.typ == 'f' ? t.f : double(t.i);
            else if (t.name == "BOL") cur.bold = t.b;
            else if (t.name == "ITL") cur.italic = t.b;
            else if (t.name == "UND") cur.underline = t.b;
            else if (t.name == "HSC") cur.hscale = t.typ == 'f' ? t.f : double(t.i);
            else if (t.name == "RKN") cur.kern = t.typ == 'f' ? t.f : double(t.i);
            else if (t.name == "BLS") cur.baseline = t.typ == 'f' ? t.f : double(t.i);
            else if (t.name == "FCL") cur.color = argbColor(t.i);
        }
    }
    o.text = text;
    for (const Span &sp : spans) {
        if (sp.len <= 0 || same(sp.st, base)) continue;
        TextRun r;
        r.start = sp.start;
        r.length = sp.len;
        if (sp.st.font != base.font) r.fontFamily = sp.st.font;
        if (!qFuzzyCompare(sp.st.size + 1, base.size + 1)) r.fontSize = sp.st.size;
        if (sp.st.bold != base.bold) r.bold = sp.st.bold ? 1 : 0;
        if (sp.st.italic != base.italic) r.italic = sp.st.italic ? 1 : 0;
        if (sp.st.underline != base.underline) r.underline = sp.st.underline ? 1 : 0;
        if (!qFuzzyCompare(sp.st.hscale + 1, base.hscale + 1)) { r.hasHScale = true; r.hScale = sp.st.hscale * 100.0; }
        if (!qFuzzyCompare(sp.st.kern + 1, base.kern + 1)) { r.hasKerning = true; r.kerning = sp.st.kern; }
        if (!qFuzzyCompare(sp.st.baseline + 1, base.baseline + 1)) { r.hasBaselineShift = true; r.baselineShift = sp.st.baseline; }
        if (sp.st.color != base.color) r.color = sp.st.color;
        if (!r.isDefault()) o.textRuns.append(r);
    }
    applyEffects(obj, o, notes);
    res.native = o;
    res.hasNative = true;

    if (const Node *img = obj.child("IMG")) {
        bool ok = false;
        QImage px = assembleImage(*img, tiles, &ok);
        if (ok) {
            res.pixels = px;
            res.pixelPos = QPoint(qRound(img->num("XLC")), qRound(img->num("YLC")));
            res.hasPixels = true;
        }
    }
}

static void importBitmap(const Node &img, const Tiles &tiles, ObjResult &res, QStringList &notes) {
    bool ok = false;
    QImage px = assembleImage(img, tiles, &ok);
    if (!ok) return;
    const double x = img.num("XLC"), y = img.num("YLC");
    VObject o;
    o.type = ObjType::Bitmap;
    o.image = px.convertToFormat(QImage::Format_ARGB32_Premultiplied);
    o.rect = QRectF(x, y, px.width(), px.height());
    o.fillOn = o.strokeOn = false;
    applyBlendOpacity(img, o);
    // Bitmap IMG nodes store the pre-effect pixels; Live Effects (e.g. Glow) live in EFL.
    applyEffects(img, o, notes);
    o.ensureInterpolationStamped();
    res.native = o;
    res.hasNative = true;
    res.pixels = px;
    res.pixelPos = QPoint(qRound(x), qRound(y));
    res.hasPixels = true;
}

// ------------------------------------------------------------------ accuracy
double imageAccuracy(const QImage &a0, const QImage &b0) {
    if (a0.size() != b0.size()) return 0;
    const QImage a = a0.convertToFormat(QImage::Format_ARGB32);
    const QImage b = b0.convertToFormat(QImage::Format_ARGB32);
    double sum = 0;
    qint64 n = 0;
    for (int y = 0; y < a.height(); ++y) {
        const QRgb *pa = reinterpret_cast<const QRgb *>(a.constScanLine(y));
        const QRgb *pb = reinterpret_cast<const QRgb *>(b.constScanLine(y));
        for (int x = 0; x < a.width(); ++x) {
            if (qAlpha(pa[x]) == 0 && qAlpha(pb[x]) == 0) continue;
            ++n;
            sum += std::abs(qAlpha(pa[x]) - qAlpha(pb[x])) + std::abs(qRed(pa[x]) - qRed(pb[x]))
                 + std::abs(qGreen(pa[x]) - qGreen(pb[x])) + std::abs(qBlue(pa[x]) - qBlue(pb[x]));
        }
    }
    if (n == 0) return 100.0;
    return qBound(0.0, 100.0 * (1.0 - sum / (double(n) * 4.0 * 255.0)), 100.0);
}

static QRect alphaBounds(const QImage &img0) {
    const QImage img = img0.convertToFormat(QImage::Format_ARGB32);
    int l = img.width(), t = img.height(), r = -1, b = -1;
    for (int y = 0; y < img.height(); ++y) {
        const QRgb *p = reinterpret_cast<const QRgb *>(img.constScanLine(y));
        for (int x = 0; x < img.width(); ++x) {
            if (qAlpha(p[x]) == 0) continue;
            l = qMin(l, x); r = qMax(r, x); t = qMin(t, y); b = qMax(b, y);
        }
    }
    if (r < 0) return QRect();
    return QRect(l, t, r - l + 1, b - t + 1);
}

// Re-derive an imported object's geometry with Bonbon's own conventions.
static void recomputeBounds(VObject &o) {
    switch (o.type) {
    case ObjType::Text: {
        if (o.textOnPath) break;
        const QRectF before = o.rect.normalized();
        o.fitTextBox();
        // keep the Fireworks anchor: left edge, centre or right edge depending on alignment
        if (o.textOrientation == 0 && o.textAlign == 1) o.rect.moveLeft(before.center().x() - o.rect.width() / 2.0);
        else if (o.textOrientation == 0 && o.textAlign == 2) o.rect.moveLeft(before.right() - o.rect.width());
        else o.rect.moveLeft(before.left());
        o.rect.moveTop(before.top());
        break;
    }
    case ObjType::Path:
        if (!o.points.isEmpty()) o.rect = o.bounds();
        break;
    case ObjType::Bitmap:
        if (!o.image.isNull() && o.xform.isIdentity())
            o.rect = QRectF(o.rect.normalized().topLeft(), QSizeF(o.image.size()));
        break;
    case ObjType::Group:
        for (VObject &c : o.children) recomputeBounds(c);
        for (VObject &m : o.maskObj) recomputeBounds(m);
        break;
    default:
        o.rect = o.rect.normalized();
        break;
    }
}


static void importUrl(const Node &obj, ObjResult &res) {
    VObject o;
    const QColor c = obj.has("FCL") ? argbColor(obj.integer("FCL")) : QColor(0, 255, 0);
    const bool hotspot = c.blue() > 180 && c.green() > 180;
    o.type = hotspot ? ObjType::Hotspot : ObjType::Slice;
    o.rect = QRectF(QPointF(obj.num("LFT"), obj.num("TOP")), QPointF(obj.num("RIT"), obj.num("BOT"))).normalized();
    o.webShape = obj.integer("URS", 0) == 1 ? WebShape::Circle : WebShape::Rect;
    o.fillOn = false;
    o.strokeOn = false;
    o.name = hotspot ? QStringLiteral("Hotspot") : QStringLiteral("Slice");
    res.native = o;
    res.hasNative = true;
}

static void importAny(const Node &o, const Tiles &tiles, ObjResult &res, QStringList &notes);

static void importGroup(const Node &obj, const Tiles &tiles, ObjResult &res, QStringList &notes) {
    VObject g;
    g.type = ObjType::Group;
    const qint64 grt = obj.integer("GRT", 0);
    QVector<ObjResult> kids;
    for (const Node &elm : obj.kids) {
        if (elm.name != "ELM") continue;
        for (const Node &ch : elm.kids) {
            ObjResult r;
            importAny(ch, tiles, r, notes);
            if (r.hasNative || r.hasPixels) kids.append(r);
        }
    }
    // stored top-to-bottom
    if (grt != 0 && !kids.isEmpty()) {
        if (kids.first().hasNative) g.maskObj.append(kids.first().native);
        g.maskMode = 0;
        g.maskEnabled = obj.boolean("MNA", true);
        for (int i = int(kids.size()) - 1; i >= 1; --i)
            if (kids[i].hasNative) g.children.append(kids[i].native);
    } else {
        for (int i = int(kids.size()) - 1; i >= 0; --i)
            if (kids[i].hasNative) g.children.append(kids[i].native);
    }
    applyBlendOpacity(obj, g);
    applyEffects(obj, g, notes);
    if (!g.children.isEmpty() || !g.maskObj.isEmpty()) {
        QRectF b;
        for (const VObject &c : g.children) b |= c.bounds();
        g.rect = b;
    }
    res.native = g;
    res.hasNative = true;
}

static void importAny(const Node &o, const Tiles &tiles, ObjResult &res, QStringList &notes) {
    res.fwType = o.name;
    res.visible = o.boolean("VIS", true);   // hidden objects carry VIS b 0
    if (o.name == "IMG") importBitmap(o, tiles, res, notes);
    else if (o.name == "TXT") importText(o, tiles, res, notes);
    else if (o.name == "PTH") importPath(o, res, notes);
    else if (o.name == "GRP") importGroup(o, tiles, res, notes);
    else if (o.name == "URL") importUrl(o, res);
    else {
        if (const Node *img = o.child("IMG")) {
            importBitmap(*img, tiles, res, notes);
            if (res.hasNative) res.native.name = QString::fromLatin1(o.name);
        }
        notes << QStringLiteral("Object type %1 imported as its cached pixels").arg(QString::fromLatin1(o.name));
        if (res.hasNative && o.has("EFL") && res.native.effects.isEmpty()) applyEffects(o, res.native, notes);
    }
    if (res.hasNative) res.native.visible = res.visible;
}

static QString kindOf(const ObjResult &r) {
    if (r.fwType == "TXT") return QStringLiteral("Text");
    if (r.fwType == "IMG") return QStringLiteral("Bitmap");
    if (r.fwType == "GRP") return QStringLiteral("Group");
    if (r.fwType == "URL") return r.hasNative && r.native.type == ObjType::Hotspot ? QStringLiteral("Hotspot") : QStringLiteral("Slice");
    if (r.hasNative) {
        switch (r.native.type) {
        case ObjType::Rect: return QStringLiteral("Rectangle");
        case ObjType::Ellipse: return QStringLiteral("Ellipse");
        case ObjType::Line: return QStringLiteral("Line");
        case ObjType::AutoShape: return QStringLiteral("Auto Shape");
        case ObjType::Bitmap: return QStringLiteral("Bitmap");
        case ObjType::Text: return QStringLiteral("Text");
        case ObjType::Group: return QStringLiteral("Group");
        default: break;
        }
    }
    if (r.fwType == "PTH") return QStringLiteral("Path");
    return r.fwType.isEmpty() ? QStringLiteral("Object") : QString::fromLatin1(r.fwType);
}

static void describeObject(const ObjResult &r, FwObjectPreview &op) {
    op.kind = kindOf(r);
    QString name = r.hasNative ? r.native.name.trimmed() : QString();
    if (op.kind == QLatin1String("Slice") || op.kind == QLatin1String("Hotspot")) name.clear();
    if (!name.isEmpty()) {
        op.label = name;
    } else if (op.kind == QLatin1String("Text") && r.hasNative) {
        QString t = r.native.text.simplified();
        if (t.size() > 24) t = t.left(23) + QChar(0x2026);
        op.label = t.isEmpty() ? QStringLiteral("Text") : QStringLiteral("Text: \"%1\"").arg(t);
    } else {
        op.label = op.kind;
    }
}

static void scoreAccuracy(FwImportPreview &pv);

static bool hasEnabledEffects(const VObject &o) {
    for (const LiveEffect &e : o.effects) if (e.enabled) return true;
    if (o.type == ObjType::Group) {
        for (const VObject &c : o.children) if (hasEnabledEffects(c)) return true;
        for (const VObject &m : o.maskObj) if (hasEnabledEffects(m)) return true;
    }
    return false;
}

// A bitmap IMG node's mkBT tiles are the bitmap's own pixels, before its Live Effects (EFL);
// text objects cache their rendered (post-effect) pixels in their IMG child.
static bool preEffectCache(const ObjResult &r) {
    return r.hasPixels && r.fwType == "IMG" && r.hasNative && hasEnabledEffects(r.native);
}

// ------------------------------------------------------------------ preview
FwImportPreview previewFireworksPng(const QByteArray &png, const QString &fileName) {
    FwImportPreview pv;
    pv.fileName = fileName;
    QVector<Chunk> ch;
    if (!readChunks(png, ch)) { pv.error = QStringLiteral("not a PNG file"); return pv; }
    QByteArray ts;
    for (const Chunk &c : ch) if (c.type == "mkTS") ts += c.data;
    if (ts.isEmpty()) { pv.error = QStringLiteral("no Fireworks object tree (mkTS)"); return pv; }
    bool zok = false;
    const QByteArray tree = inflateAll(ts, &zok);
    if (!zok) { pv.error = QStringLiteral("Fireworks object tree could not be decompressed"); return pv; }
    Node root;
    TreeParser parser(tree);
    if (!parser.parse(root)) { pv.error = parser.error(); return pv; }
    Tiles tiles;
    readTiles(ch, tiles);

    const quint32 ihdrW = ch.first().data.size() >= 8 ? qFromBigEndian<quint32>(ch.first().data.constData()) : 0;
    const quint32 ihdrH = ch.first().data.size() >= 8 ? qFromBigEndian<quint32>(ch.first().data.constData() + 4) : 0;
    pv.width = int(root.num("WID", ihdrW) > 0 ? qRound(root.num("WID", ihdrW)) : ihdrW);
    pv.height = int(root.num("HIT", ihdrH) > 0 ? qRound(root.num("HIT", ihdrH)) : ihdrH);
    if (pv.width <= 0 || pv.height <= 0 || qint64(pv.width) * pv.height > 256LL * 1024 * 1024) {
        pv.error = QStringLiteral("invalid Fireworks canvas size");
        return pv;
    }
    if (const Node *bg = root.child("BGC")) {
        // written as RRGGBB (opaque) or AARRGGBB
        if (bg->i <= 0xffffff) pv.canvasColor = QColor(int((bg->i >> 16) & 255), int((bg->i >> 8) & 255), int(bg->i & 255));
        else pv.canvasColor = argbColor(bg->i);
    }
    const double res = root.num("RES", 0);
    if (res > 0) pv.dpi = res * 2.54;
    pv.flattened = QImage::fromData(png, "PNG").convertToFormat(QImage::Format_ARGB32_Premultiplied);

    const Node *lyl = root.child("LYL");
    if (!lyl) { pv.error = QStringLiteral("Fireworks object tree has no layers"); return pv; }
    const QRect canvas(0, 0, pv.width, pv.height);

    for (const Node &lay : lyl->kids) {
        if (lay.name != "LAY") continue;
        FwLayerPreview L;
        L.name = lay.str("LNM", QStringLiteral("Layer"));
        L.web = lay.boolean("URL") || lay.boolean("MSL");
        if (const Node *vif = lay.child("VIF")) L.visible = vif->boolean("VIS", true);
        QVector<QVector<ObjResult>> frameObjs;
        for (const Node &cll : lay.kids) {
            if (cll.name != "CLL") continue;
            for (const Node &cel : cll.kids) {
                if (cel.name != "CEL") continue;
                if (cel.boolean("LCK")) L.locked = true;
                QVector<ObjResult> objs;
                for (const Node &elm : cel.kids) {
                    if (elm.name != "ELM") continue;
                    for (const Node &o : elm.kids) {
                        ObjResult r;
                        importAny(o, tiles, r, L.notes);
                        objs.append(r);
                    }
                }
                frameObjs.append(objs);
            }
        }
        if (frameObjs.isEmpty()) frameObjs.append(QVector<ObjResult>());
        pv.frameCount = qMax(pv.frameCount, int(frameObjs.size()));
        QVector<ObjResult> objs = frameObjs.first();   // stored order (top first)
        for (int fi = 1; fi < frameObjs.size(); ++fi) {
            QVector<VObject> later;
            const QVector<ObjResult> &fo = frameObjs[fi];
            for (int i = int(fo.size()) - 1; i >= 0; --i)
                if (fo[i].hasNative) later.append(fo[i].native);
            for (VObject &o : later) recomputeBounds(o);
            L.laterFrames.append(later);
        }
        L.objectCount = int(objs.size());
        // stored top-to-bottom: reverse so Bonbon's bottom-first order matches
        for (int i = int(objs.size()) - 1; i >= 0; --i) {
            if (objs[i].hasNative) L.objects.append(objs[i].native);
        }
        QImage orig(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
        orig.fill(Qt::transparent);
        for (int i = int(objs.size()) - 1; i >= 0; --i) {
            const ObjResult &r = objs[i];
            if (!r.visible) continue;   // hidden objects are not part of Fireworks' rendered layer
            if (r.hasPixels && !preEffectCache(r)) {
                blitStraight(orig, r.pixels, r.pixelPos.x(), r.pixelPos.y());
            } else if (r.hasNative) {
                QPainter p(&orig);
                render::drawObject(p, r.native, canvas);
            } else if (r.hasPixels) {
                blitStraight(orig, r.pixels, r.pixelPos.x(), r.pixelPos.y());
            }
        }
        L.original = orig;
        for (VObject &o : L.objects) recomputeBounds(o);
        // per-object previews, bottom first (same order as L.objects)
        for (int i = int(objs.size()) - 1; i >= 0; --i) {
            const ObjResult &r = objs[i];
            FwObjectPreview op;
            op.hasCachedPixels = r.hasPixels;
            op.hasNative = r.hasNative;
            op.visible = r.visible;
            op.cachedPixelsPreEffect = preEffectCache(r);
            if (r.hasNative) {
                op.native = r.native;
                recomputeBounds(op.native);
            }
            if (r.hasPixels) {
                op.cachedPixels = r.pixels;
                op.cachedPos = r.pixelPos;
            }
            describeObject(r, op);
            L.objectPreviews.append(op);
        }
        L.native = render::renderObjects(L.objects, canvas);
        const bool origEmpty = alphaBounds(L.original).isEmpty();
        const bool natEmpty = alphaBounds(L.native).isEmpty();
        L.empty = L.objectCount == 0 || (origEmpty && natEmpty);
        pv.layers.append(L);
    }
    if (pv.layers.isEmpty()) { pv.error = QStringLiteral("Fireworks object tree has no layers"); return pv; }
    scoreAccuracy(pv);
    pv.ok = true;
    return pv;
}

// ------------------------------------------------------------------ accuracy scoring
static QImage blankCanvas(const FwImportPreview &pv) {
    QImage img(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
    img.fill(Qt::transparent);
    return img;
}

static QImage renderOne(const VObject &o, const FwImportPreview &pv) {
    QImage img = blankCanvas(pv);
    QPainter p(&img);
    render::drawObject(p, o, QRect(0, 0, pv.width, pv.height));
    p.end();
    return img;
}

// Composite Frame 1 bottom-to-top over the canvas colour. nativeLayer >= 0: that layer is drawn
// from its native Bonbon objects; every other layer uses Fireworks' cached mkBT pixels where the
// object has them and Bonbon's native render where it does not.
static QImage compositeDocument(const FwImportPreview &pv, int nativeLayer) {
    QImage doc(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
    QColor bg = pv.canvasColor;
    bg.setAlpha(255);
    doc.fill(bg);
    for (int li = 0; li < pv.layers.size(); ++li) {
        const FwLayerPreview &L = pv.layers[li];
        if (L.web) continue;
        if (!L.visible && li != nativeLayer) continue;
        for (const FwObjectPreview &op : L.objectPreviews) {
            if (!op.visible) continue;
            if (li != nativeLayer && op.hasCachedPixels && !op.cachedPixelsPreEffect) {
                blitStraight(doc, op.cachedPixels, op.cachedPos.x(), op.cachedPos.y());
            } else if (op.hasNative) {
                QPainter p(&doc);
                render::drawObject(p, op.native, QRect(0, 0, pv.width, pv.height));
            } else if (op.hasCachedPixels) {
                blitStraight(doc, op.cachedPixels, op.cachedPos.x(), op.cachedPos.y());
            }
        }
    }
    return doc;
}

// Accuracy of a vs b restricted to a canvas region (empty region = nothing to compare = 100).
static double accuracyInRect(const QImage &a, const QImage &b, QRect r, const QRect &canvas) {
    r = r.intersected(canvas);
    if (r.isEmpty() || a.isNull() || b.isNull()) return 100.0;
    if (a.size() != b.size()) return 0.0;
    return imageAccuracy(a.copy(r), b.copy(r));
}

static QRect expanded(const QRect &b, const QRect &canvas, int px = 4) {
    if (b.isEmpty()) return b;
    return b.adjusted(-px, -px, px, px).intersected(canvas);
}

static void scoreAccuracy(FwImportPreview &pv) {
    const QRect canvas(0, 0, pv.width, pv.height);
    const bool haveFlat = !pv.flattened.isNull() && pv.flattened.size() == QSize(pv.width, pv.height);
    QImage fwComposite;   // Fireworks-like composite (cached pixels where available), built once on demand

    for (int li = 0; li < pv.layers.size(); ++li) {
        FwLayerPreview &L = pv.layers[li];
        bool layerUncached = false;
        bool layerPreEffect = false;
        for (FwObjectPreview &op : L.objectPreviews) {
            VObject shown = op.native;
            shown.visible = true;   // score a hidden object against its own pixels
            const QImage objRender = op.hasNative ? renderOne(shown, pv) : blankCanvas(pv);
            QRect objBounds = alphaBounds(objRender);
            if (!op.visible) {
                // hidden in Fireworks: compare only against its own cached pixels (it is not in IDAT)
                op.comparedAgainstFlattened = false;
                if (op.hasCachedPixels) {
                    QImage c = blankCanvas(pv);
                    blitStraight(c, op.cachedPixels, op.cachedPos.x(), op.cachedPos.y());
                    op.rendered = true;
                    op.accuracyPercent = imageAccuracy(c, objRender);
                } else {
                    op.rendered = false;
                    op.accuracyPercent = 100.0;
                }
            } else if (op.hasCachedPixels && !op.cachedPixelsPreEffect) {
                QImage c = blankCanvas(pv);
                blitStraight(c, op.cachedPixels, op.cachedPos.x(), op.cachedPos.y());
                op.rendered = true;
                op.comparedAgainstFlattened = false;
                op.accuracyPercent = imageAccuracy(c, objRender);
            } else if (!op.hasNative || objBounds.isEmpty() || L.web || op.native.isWeb()) {
                // nothing Fireworks rendered for this object (slices / hotspots / empty objects)
                op.rendered = false;
                op.comparedAgainstFlattened = false;
                op.accuracyPercent = 100.0;
            } else {
                op.rendered = true;
                if (op.cachedPixelsPreEffect) layerPreEffect = true;
                else layerUncached = true;
                op.comparedAgainstFlattened = haveFlat;
                if (haveFlat) {
                    if (fwComposite.isNull()) fwComposite = compositeDocument(pv, -1);
                    op.accuracyPercent = accuracyInRect(fwComposite, pv.flattened, expanded(objBounds, canvas), canvas);
                } else {
                    op.accuracyPercent = 100.0;
                }
            }
        }
        if ((layerUncached || layerPreEffect) && haveFlat) {
            const QRect lb = alphaBounds(L.native) | alphaBounds(L.original);
            L.comparedAgainstFlattened = true;
            if (lb.isEmpty()) {
                L.accuracyPercent = 100.0;
            } else {
                const QImage nativeDoc = compositeDocument(pv, li);
                L.accuracyPercent = accuracyInRect(nativeDoc, pv.flattened, expanded(lb, canvas), canvas);
            }
        } else {
            L.comparedAgainstFlattened = false;
            // always a real pixel comparison: identical (including both blank) = 100%
            L.accuracyPercent = imageAccuracy(L.original, L.native);
        }
    }
}

static void assignIds(Document *d, VObject &o) {
    o.id = d->newId();
    for (VObject &c : o.children) assignIds(d, c);
    for (VObject &m : o.maskObj) assignIds(d, m);
}

// A bitmap of one object's Fireworks pixels (cached mkBT tiles, else Bonbon's render of it).
static bool objectBitmap(const FwObjectPreview &op, const FwImportPreview &pv, VObject &out) {
    QImage canvas(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
    canvas.fill(Qt::transparent);
    if (op.hasCachedPixels && op.cachedPixelsPreEffect && op.hasNative) {
        // Bitmap tiles are pre-effect: bake the object's Live Effects (Glow, shadows, ...) into the
        // flattened pixels. Opacity and blend mode stay on the bitmap object.
        QRect area;
        const QImage fx = render::renderObject(op.native, &area, QRect());
        if (!fx.isNull()) {
            QPainter p(&canvas);
            p.drawImage(area.topLeft() - canvas.rect().topLeft(), fx);
            p.end();
        }
    } else if (op.hasCachedPixels) blitStraight(canvas, op.cachedPixels, op.cachedPos.x(), op.cachedPos.y());
    else if (op.hasNative) {
        VObject shown = op.native;
        shown.visible = true;   // a hidden object still keeps its pixels (imported hidden)
        QPainter p(&canvas);
        render::drawObject(p, shown, QRect(0, 0, pv.width, pv.height));
        p.end();
    }
    const QRect b = alphaBounds(canvas);
    if (b.isEmpty()) return false;
    out = VObject();
    out.type = ObjType::Bitmap;
    out.name = op.label;
    out.image = canvas.copy(b).convertToFormat(QImage::Format_ARGB32_Premultiplied);
    out.rect = QRectF(b);
    out.fillOn = out.strokeOn = false;
    out.visible = op.visible;
    if (op.hasNative && (op.hasCachedPixels)) {
        // cached pixels do not include the object's opacity / blend mode
        out.opacity = op.native.opacity;
        out.blend = op.native.blend;
    }
    out.ensureInterpolationStamped();
    return true;
}

static Document *buildDocumentImpl(const FwImportPreview &preview, const QVector<QVector<bool>> &choices) {
    if (!preview.ok) return nullptr;
    auto *d = new Document;
    d->s.width = preview.width;
    d->s.height = preview.height;
    d->s.canvasColor = preview.canvasColor;
    d->s.dpi = preview.dpi > 0 ? preview.dpi : 72;

    // Output layers (bottom first). Each Fireworks layer becomes exactly one Bonbon layer.
    // Native and flattened objects stay together inside their original layer, in z-order.
    bool hasWeb = false;
    for (int i = 0; i < preview.layers.size(); ++i) {
        const FwLayerPreview &L = preview.layers[i];
        if (L.web) hasWeb = true;
        LayerInfo li;
        li.id = d->newId();
        li.name = L.name;
        li.visible = L.visible;
        li.locked = L.locked;
        li.web = L.web;
        li.shared = L.web;
        d->s.layers.append(li);
    }
    if (!hasWeb) {
        LayerInfo li;
        li.id = d->newId();
        li.name = QStringLiteral("Web Layer");
        li.web = li.shared = true;
        d->s.layers.append(li);
    }

    Frame f;
    f.name = QStringLiteral("Frame 1");
    f.layers.resize(d->s.layers.size());
    for (int i = 0; i < preview.layers.size(); ++i) {
        const FwLayerPreview &L = preview.layers[i];
        auto wantNative = [&](int k) {
            if (i >= choices.size() || k >= choices[i].size()) return true;
            return choices[i][k];
        };
        const int nObj = int(L.objectPreviews.size());
        int nativeIdx = 0;
        QVector<VObject> &objs = f.layers[i];
        for (int k = 0; k < nObj; ++k) {
            const FwObjectPreview &op = L.objectPreviews[k];
            const VObject *nat = nullptr;
            if (op.hasNative && nativeIdx < L.objects.size()) nat = &L.objects[nativeIdx];
            if (op.hasNative) ++nativeIdx;
            if (L.web || wantNative(k)) {
                if (nat) objs.append(*nat);
            } else {
                VObject bm;
                if (objectBitmap(op, preview, bm)) objs.append(bm);
            }
        }
        for (VObject &o : objs) assignIds(d, o);
    }
    d->s.frames.append(f);

    const int frames = qMax(1, preview.frameCount);
    for (int fi = 1; fi < frames; ++fi) {
        Frame nf;
        nf.name = QStringLiteral("Frame %1").arg(fi + 1);
        nf.layers.resize(d->s.layers.size());
        for (int i = 0; i < d->s.layers.size(); ++i) {
            if (i >= preview.layers.size() || preview.layers[i].web) {
                nf.layers[i] = f.layers[i];
                continue;
            }
            const FwLayerPreview &L = preview.layers[i];
            if (fi - 1 < L.laterFrames.size()) {
                QVector<VObject> objs = L.laterFrames[fi - 1];
                for (VObject &o : objs) assignIds(d, o);
                nf.layers[i] = objs;
            }
        }
        d->s.frames.append(nf);
    }
    d->curLayer = 0;
    for (int i = 0; i < d->s.layers.size(); ++i) if (!d->s.layers[i].web) { d->curLayer = i; break; }
    d->resetHistory(QStringLiteral("Open"));
    return d;
}

Document *buildDocument(const FwImportPreview &preview, const QVector<bool> &importAsObject) {
    QVector<QVector<bool>> choices(preview.layers.size());
    for (int i = 0; i < preview.layers.size(); ++i) {
        const bool asObject = i >= importAsObject.size() || importAsObject[i];
        choices[i] = QVector<bool>(preview.layers[i].objectPreviews.size(), asObject);
        if (!asObject && choices[i].isEmpty()) choices[i].append(false);
    }
    return buildDocumentImpl(preview, choices);
}

Document *buildDocument(const FwImportPreview &preview, const QVector<QVector<bool>> &importObjectAsNative) {
    return buildDocumentImpl(preview, importObjectAsNative);
}

} // namespace fwpng
