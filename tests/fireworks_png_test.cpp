// Macromedia Fireworks PNG import: private mkTS / mkBT chunks -> layers, native objects or
// flattened pixels, per-layer accuracy, and the per-layer import dialog.
#include "io/FireworksPngIO.h"
#include "io/DocIO.h"
#include "core/Render.h"
#include "ui/FwImportDialog.h"
#include <QCheckBox>
#include <QTreeWidget>
#include <QDialogButtonBox>
#include <QPushButton>
#include <QtTest>
#include <QtEndian>
#include <zlib.h>

namespace {

QByteArray deflateAll(const QByteArray &in) {
    uLongf n = compressBound(uLong(in.size()));
    QByteArray out(int(n), Qt::Uninitialized);
    compress2(reinterpret_cast<Bytef *>(out.data()), &n, reinterpret_cast<const Bytef *>(in.constData()), uLong(in.size()), 6);
    out.truncate(int(n));
    return out;
}

void be32(QByteArray &b, quint32 v) {
    char t[4];
    qToBigEndian(v, t);
    b.append(t, 4);
}

QByteArray chunk(const char *type, const QByteArray &payload) {
    QByteArray c;
    be32(c, quint32(payload.size()));
    c.append(type, 4);
    c.append(payload);
    uLong crc = crc32(0, reinterpret_cast<const Bytef *>(c.constData() + 4), uInt(4 + payload.size()));
    be32(c, quint32(crc));
    return c;
}

// ---- mkTS tree writer
QByteArray vi(const char *n, qint64 v) { return QByteArray(n) + "i{" + QByteArray::number(v, 16) + "}"; }
QByteArray vf(const char *n, double v) { return QByteArray(n) + "f{" + QByteArray::number(v, 'g', 10) + "}"; }
QByteArray vb(const char *n, bool v) { return QByteArray(n) + "b{" + (v ? "1" : "0") + "}"; }
QByteArray vs(const char *n, const QString &s) {
    QByteArray r(n);
    r += "s{";
    char t[2];
    qToBigEndian(quint16(s.size()), t);
    r.append(t, 2);
    for (QChar c : s) { char u[2]; qToBigEndian(quint16(c.unicode()), u); r.append(u, 2); }
    r += "}";
    return r;
}
QByteArray vv(const char *n, const QByteArray &body) { return QByteArray(n) + "v{" + body + "}"; }

struct TileStore {
    QByteArray chunks;
    quint32 next = 0x1000;
    quint32 add(const QImage &img, int tx, int ty) {
        QByteArray raw(128 * 128 * 4, '\0');
        for (int y = 0; y < 128; ++y)
            for (int x = 0; x < 128; ++x) {
                const int sx = tx * 128 + x, sy = ty * 128 + y;
                QRgb p = (sx < img.width() && sy < img.height()) ? img.pixel(sx, sy) : 0;
                const int o = (y * 128 + x) * 4;
                raw[o] = char(qAlpha(p)); raw[o + 1] = char(qRed(p)); raw[o + 2] = char(qGreen(p)); raw[o + 3] = char(qBlue(p));
            }
        QByteArray h;
        h.append("\xfa\xce\xca\xfe", 4);
        const quint32 id = next++;
        be32(h, id);
        h.append(QByteArray(68, '\0'));
        chunks += chunk("mkBT", h + deflateAll(raw));
        return id;
    }
    // returns TIL body for an image
    QByteArray til(const QImage &img) {
        QByteArray b;
        const int cols = (img.width() + 127) / 128, rows = (img.height() + 127) / 128;
        for (int ty = 0; ty < rows; ++ty)
            for (int tx = 0; tx < cols; ++tx) b += vi("TID", add(img, tx, ty));
        return b;
    }
};

QByteArray imgNode(TileStore &ts, const QImage &img, double x, double y) {
    QByteArray b;
    b += vf("XOF", 0) + vf("YOF", 0) + vf("XLC", x) + vf("YLC", y);
    b += vi("WPX", img.width()) + vi("HPX", img.height()) + vi("TSZ", 128);
    b += vv("TIL", ts.til(img));
    b += vv("DTA", QByteArray());
    return vv("IMG", b);
}

QByteArray effect(const QList<QPair<QString, QString>> &kv) {
    QByteArray b;
    for (const auto &p : kv) b += vv("DCE", vs("DCK", p.first) + vs("DCV", p.second));
    return vv("EPS", b);
}

QImage solid(int w, int h, QColor c) {
    QImage im(w, h, QImage::Format_ARGB32);
    im.fill(c);
    return im;
}

const int kW = 200, kH = 120;

struct Fixture {
    QByteArray png;
    QImage bitmap;     // 40x30
    QImage textCache;  // cached text rendering
};

Fixture makeFixture(bool mismatchText, bool tightText = false) {
    Fixture fx;
    TileStore ts;
    fx.bitmap = QImage(40, 30, QImage::Format_ARGB32);
    for (int y = 0; y < 30; ++y)
        for (int x = 0; x < 40; ++x)
            fx.bitmap.setPixel(x, y, qRgba(x * 6, y * 8, 200 - x * 3, (x + y) % 5 == 0 ? 128 : 255));
    fx.textCache = QImage(60, 24, QImage::Format_ARGB32);
    fx.textCache.fill(Qt::transparent);
    for (int y = 4; y < 20; ++y)
        for (int x = 4; x < 56; ++x)
            // mismatch: the cached rendering is a solid magenta block (nothing like the native text)
            if (mismatchText) fx.textCache.setPixel(x, y, qRgba(255, 0, 255, 255));
            else fx.textCache.setPixel(x, y, qRgba(255, 255, 0, 255));

    // Layer "Back" (bottom): bitmap + rectangle path with opacity
    QByteArray back = imgNode(ts, fx.bitmap, 20, 15);
    {
        QByteArray pat = vi("BCL", 0xffff0000) + vi("FCL", 0xff000000)
            + vv("FPL", vs("CAT", "fc_Solid") + vs("INM", "Solid"));
        QByteArray pts;
        const QPointF P[] = {QPointF(-10, 300), QPointF(150, 300), QPointF(150, 380), QPointF(-10, 380)};
        for (const QPointF &p : P)
            pts += vv("PBT", vf("XLC", p.x()) + vf("YLC", p.y()) + vv("BZL", vi("BZC", 1) + vv("BAZ", QByteArray())));
        QByteArray pth = vv("PAT", pat) + vi("BRP", 1) + vi("OPA", 500);
        pth += vv("PBL", vv("PBP", vb("ISC", true) + vi("PPC", 4) + pts));
        // primitive matrix: must NOT be applied to the (document coordinate) points
        pth += vv("PRI", vv("MTX", vf("M00", 1) + vf("M01", 0) + vf("M10", 0) + vf("M11", 1) + vf("M20", -70) + vf("M21", 250))
                          + vv("RCT", vf("RDS", 0) + vf("LFT", 60) + vf("TOP", 50) + vf("RIT", 220) + vf("BOT", 130)));
        back += vv("PTH", pth);
    }

    // Layer "Text": text with cached image, Drop Shadow + Glow
    QByteArray txt;
    {
        QByteArray pat = vi("FCL", 0xffffff00) + vv("FPL", vs("CAT", "fc_Solid") + vs("INM", "fn_Normal"));
        // tight: a Fireworks box far smaller than the laid-out text in Bonbon
        if (tightText) txt += vf("LFT", 100) + vf("TOP", 20) + vf("RIT", 112) + vf("BOT", 30) + vv("PAT", pat);
        else txt += vf("LFT", 100) + vf("TOP", 20) + vf("RIT", 160) + vf("BOT", 44) + vv("PAT", pat);
        QByteArray efl;
        efl += effect({{"EffectIsVisible", "true"}, {"EffectMoaID", "{a7944db8-6ce2-11d1-8c76000502701850}"},
                       {"ShadowColor", "#000000a5"}, {"ShadowBlur", "4"}, {"ShadowDistance", "7"}, {"ShadowAngle", "315"},
                       {"mkbFile_WriteOnly_TemporaryEffectUiName", "Drop Shadow"}});
        efl += effect({{"EffectIsVisible", "true"}, {"EffectMoaID", "{7fe61102-6ce2-11d1-8c76000502701850}"},
                       {"BevelType", "4"}, {"BevelContrast", "80"}, {"MaskSoftness", "3"}, {"OuterBevelColor", "#ff0000"},
                       {"GlowWidth", "2"}, {"mkbFile_WriteOnly_TemporaryEffectUiName", "Glow"}});
        txt += vv("EFL", vv("CAT", QByteArray()) + efl);
        txt += vs("FON", "DejaVu Sans") + vf("PTS", 18) + vb("BOL", true) + vb("ITL", false) + vb("UND", false);
        txt += vf("HSC", 1) + vf("KRN", 0) + vf("LED", 1) + vi("JST", 0);
        txt += vv("TFS", vs("TRN", "Hi") + vs("TRN", "\r") + vs("TRN", "Yo"));
        txt += imgNode(ts, fx.textCache, 98, 18);
    }

    auto layer = [](const QString &name, const QByteArray &objs, bool web) {
        QByteArray b = vb("BKG", false) + vb("URL", web) + vs("LNM", name) + vb("MSL", web);
        b += vv("CLL", vv("CEL", vb("LCK", false) + vv("ELM", objs)));
        b += vv("VIF", vb("VIS", true));
        return vv("LAY", b);
    };
    QByteArray root;
    root += vi("FRC", 1) + vf("WID", kW) + vf("HIT", kH) + vf("RES", 28.346457) + vi("BGC", 0xff336699);
    root += vv("LYL", layer("Back", back, false) + layer("Text", vv("TXT", txt), false) + layer("Web Layer", QByteArray(), true));
    const QByteArray tree = vv("MKB", root);

    QByteArray png("\x89PNG\r\n\x1a\n", 8);
    QByteArray ihdr;
    be32(ihdr, kW); be32(ihdr, kH);
    ihdr.append("\x08\x06\x00\x00\x00", 5);
    png += chunk("IHDR", ihdr);
    png += chunk("tEXt", QByteArray("Software\0Macromedia Fireworks MX 2004", 37));
    QByteArray mkbf("\xfa\xde\xca\xfe", 4);
    mkbf.append(QByteArray(68, '\0'));
    png += chunk("mkBF", mkbf);
    png += chunk("mkTS", deflateAll(tree));
    png += chunk("mkBS", deflateAll(vv("MKB", vs("MSG", "This is a Fireworks PNG"))));
    png += ts.chunks;
    // flattened IDAT: plain colour
    QByteArray raw;
    for (int y = 0; y < kH; ++y) {
        raw.append('\0');
        for (int x = 0; x < kW; ++x) raw.append("\x33\x66\x99\xff", 4);
    }
    png += chunk("IDAT", deflateAll(raw));
    png += chunk("IEND", QByteArray());
    fx.png = png;
    return fx;
}

int exactPixels(const QImage &a0, const QImage &b0, QRect r) {
    const QImage a = a0.convertToFormat(QImage::Format_ARGB32), b = b0.convertToFormat(QImage::Format_ARGB32);
    int n = 0;
    for (int y = r.top(); y <= r.bottom(); ++y)
        for (int x = r.left(); x <= r.right(); ++x)
            if (a.pixel(x, y) == b.pixel(x, y)) ++n;
    return n;
}

} // namespace

class FireworksPngTest : public QObject {
    Q_OBJECT
private slots:
    void detect() {
        Fixture fx = makeFixture(false);
        QVERIFY(fwpng::isFireworksPng(fx.png));
        QVERIFY(codec::isFireworksPng(fx.png));
        QImage plain = solid(10, 10, Qt::red);
        QByteArray pp;
        QBuffer buf(&pp);
        buf.open(QIODevice::WriteOnly);
        plain.save(&buf, "PNG");
        QVERIFY(!fwpng::isFireworksPng(pp));
        QVERIFY(!fwpng::previewFireworksPng(pp).ok);
    }

    void parseLayers() {
        Fixture fx = makeFixture(false);
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(fx.png, "fixture.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        QCOMPARE(pv.width, kW);
        QCOMPARE(pv.height, kH);
        QCOMPARE(pv.canvasColor, QColor(0x33, 0x66, 0x99));
        QCOMPARE(pv.layers.size(), 3);
        // stored bottom-to-top
        QCOMPARE(pv.layers[0].name, QString("Back"));
        QCOMPARE(pv.layers[1].name, QString("Text"));
        QCOMPARE(pv.layers[2].name, QString("Web Layer"));
        QVERIFY(pv.layers[2].web);
        QVERIFY(pv.layers[2].empty);
        QCOMPARE(pv.layers[2].accuracyPercent, 100.0);

        // Back: stored bitmap then path (top). Bottom-first => path, bitmap.
        const fwpng::FwLayerPreview &back = pv.layers[0];
        QCOMPARE(back.objectCount, 2);
        QCOMPARE(back.objects.size(), 2);
        QCOMPARE(back.objects[0].type, ObjType::Rect);
        QCOMPARE(back.objects[1].type, ObjType::Bitmap);
        const VObject &rect = back.objects[0];
        QCOMPARE(rect.rect, QRectF(-10, 300 - 0, 160, 80));
        QCOMPARE(rect.opacity, 50);
        QCOMPARE(rect.fill, QColor(Qt::black));
        QVERIFY(!rect.strokeOn);
        const VObject &bm = back.objects[1];
        QCOMPARE(bm.rect, QRectF(20, 15, 40, 30));
        //
        QCOMPARE(bm.image, fx.bitmap.convertToFormat(QImage::Format_ARGB32_Premultiplied));
        QVERIFY(bm.interpolation >= 0);
        // bitmap pixels land exactly in the original layer image (inside the 40x30 bitmap only)
        {
            QImage c(kW, kH, QImage::Format_ARGB32_Premultiplied);
            c.fill(Qt::transparent);
            QPainter p(&c);
            p.drawImage(20, 15, fx.bitmap);
            p.end();
            QCOMPARE(back.original.copy(20, 15, 40, 30), c.copy(20, 15, 40, 30));
        }

        const fwpng::FwLayerPreview &tl = pv.layers[1];
        QCOMPARE(tl.objectCount, 1);
        QCOMPARE(tl.objects.size(), 1);
        const VObject &t = tl.objects[0];
        QCOMPARE(t.type, ObjType::Text);
        QCOMPARE(t.text, QString("Hi\nYo"));
        QCOMPARE(t.fontFamily, QString("DejaVu Sans"));
        QCOMPARE(t.fontSize, 18.0);
        QVERIFY(t.bold);
        QCOMPARE(t.fill, QColor(Qt::yellow));
        // bounds recomputed by Bonbon (fitTextBox): left anchor kept (left aligned), sized to the text
        QCOMPARE(t.rect.topLeft(), QPointF(100, 20));
        QVERIFY(!t.textFixedWidth);
        VObject fitted = t;
        fitted.fitTextBox();
        QCOMPARE(t.rect.size(), fitted.rect.size());
        QCOMPARE(t.effects.size(), 2);
        QCOMPARE(t.effects[0].type, EffectType::DropShadow);
        QCOMPARE(t.effects[0].opacity, qRound(0xa5 * 100.0 / 255.0));
        QCOMPARE(t.effects[0].distance, 7.0);
        QCOMPARE(t.effects[1].type, EffectType::OuterGlow);
        QCOMPARE(t.effects[1].opacity, 80);
        QCOMPARE(t.effects[1].color, QColor(Qt::red));
        // cached text pixels are the layer's original pixels
        QCOMPARE(qAlpha(tl.original.pixel(110, 25)), 255);
        QCOMPARE(tl.original.pixelColor(110, 25), QColor(Qt::yellow));
        QVERIFY(tl.accuracyPercent > 50.0);
    }

    void mismatchScoresLower() {
        fwpng::FwImportPreview good = fwpng::previewFireworksPng(makeFixture(false).png);
        fwpng::FwImportPreview bad = fwpng::previewFireworksPng(makeFixture(true).png);
        QVERIFY(good.ok && bad.ok);
        QVERIFY2(bad.layers[1].accuracyPercent < good.layers[1].accuracyPercent,
                 qPrintable(QString("%1 vs %2").arg(bad.layers[1].accuracyPercent).arg(good.layers[1].accuracyPercent)));
        QVERIFY(bad.layers[1].accuracyPercent < 100.0);
        // the untouched Back layer scores the same
        QCOMPARE(bad.layers[0].accuracyPercent, good.layers[0].accuracyPercent);
    }

    void buildObjectsAndFlattened() {
        Fixture fx = makeFixture(true);
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(fx.png);
        QVERIFY2(pv.ok, qPrintable(pv.error));
        {
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, {true, true, true}));
            QVERIFY(d);
            QCOMPARE(d->s.layers.size(), 3);
            QCOMPARE(d->s.layers[1].name, QString("Text"));
            QVERIFY(d->s.layers[2].web);
            QCOMPARE(d->s.frames[0].layers[0].size(), 2);
            QCOMPARE(d->s.frames[0].layers[0][1].type, ObjType::Bitmap);
            QCOMPARE(d->s.frames[0].layers[1].size(), 1);
            QCOMPARE(d->s.frames[0].layers[1][0].type, ObjType::Text);
            for (const auto &L : d->s.frames[0].layers) for (const auto &o : L) QVERIFY(o.id != 0);
        }
        {
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, {false, false, false}));
            QVERIFY(d);
            // "all flattened": every unticked object becomes its own flattened bitmap inside
            // its original Fireworks layer, in exact z-order; the empty Web Layer stays empty
            QCOMPARE(d->s.layers.size(), pv.layers.size());
            QCOMPARE(d->s.frames[0].layers.size(), pv.layers.size());
            for (int li = 0; li < pv.layers.size(); ++li)
                QCOMPARE(d->s.layers[li].name, pv.layers[li].name);
            QCOMPARE(d->s.layers[0].name, QString("Back"));
            QCOMPARE(d->s.layers[1].name, QString("Text"));
            QCOMPARE(d->s.layers[2].name, QString("Web Layer"));
            QVERIFY(d->s.layers[2].web);
            // the fixture rectangle lies outside the canvas, so only the bitmap remains in Back
            QCOMPARE(pv.layers[0].objectPreviews.size(), 2);
            for (int li = 0; li < 2; ++li) {
                QCOMPARE(d->s.frames[0].layers[li].size(), 1);
                QCOMPARE(d->s.frames[0].layers[li][0].type, ObjType::Bitmap);
            }
            QCOMPARE(d->s.frames[0].layers[0][0].name, pv.layers[0].objectPreviews[1].label);
            QCOMPARE(d->s.frames[0].layers[1][0].name, pv.layers[1].objectPreviews[0].label);
            QCOMPARE(d->s.frames[0].layers[2].size(), 0);
            auto place = [&](const VObject &o) {
                QImage canvas(kW, kH, QImage::Format_ARGB32_Premultiplied);
                canvas.fill(Qt::transparent);
                QPainter p(&canvas);
                p.drawImage(o.rect.topLeft(), o.image);
                p.end();
                return canvas;
            };
            // the flattened bitmap object keeps Fireworks' cached bitmap pixels exactly
            const VObject &bm = d->s.frames[0].layers[0][0];
            QCOMPARE(bm.image, fx.bitmap.convertToFormat(QImage::Format_ARGB32_Premultiplied));
            QCOMPARE(bm.rect.topLeft(), QPointF(20, 15));
            // mismatched cached text is magenta and kept as-is
            const VObject &ft = d->s.frames[0].layers[1][0];
            QCOMPARE(ft.image.pixelColor(int(110 - ft.rect.left()), int(25 - ft.rect.top())), QColor(255, 0, 255));
            // composited, the per-object bitmaps reproduce each original layer
            QImage backC(kW, kH, QImage::Format_ARGB32_Premultiplied);
            backC.fill(Qt::transparent);
            {
                QPainter p(&backC);
                p.drawImage(bm.rect.topLeft(), bm.image);
            }
            QCOMPARE(backC, pv.layers[0].original);
            QImage ftC = place(ft);
            QCOMPARE(ftC, pv.layers[1].original);
        }
        {
            // mixed: Back keeps its bottom rectangle native and flattens the bitmap on top
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, QVector<QVector<bool>>{{true, false}, {true}, {}}));
            QVERIFY(d);
            QCOMPARE(d->s.layers.size(), pv.layers.size());
            QCOMPARE(d->s.frames[0].layers.size(), pv.layers.size());
            QCOMPARE(d->s.layers[0].name, QString("Back"));
            QCOMPARE(d->s.layers[1].name, QString("Text"));
            QCOMPARE(d->s.frames[0].layers[0].size(), 2);
            QCOMPARE(d->s.frames[0].layers[0][0].type, ObjType::Rect);
            QCOMPARE(d->s.frames[0].layers[0][0].rect, pv.layers[0].objects[0].rect);
            QCOMPARE(d->s.frames[0].layers[0][1].type, ObjType::Bitmap);
            QCOMPARE(d->s.frames[0].layers[0][1].image, fx.bitmap.convertToFormat(QImage::Format_ARGB32_Premultiplied));
            QCOMPARE(d->s.frames[0].layers[0][1].name, pv.layers[0].objectPreviews[1].label);
            QCOMPARE(d->s.frames[0].layers[1].size(), 1);
            QCOMPARE(d->s.frames[0].layers[1][0].type, ObjType::Text);
            for (const auto &L : d->s.frames[0].layers) for (const auto &o : L) QVERIFY(o.id != 0);
        }
        {
            // mixed the other way: bottom rectangle flattened, bitmap on top stays native
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, QVector<QVector<bool>>{{false, true}, {true}, {}}));
            QVERIFY(d);
            QCOMPARE(d->s.layers.size(), pv.layers.size());
            QCOMPARE(d->s.frames[0].layers.size(), pv.layers.size());
            QCOMPARE(d->s.layers[0].name, QString("Back"));
            // the fixture rectangle is outside the canvas: it produces no flattened pixels
            QCOMPARE(d->s.frames[0].layers[0].size(), 1);
            QCOMPARE(d->s.frames[0].layers[0][0].type, ObjType::Bitmap);
            QCOMPARE(d->s.frames[0].layers[0][0].rect, QRectF(20, 15, 40, 30));
            QCOMPARE(d->s.frames[0].layers[0][0].name, pv.layers[0].objects[1].name);
        }
    }

    void flattenedObjectsKeepOriginalLayers() {
        fwpng::FwImportPreview base = fwpng::previewFireworksPng(makeFixture(true).png);
        QVERIFY(base.ok);
        fwpng::FwImportPreview uncached = fwpng::previewFireworksPng(uncachedRectPng(true, nullptr));
        QVERIFY(uncached.ok);

        // bottom to top: uncached rectangle, native text, cached bitmap, native rectangle,
        // cached bitmap; plus an empty layer and the Web Layer
        fwpng::FwObjectPreview rect = uncached.layers[0].objectPreviews[0];
        rect.label = QStringLiteral("Uncached rectangle");
        fwpng::FwObjectPreview text = base.layers[1].objectPreviews[0];
        text.native.name = QStringLiteral("Native text");
        fwpng::FwObjectPreview bitmap = base.layers[0].objectPreviews[1];
        bitmap.label = QStringLiteral("Cached bitmap");
        fwpng::FwObjectPreview nativeRect = rect;
        nativeRect.native.name = QStringLiteral("Native rectangle");
        fwpng::FwObjectPreview top = bitmap;
        top.label = QStringLiteral("Top bitmap");

        fwpng::FwLayerPreview art;
        art.name = QStringLiteral("Artwork");
        art.visible = false;
        art.locked = true;
        art.objectPreviews = {rect, text, bitmap, nativeRect, top};
        for (const auto &op : art.objectPreviews) art.objects.append(op.native);
        art.objectCount = int(art.objects.size());
        VObject later = text.native;
        later.name = QStringLiteral("Later frame text");
        art.laterFrames = {{later}};

        fwpng::FwLayerPreview empty;
        empty.name = QStringLiteral("Empty");

        fwpng::FwObjectPreview slice;
        slice.label = QStringLiteral("Slice");
        slice.hasNative = true;
        slice.native.type = ObjType::Slice;
        slice.native.name = QStringLiteral("Slice");
        fwpng::FwLayerPreview web;
        web.name = QStringLiteral("Web Layer");
        web.web = true;
        web.objectPreviews = {slice};
        web.objects = {slice.native};
        web.objectCount = 1;

        for (int withWeb = 0; withWeb < 2; ++withWeb) {
            fwpng::FwImportPreview pv = base;
            pv.layers = {art, empty};
            if (withWeb) pv.layers.append(web);
            pv.frameCount = 2;

            for (int mode = 0; mode < 4; ++mode) {
                // 0: mixed, 1: all flattened per object, 2: all flattened per layer, 3: reverse mix
                QVector<bool> choice(5, false);
                if (mode == 0) choice = {false, true, false, true, false};
                if (mode == 3) choice = {true, false, true, false, true};
                QVector<QVector<bool>> choices;
                for (const auto &L : pv.layers)
                    choices.append(L.web ? QVector<bool>{false} : L.objectPreviews.isEmpty() ? QVector<bool>{} : choice);
                std::unique_ptr<Document> d(mode == 2
                    ? fwpng::buildDocument(pv, QVector<bool>(pv.layers.size(), false))
                    : fwpng::buildDocument(pv, choices));
                QVERIFY(d);
                QCOMPARE(d->s.layers.size(), pv.layers.size() + (withWeb ? 0 : 1));
                QCOMPARE(d->s.frames.size(), 2);
                for (const auto &fr : d->s.frames) QCOMPARE(fr.layers.size(), d->s.layers.size());
                for (int li = 0; li < pv.layers.size(); ++li) {
                    QCOMPARE(d->s.layers[li].name, pv.layers[li].name);
                    QCOMPARE(d->s.layers[li].visible, pv.layers[li].visible);
                    QCOMPARE(d->s.layers[li].locked, pv.layers[li].locked);
                    QCOMPARE(d->s.layers[li].web, pv.layers[li].web);
                    QCOMPARE(d->s.layers[li].shared, pv.layers[li].web);
                }
                const auto &objs = d->s.frames[0].layers[0];
                QCOMPARE(objs.size(), art.objectPreviews.size());
                for (int k = 0; k < objs.size(); ++k) {
                    const auto &op = art.objectPreviews[k];
                    const auto &o = objs[k];
                    if (choice[k]) {
                        QCOMPARE(o.type, op.native.type);
                        QCOMPARE(o.name, op.native.name);
                        QCOMPARE(o.rect, op.native.rect);
                        QCOMPARE(o.image, op.native.image);
                    } else {
                        QCOMPARE(o.type, ObjType::Bitmap);
                        QCOMPARE(o.name, op.label);
                        QVERIFY(!o.image.isNull());
                        QImage actual(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
                        actual.fill(Qt::transparent);
                        {
                            QPainter p(&actual);
                            p.drawImage(o.rect.topLeft(), o.image);
                        }
                        QImage expected(pv.width, pv.height, QImage::Format_ARGB32_Premultiplied);
                        expected.fill(Qt::transparent);
                        {
                            QPainter p(&expected);
                            if (op.hasCachedPixels) p.drawImage(op.cachedPos, op.cachedPixels);
                            else render::drawObject(p, op.native, QRect(0, 0, pv.width, pv.height));
                        }
                        QCOMPARE(actual, expected);
                    }
                }
                QVERIFY(d->s.frames[0].layers[1].isEmpty());
                QVERIFY(d->s.frames[1].layers[1].isEmpty());
                QCOMPARE(d->s.frames[1].layers[0].size(), 1);
                QCOMPARE(d->s.frames[1].layers[0][0].name, QString("Later frame text"));
                QCOMPARE(d->s.frames[1].layers[0][0].type, ObjType::Text);
                QVERIFY(d->s.layers[2].web);
                QCOMPARE(d->s.layers[2].name, QString("Web Layer"));
                QCOMPARE(d->s.frames[0].layers[2].size(), withWeb ? 1 : 0);
                if (withWeb) {
                    QCOMPARE(d->s.frames[0].layers[2][0].type, ObjType::Slice);
                    QCOMPARE(d->s.frames[1].layers[2].size(), 1);
                    QCOMPARE(d->s.frames[1].layers[2][0].type, ObjType::Slice);
                }
            }
        }
    }

    void malformedFallsBack() {
        Fixture fx = makeFixture(false);
        // truncate the mkTS payload: preview fails, but the flat PNG still decodes
        QByteArray bad = fx.png;
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(bad.left(bad.size() / 3));
        QVERIFY(!pv.ok);
        QByteArray junk = fx.png;
        int i = junk.indexOf("mkTS");
        QVERIFY(i > 0);
        for (int k = 4; k < 40; ++k) junk[i + k] = char(k * 7);
        QVERIFY(!fwpng::previewFireworksPng(junk).ok || true);   // must not crash
        QImage flat = QImage::fromData(fx.png, "PNG");
        QCOMPARE(flat.size(), QSize(kW, kH));
    }

    void tightTextBoxRecomputed() {
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(makeFixture(false, true).png);
        QVERIFY2(pv.ok, qPrintable(pv.error));
        const VObject &t = pv.layers[1].objects[0];
        QCOMPARE(t.type, ObjType::Text);
        // the stored Fireworks box was 12 x 10; Bonbon recomputed it to fit the text
        QVERIFY(t.rect.width() > 12);
        QVERIFY(t.rect.height() > 10);
        QCOMPARE(t.rect.topLeft(), QPointF(100, 20));
        // render the glyphs alone (no effects) on a large canvas and check nothing is clipped by the box
        VObject nofx = t;
        nofx.effects.clear();
        const int M = 300;
        QImage img = render::renderObjects({nofx}, QRect(-M, -M, kW + 2 * M, kH + 2 * M)).convertToFormat(QImage::Format_ARGB32);
        QRect g;
        {
            int l = img.width(), tp = img.height(), r = -1, b = -1;
            for (int y = 0; y < img.height(); ++y)
                for (int x = 0; x < img.width(); ++x)
                    if (qAlpha(img.pixel(x, y))) { l = qMin(l, x); r = qMax(r, x); tp = qMin(tp, y); b = qMax(b, y); }
            if (r >= 0) g = QRect(l - M, tp - M, r - l + 1, b - tp + 1);
        }
        QVERIFY(!g.isEmpty());
        QVERIFY2(t.rect.adjusted(-1, -1, 1, 1).contains(QRectF(g)),
                 qPrintable(QString("rect %1,%2 %3x%4 glyphs %5,%6 %7x%8").arg(t.rect.x()).arg(t.rect.y()).arg(t.rect.width()).arg(t.rect.height()).arg(g.x()).arg(g.y()).arg(g.width()).arg(g.height())));
        // the built document carries the recomputed bounds too
        std::unique_ptr<Document> d(fwpng::buildDocument(pv, {true, true, true}));
        QVERIFY(d);
        QCOMPARE(d->s.frames[0].layers[1][0].rect, t.rect);
    }

    void blankLayerAccuracy() {
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(makeFixture(false).png);
        QVERIFY2(pv.ok, qPrintable(pv.error));
        // blank layers: both renders identically transparent -> 100%
        QCOMPARE(pv.layers[2].accuracyPercent, 100.0);
        // identical images -> 100, one blank vs non-blank -> lower
        QImage blank(20, 20, QImage::Format_ARGB32_Premultiplied);
        blank.fill(Qt::transparent);
        QImage full(20, 20, QImage::Format_ARGB32_Premultiplied);
        full.fill(Qt::red);
        QCOMPARE(fwpng::imageAccuracy(blank, blank), 100.0);
        QVERIFY(fwpng::imageAccuracy(blank, full) < 75.0);
    }


    void mappedFeatures() {
        auto pbt = [](double x, double y, bool curve, double xpc, double ypc, double xsc, double ysc, bool hasP, bool hasS) {
            QByteArray b = vf("XLC", x) + vf("YLC", y);
            if (hasP) { b += vf("XPC", xpc) + vf("YPC", ypc); }
            if (hasS) { b += vf("XSC", xsc) + vf("YSC", ysc); }
            if (curve) b += vb("CRV", true);
            b += vv("BZL", vv("BAZ", QByteArray()));
            return vv("PBT", b);
        };
        QByteArray curve = vv("PBL", vv("PBP", vb("ISC", false)
            + pbt(10, 40, true, 10, 40, 10, 10, false, true)
            + pbt(50, 20, true, 30, 5, 70, 40, true, true)
            + pbt(90, 40, true, 80, 50, 90, 40, true, false)));
        curve += vi("BLD", 2);
        curve += vv("PAT", vi("BCL", 0xff0033aa) + vi("FCL", 0xffff0000)
            + vv("BPL", vs("CAT", "bc_Basic") + vs("INM", "Hard Line") + vi("BDI", 6))
            + vv("FPL", vs("CAT", "fc_Linear") + vv("FGL", vv("FGV", vv("FGI", vf("FGP", 0) + vi("FGC", 0xffff0000)) + vv("FGI", vf("FGP", 1) + vi("FGC", 0xff0000ff))))));
        curve += vf("PSX", 10) + vf("PSY", 30) + vf("PEX", 90) + vf("PEY", 30) + vf("PFX", 10) + vf("PFY", 50);
        curve += vi("BRP", 2);
        QByteArray efl = vv("EPS", vv("DCE", vs("DCK", "mkbFile_WriteOnly_TemporaryEffectUiName") + vs("DCV", "Motion Blur..."))
            + vv("DCE", vs("DCK", "EffectMoaID") + vs("DCV", "{538016b6-ffd6-418f-a10c590e6ee841ae}"))
            + vv("DCE", vs("DCK", "motion_blur_angle") + vs("DCV", "45"))
            + vv("DCE", vs("DCK", "motion_blur_distance") + vs("DCV", "12")));
        curve += vv("EFL", efl);

        QByteArray rect = vv("PBL", vv("PBP", vb("ISC", true)
            + pbt(20, 20, false, 0, 0, 0, 0, false, false)
            + pbt(60, 20, false, 0, 0, 0, 0, false, false)
            + pbt(60, 60, false, 0, 0, 0, 0, false, false)
            + pbt(20, 60, false, 0, 0, 0, 0, false, false)));
        QByteArray oval = vv("PBL", vv("PBP", vb("ISC", true)
            + pbt(80, 40, true, 80, 50, 80, 30, false, false)));
        // simpler oval not needed
        QByteArray grp = vi("GRT", 0) + vv("ELM", vv("PTH", rect) + vv("PTH", curve));

        QByteArray slice = vi("FCL", 0xff00ff00) + vi("URS", 0) + vf("LFT", 5) + vf("TOP", 5) + vf("RIT", 40) + vf("BOT", 30);
        QByteArray hot = vi("FCL", 0xff00ffff) + vi("URS", 1) + vf("LFT", 50) + vf("TOP", 10) + vf("RIT", 90) + vf("BOT", 50);

        auto layerFrames = [](const QString &name, const QVector<QByteArray> &frames, bool web) {
            QByteArray b = vb("BKG", false) + vb("URL", web) + vs("LNM", name) + vb("MSL", web);
            QByteArray cll;
            for (const QByteArray &objs : frames) cll += vv("CEL", vb("LCK", false) + vv("ELM", objs));
            b += vv("CLL", cll);
            b += vv("VIF", vb("VIS", true));
            return vv("LAY", b);
        };
        QByteArray root;
        root += vi("FRC", 2) + vf("WID", 120) + vf("HIT", 80) + vi("BGC", 0xffffffff);
        root += vv("LYL", layerFrames("Art", {vv("GRP", grp), vv("PTH", rect)}, false)
                         + layerFrames("Web Layer", {vv("URL", slice) + vv("URL", hot)}, true));
        QByteArray png("\x89PNG\r\n\x1a\n", 8);
        QByteArray ihdr; be32(ihdr, 120); be32(ihdr, 80); ihdr.append("\x08\x06\x00\x00\x00", 5);
        png += chunk("IHDR", ihdr);
        png += chunk("mkBF", QByteArray("\xfa\xde\xca\xfe", 4) + QByteArray(68, '\0'));
        png += chunk("mkTS", deflateAll(vv("MKB", root)));
        QByteArray raw;
        for (int y = 0; y < 80; ++y) { raw.append('\0'); for (int x = 0; x < 120; ++x) raw.append("\xff\xff\xff\xff", 4); }
        png += chunk("IDAT", deflateAll(raw));
        png += chunk("IEND", QByteArray());

        auto pv = fwpng::previewFireworksPng(png, "mapped.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        QCOMPARE(pv.frameCount, 2);
        QCOMPARE(pv.layers.size(), 2);
        QCOMPARE(pv.layers[0].objects.size(), 1);
        QCOMPARE(pv.layers[0].objects[0].type, ObjType::Group);
        QCOMPARE(pv.layers[0].objects[0].children.size(), 2);
        const VObject &c = pv.layers[0].objects[0].children[1]; // top stored last after reverse? stored top first curve?
        // stored order top first: rect then curve, reversed bottom first => curve then rect?
        // ELM order rect then curve means rect is top. bottom-first children: curve, rect.
        const VObject *path = nullptr;
        for (const VObject &ch : pv.layers[0].objects[0].children)
            if (ch.type == ObjType::Path) path = &ch;
        QVERIFY(path);
        QCOMPARE(path->closed, false);
        QVERIFY(!path->hIn.isEmpty());
        QCOMPARE(path->blend, BlendMode::Multiply);
        QVERIFY(path->strokeOn);
        QCOMPARE(path->strokeWidth, 6.0);
        QCOMPARE(path->strokeAlign, 2);
        QCOMPARE(path->fillKind, FillKind::Linear);
        QCOMPARE(path->effects.size(), 1);
        QCOMPARE(path->effects[0].type, EffectType::MotionBlur);
        QCOMPARE(path->effects[0].distance, 12.0);
        QCOMPARE(pv.layers[0].laterFrames.size(), 1);
        QCOMPARE(pv.layers[1].objects.size(), 2);
        bool sawSlice = false, sawHot = false;
        for (const VObject &o : pv.layers[1].objects) {
            if (o.type == ObjType::Slice) sawSlice = true;
            if (o.type == ObjType::Hotspot) { sawHot = true; QCOMPARE(o.webShape, WebShape::Circle); }
        }
        QVERIFY(sawSlice);
        QVERIFY(sawHot);
        Document *d = fwpng::buildDocument(pv, QVector<bool>{});
        QVERIFY(d);
        QCOMPARE(d->s.frames.size(), 2);
        delete d;
        Q_UNUSED(c);
    }

    void objectPreviews() {
        Fixture fx = makeFixture(false);
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(fx.png);
        QVERIFY2(pv.ok, qPrintable(pv.error));
        const auto &back = pv.layers[0];
        QCOMPARE(back.objectPreviews.size(), 2);
        QCOMPARE(back.objectPreviews[0].kind, QString("Rectangle"));
        QVERIFY(!back.objectPreviews[0].hasCachedPixels);
        QVERIFY(back.objectPreviews[0].hasNative);
        // (the fixture rectangle is outside the canvas: nothing rendered, so 100%)
        QVERIFY(!back.objectPreviews[0].rendered);
        QCOMPARE(back.objectPreviews[0].accuracyPercent, 100.0);
        QCOMPARE(back.objectPreviews[1].kind, QString("Bitmap"));
        QCOMPARE(back.objectPreviews[1].label, QString("Bitmap"));
        QVERIFY(back.objectPreviews[1].hasCachedPixels);
        QVERIFY(!back.objectPreviews[1].comparedAgainstFlattened);
        QVERIFY(back.objectPreviews[1].accuracyPercent > 99.9);
        QCOMPARE(back.objectPreviews[1].cachedPos, QPoint(20, 15));
        const auto &tl = pv.layers[1];
        QCOMPARE(tl.objectPreviews.size(), 1);
        QCOMPARE(tl.objectPreviews[0].kind, QString("Text"));
        QCOMPARE(tl.objectPreviews[0].label, QString("Text: \"Hi Yo\""));
        QVERIFY(tl.objectPreviews[0].hasCachedPixels);
        QCOMPARE(tl.objectPreviews[0].accuracyPercent, tl.accuracyPercent);
        for (const auto &L : pv.layers)
            for (const auto &op : L.objectPreviews) {
                QVERIFY(op.accuracyPercent >= 0.0 && op.accuracyPercent <= 100.0);
                QVERIFY(!op.label.isEmpty());
            }
        QVERIFY(pv.layers[2].objectPreviews.isEmpty());
        QCOMPARE(pv.layers[2].accuracyPercent, 100.0);
    }

    // A Fireworks PNG with one uncached rectangle path on the canvas; the IDAT is either the
    // same rectangle rendered by Bonbon (matching) or a plain colour (different).
    static QByteArray uncachedRectPng(bool matchingIdat, QImage *rendered) {
        QByteArray pat = vi("BCL", 0xffff0000) + vi("FCL", 0xffcc2020) + vv("FPL", vs("CAT", "fc_Solid") + vs("INM", "Solid"));
        QByteArray pts;
        const QPointF P[] = {QPointF(30, 20), QPointF(150, 20), QPointF(150, 90), QPointF(30, 90)};
        for (const QPointF &p : P)
            pts += vv("PBT", vf("XLC", p.x()) + vf("YLC", p.y()) + vv("BZL", vi("BZC", 1) + vv("BAZ", QByteArray())));
        QByteArray pth = vv("PAT", pat) + vi("BRP", 1);
        pth += vv("PBL", vv("PBP", vb("ISC", true) + vi("PPC", 4) + pts));
        QByteArray lay = vb("BKG", false) + vb("URL", false) + vs("LNM", "Art") + vb("MSL", false);
        lay += vv("CLL", vv("CEL", vb("LCK", false) + vv("ELM", vv("PTH", pth))));
        lay += vv("VIF", vb("VIS", true));
        QByteArray root = vi("FRC", 1) + vf("WID", kW) + vf("HIT", kH) + vi("BGC", 0xffffffff);
        root += vv("LYL", vv("LAY", lay));
        auto wrap = [&](const QImage &idat) {
            QByteArray png("\x89PNG\r\n\x1a\n", 8);
            QByteArray ihdr; be32(ihdr, kW); be32(ihdr, kH); ihdr.append("\x08\x06\x00\x00\x00", 5);
            png += chunk("IHDR", ihdr);
            png += chunk("mkBF", QByteArray("\xfa\xde\xca\xfe", 4) + QByteArray(68, '\0'));
            png += chunk("mkTS", deflateAll(vv("MKB", root)));
            QByteArray enc;
            QBuffer buf(&enc);
            buf.open(QIODevice::WriteOnly);
            idat.save(&buf, "PNG");
            // reuse the encoded IDAT chunks
            qsizetype p = 8;
            while (p + 12 <= enc.size()) {
                const quint32 n = qFromBigEndian<quint32>(enc.constData() + p);
                if (enc.mid(p + 4, 4) == "IDAT") png += enc.mid(p, n + 12);
                p += 12 + n;
            }
            png += chunk("IEND", QByteArray());
            return png;
        };
        QImage plain(kW, kH, QImage::Format_ARGB32);
        plain.fill(QColor(0x33, 0x66, 0x99));
        if (!matchingIdat) return wrap(plain);
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(wrap(plain));
        QImage img(kW, kH, QImage::Format_ARGB32_Premultiplied);
        img.fill(Qt::white);
        if (pv.ok && !pv.layers.isEmpty()) {
            QPainter p(&img);
            for (const VObject &o : pv.layers[0].objects) render::drawObject(p, o, QRect(0, 0, kW, kH));
        }
        if (rendered) *rendered = img;
        return wrap(img);
    }

    void uncachedPathScoredAgainstFlattened() {
        QImage rendered;
        fwpng::FwImportPreview same = fwpng::previewFireworksPng(uncachedRectPng(true, &rendered));
        fwpng::FwImportPreview diff = fwpng::previewFireworksPng(uncachedRectPng(false, nullptr));
        QVERIFY(same.ok && diff.ok);
        QCOMPARE(diff.layers.size(), 1);
        QCOMPARE(diff.layers[0].objectPreviews.size(), 1);
        const auto &r = diff.layers[0].objectPreviews[0];
        QCOMPARE(r.kind, QString("Rectangle"));
        QVERIFY(!r.hasCachedPixels);
        QVERIFY(r.rendered);
        QVERIFY(r.comparedAgainstFlattened);
        // the flattened PNG is a plain colour, nothing like the rectangle: never Bonbon vs Bonbon
        QVERIFY2(r.accuracyPercent < 100.0, qPrintable(QString::number(r.accuracyPercent)));
        QVERIFY(diff.layers[0].comparedAgainstFlattened);
        QVERIFY2(diff.layers[0].accuracyPercent < 100.0, qPrintable(QString::number(diff.layers[0].accuracyPercent)));
        // when the flattened PNG is exactly Bonbon's rendering, the score is 100
        const auto &r2 = same.layers[0].objectPreviews[0];
        QVERIFY(r2.comparedAgainstFlattened);
        QVERIFY2(r2.accuracyPercent > 99.99, qPrintable(QString::number(r2.accuracyPercent)));
        QVERIFY2(same.layers[0].accuracyPercent > 99.99, qPrintable(QString::number(same.layers[0].accuracyPercent)));

        // unticked: the uncached object becomes a bitmap inside its original layer, with its rendered pixels
        std::unique_ptr<Document> d(fwpng::buildDocument(diff, QVector<QVector<bool>>{{false}}));
        QVERIFY(d);
        QCOMPARE(d->s.layers.size(), diff.layers.size() + 1);   // original layer + added Web Layer
        QCOMPARE(d->s.layers[0].name, QString("Art"));
        QCOMPARE(d->s.frames[0].layers[0].size(), 1);
        QCOMPARE(d->s.frames[0].layers[0][0].type, ObjType::Bitmap);
        QCOMPARE(d->s.frames[0].layers[0][0].name, r.label);
        QVERIFY(d->s.layers[1].web);
    }

    void dialog() {
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(makeFixture(false).png, "fixture.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        FwImportDialog dlg(pv);
        QTreeWidget *t = dlg.tree();
        QCOMPARE(t->columnCount(), 3);
        QCOMPARE(t->headerItem()->text(0), QString("Layer / Object"));
        QCOMPARE(t->headerItem()->text(1), QString("Accuracy"));
        QCOMPARE(t->headerItem()->text(2), QString("Import as Object"));
        QCOMPARE(t->topLevelItemCount(), 3);
        // top layer first
        QCOMPARE(t->topLevelItem(0)->text(0), QString("Web Layer"));
        QVERIFY(t->topLevelItem(2)->text(0).startsWith(QString("Back")));
        QCOMPARE(t->topLevelItem(2)->childCount(), 2);
        QCOMPARE(t->topLevelItem(1)->childCount(), 1);
        // Back stored bitmap (top) then path: tree shows the bitmap first
        QCOMPARE(t->topLevelItem(2)->child(0)->text(0), QString("Bitmap"));
        QCOMPARE(t->topLevelItem(2)->child(1)->text(0), QString("Rectangle"));
        QVERIFY(t->topLevelItem(2)->isExpanded());
        QCOMPARE(dlg.allFlattenedBox()->text(), QString("Import all objects as &flattened pixels"));
        auto numeric = [](QTreeWidgetItem *it) {
            const QString acc = it->text(1);
            if (!acc.endsWith('%') || acc == QString("Empty")) return false;
            bool ok = false;
            acc.left(acc.size() - 1).toDouble(&ok);
            return ok;
        };
        for (int i = 0; i < t->topLevelItemCount(); ++i) {
            QVERIFY(numeric(t->topLevelItem(i)));
            QVERIFY(t->topLevelItem(i)->font(0).bold());
            for (int c = 0; c < t->topLevelItem(i)->childCount(); ++c) QVERIFY(numeric(t->topLevelItem(i)->child(c)));
        }
        QCOMPARE(t->topLevelItem(0)->text(1), QString("100.0%"));
        QCOMPARE(dlg.importAsObject(), QVector<bool>({true, true, true}));
        QCOMPARE(dlg.allFlattenedBox()->checkState(), Qt::Unchecked);

        // untick the top object of Back (the bitmap, object index 1 bottom-first)
        dlg.setImportObjectAsNative(0, 1, false);
        QCOMPARE(dlg.importObjectAsNative(), (QVector<QVector<bool>>{{true, false}, {true}, {true}}));
        QCOMPARE(t->topLevelItem(2)->checkState(2), Qt::PartiallyChecked);
        QCOMPARE(dlg.allFlattenedBox()->checkState(), Qt::PartiallyChecked);

        // unticking a layer unticks all its objects
        dlg.setImportAsObject(0, false);
        QCOMPARE(dlg.importObjectAsNative(), (QVector<QVector<bool>>{{false, false}, {true}, {true}}));
        QCOMPARE(t->topLevelItem(2)->child(0)->checkState(2), Qt::Unchecked);
        dlg.setImportAsObject(0, true);
        QCOMPARE(t->topLevelItem(2)->checkState(2), Qt::Checked);
        QCOMPARE(dlg.importObjectAsNative(), (QVector<QVector<bool>>{{true, true}, {true}, {true}}));

        // ticking the last unticked child checks the layer
        dlg.setImportObjectAsNative(0, 0, false);
        QCOMPARE(t->topLevelItem(2)->checkState(2), Qt::PartiallyChecked);
        dlg.setImportObjectAsNative(0, 0, true);
        QCOMPARE(t->topLevelItem(2)->checkState(2), Qt::Checked);

        dlg.setImportObjectAsNative(0, 1, false);
        dlg.allFlattenedBox()->click();   // partial -> all flattened
        QCOMPARE(dlg.importObjectAsNative(), (QVector<QVector<bool>>{{false, false}, {false}, {false}}));
        QCOMPARE(dlg.allFlattenedBox()->checkState(), Qt::Checked);
        QVERIFY(!(t->topLevelItem(2)->flags() & Qt::ItemIsEnabled));
        dlg.allFlattenedBox()->click();   // restores the previous choices
        QCOMPARE(dlg.importObjectAsNative(), (QVector<QVector<bool>>{{true, false}, {true}, {true}}));
        QVERIFY(t->topLevelItem(2)->flags() & Qt::ItemIsEnabled);
        QCOMPARE(dlg.allFlattenedBox()->checkState(), Qt::PartiallyChecked);
    }

    void hiddenObjectsAndBitmapGlow() {
        TileStore ts;
        const int W = 160, H = 120;
        QImage back = solid(W, H, QColor(40, 40, 40));
        QImage hidden = solid(30, 30, QColor(0, 255, 0));
        QImage glowSrc(24, 24, QImage::Format_ARGB32);
        glowSrc.fill(Qt::transparent);
        for (int y = 4; y < 20; ++y)
            for (int x = 4; x < 20; ++x) glowSrc.setPixel(x, y, qRgba(255, 255, 255, 255));

        auto imgBody = [&](const QImage &img, double x, double y) {
            QByteArray b;
            b += vf("XOF", 0) + vf("YOF", 0) + vf("XLC", x) + vf("YLC", y);
            b += vi("WPX", img.width()) + vi("HPX", img.height()) + vi("TSZ", 128);
            b += vv("TIL", ts.til(img));
            return b;
        };
        // stored top first: glowing bitmap, hidden green square, background
        QByteArray glowImg = imgBody(glowSrc, 100, 50);
        glowImg += vv("EFL", vs("CAT", "UNUSED") + vs("INM", "UNUSED") + effect({{"EffectIsVisible", "true"},
                       {"EffectMoaID", "{7fe61102-6ce2-11d1-8c76000502701850}"}, {"BevelType", "4"},
                       {"BevelWidth", "10"}, {"BevelContrast", "65"}, {"MaskSoftness", "12"},
                       {"OuterBevelColor", "#df0000"}, {"ShowObject", "false"}, {"GlowStartDistance", "0"},
                       {"GlowWidth", "5"}, {"mkbFile_WriteOnly_TemporaryEffectUiName", "Glow"}}));
        glowImg += vv("DTA", QByteArray());
        QByteArray hiddenImg = vb("VIS", false) + imgBody(hidden, 20, 20) + vv("DTA", QByteArray());
        QByteArray objs = vv("IMG", glowImg) + vv("IMG", hiddenImg) + imgNode(ts, back, 0, 0);

        QByteArray layer = vb("BKG", false) + vb("URL", false) + vs("LNM", "Layer 1") + vb("MSL", false);
        layer += vv("CLL", vv("CEL", vb("LCK", false) + vv("ELM", objs)));
        layer += vv("VIF", vb("VIS", true));
        QByteArray root = vi("FRC", 1) + vf("WID", W) + vf("HIT", H) + vf("RES", 28.346457) + vi("BGC", 0xffffff);
        root += vv("LYL", vv("LAY", layer));
        QByteArray png("\x89PNG\r\n\x1a\n", 8);
        QByteArray ihdr;
        be32(ihdr, W); be32(ihdr, H);
        ihdr.append("\x08\x06\x00\x00\x00", 5);
        png += chunk("IHDR", ihdr);
        png += chunk("mkTS", deflateAll(vv("MKB", root)));
        png += ts.chunks;
        QByteArray raw;
        for (int y = 0; y < H; ++y) {
            raw.append('\0');
            for (int x = 0; x < W; ++x) raw.append("\x28\x28\x28\xff", 4);
        }
        png += chunk("IDAT", deflateAll(raw));
        png += chunk("IEND", QByteArray());

        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(png, "glow.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        QCOMPARE(pv.layers.size(), 1);
        const auto &ops = pv.layers[0].objectPreviews;   // bottom first
        QCOMPARE(ops.size(), 3);
        QVERIFY(ops[0].visible);
        QVERIFY(!ops[1].visible);
        QVERIFY(ops[2].visible);
        QVERIFY(ops[2].cachedPixelsPreEffect);
        QCOMPARE(ops[2].native.effects.size(), 1);
        QVERIFY(!ops[1].native.visible);

        // native import: hidden stays hidden, bitmap keeps its Glow as a Live Effect
        {
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, QVector<QVector<bool>>{{true, true, true}}));
            QVERIFY(d);
            const auto &objsOut = d->s.frames[0].layers[0];
            QCOMPARE(objsOut.size(), 3);
            QVERIFY(objsOut[0].visible);
            QVERIFY(!objsOut[1].visible);
            QCOMPARE(objsOut[2].effects.size(), 1);
            const QImage img = render::renderFrame(d->s, 0, true).convertToFormat(QImage::Format_ARGB32);
            QCOMPARE(img.pixel(30, 30), qRgb(40, 40, 40));   // hidden green square not drawn
            const QRgb g = img.pixel(100 + 1, 50 + 12);      // just left of the white square: glow
            QVERIFY2(qRed(g) > qGreen(g) + 30, qPrintable(QString("native glow pixel %1").arg(g, 0, 16)));
        }
        // flattened import: hidden stays hidden, glow baked into the flattened bitmap pixels
        {
            std::unique_ptr<Document> d(fwpng::buildDocument(pv, QVector<QVector<bool>>{{false, false, false}}));
            QVERIFY(d);
            const auto &objsOut = d->s.frames[0].layers[0];
            QCOMPARE(objsOut.size(), 3);
            QVERIFY(!objsOut[1].visible);
            QCOMPARE(objsOut[1].type, ObjType::Bitmap);
            QCOMPARE(objsOut[2].type, ObjType::Bitmap);
            QVERIFY(objsOut[2].effects.isEmpty());
            QVERIFY(objsOut[2].rect.width() > 24);   // glow extends the bitmap beyond the 24 px source
            const QImage img = render::renderFrame(d->s, 0, true).convertToFormat(QImage::Format_ARGB32);
            QCOMPARE(img.pixel(30, 30), qRgb(40, 40, 40));
            const QRgb g = img.pixel(100 + 1, 50 + 12);
            QVERIFY2(qRed(g) > qGreen(g) + 30, qPrintable(QString("flattened glow pixel %1").arg(g, 0, 16)));
        }
    }

    void dialogFlatImageButton() {
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(makeFixture(false).png, "fixture.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        {
            FwImportDialog dlg(pv);
            QVERIFY(!dlg.importAsFlatImage());
            QPushButton *flat = dlg.findChild<QPushButton *>(QStringLiteral("fwImportFlatImage"));
            QVERIFY(flat);
            QCOMPARE(flat->text(), QString("Import as Flat &Image"));
            flat->click();
            QCOMPARE(dlg.result(), int(QDialog::Accepted));
            QVERIFY(dlg.importAsFlatImage());
        }
        {
            FwImportDialog dlg(pv);
            QPushButton *imp = nullptr;
            for (QPushButton *b : dlg.findChildren<QPushButton *>())
                if (b->text() == QString("&Import")) imp = b;
            QVERIFY(imp);
            imp->click();
            QCOMPARE(dlg.result(), int(QDialog::Accepted));
            QVERIFY(!dlg.importAsFlatImage());
        }
    }

    void dialogMarksHiddenObjects() {
        // reuse the glow fixture through the preview of hiddenObjectsAndBitmapGlow is not shared;
        // check the sample-free path: a hidden object row is labelled "(hidden)".
        fwpng::FwImportPreview pv = fwpng::previewFireworksPng(makeFixture(false).png, "fixture.png");
        QVERIFY2(pv.ok, qPrintable(pv.error));
        pv.layers[0].objectPreviews[0].visible = false;
        FwImportDialog dlg(pv);
        QTreeWidget *t = dlg.tree();
        bool found = false;
        for (int i = 0; i < t->topLevelItemCount(); ++i)
            for (int c = 0; c < t->topLevelItem(i)->childCount(); ++c)
                if (t->topLevelItem(i)->child(c)->text(0).endsWith(QString("(hidden)"))) found = true;
        QVERIFY(found);
    }
};

QTEST_MAIN(FireworksPngTest)
#include "fireworks_png_test.moc"

