// Modern web & HTML/CSS export suite tests:
// - Object-to-CSS, Copy as CSS, CSS Variables export, Single-file HTML/CSS Canvas export
#include "core/Document.h"
#include "core/TextRuns.h"
#include "io/CssExport.h"
#include "io/HtmlExport.h"
#include "ui/Dialogs.h"
#include "ui/MainWindow.h"
#include <QComboBox>
#include <QApplication>
#include <QClipboard>
#include <QFile>
#include <QTemporaryDir>
#include <QtTest>
#include <QRegularExpression>
#include <QProcess>
#include <QUrl>
#include <QTimer>
#include <QInputDialog>
#include "core/Render.h"
#include "ui/Canvas.h"
#include "ui/DocumentView.h"
#include "ui/AppState.h"

class WebExportTest : public QObject {
    Q_OBJECT

    static QString readText(const QString &path) {
        QFile f(path);
        if (!f.open(QIODevice::ReadOnly)) return {};
        return QString::fromUtf8(f.readAll());
    }

    static Document *makeRichDoc(QObject *parent = nullptr) {
        Document *doc = Document::createNew(400, 300, QColor(0xF8, 0xFA, 0xFC), parent);

        // 1. Rounded gradient rect with drop shadow
        VObject rect;
        rect.type = ObjType::Rect;
        rect.name = QStringLiteral("HeroCard");
        rect.rect = QRectF(20, 20, 160, 80);
        rect.roundness = 25;
        rect.fillOn = true;
        rect.fillKind = FillKind::Linear;
        rect.gradient = {{0.0, QColor(0x1E, 0x40, 0xAF)}, {1.0, QColor(0x3B, 0x82, 0xF6)}};
        rect.gradP0 = QPointF(0, 0.5);
        rect.gradP1 = QPointF(1, 0.5);
        rect.strokeOn = true;
        rect.stroke = QColor(0x1D, 0x4E, 0xD8);
        rect.strokeWidth = 2;
        LiveEffect ds = LiveEffect::make(EffectType::DropShadow);
        ds.distance = 8;
        ds.angle = 315;
        ds.softness = 12;
        ds.color = QColor(0, 0, 0);
        ds.opacity = 40;
        rect.effects << ds;
        doc->addObject(rect);

        // 2. Rich text object with per-selection TextRun overrides
        VObject txt;
        txt.type = ObjType::Text;
        txt.name = QStringLiteral("Headline");
        txt.rect = QRectF(20, 120, 260, 60);
        txt.text = QStringLiteral("Hello Rich World");
        txt.fontFamily = QStringLiteral("Inter");
        txt.fontSize = 24;
        txt.fillOn = true;
        txt.fill = QColor(0x11, 0x18, 0x27);
        txt.strokeOn = false;
        TextRun r1;
        r1.start = 6;
        r1.length = 4; // "Rich"
        r1.bold = 1;
        r1.italic = 1;
        r1.underline = 1;
        r1.color = QColor(0xEF, 0x44, 0x44);
        r1.fontSize = 30;
        txt.textRuns << r1;
        doc->addObject(txt);

        // 3. Complex vector Path (should become inline <svg>)
        VObject path;
        path.type = ObjType::Path;
        path.name = QStringLiteral("StarPath");
        path.points = QPolygonF({QPointF(240, 20), QPointF(280, 90), QPointF(210, 60)});
        path.closed = true;
        path.fillOn = true;
        path.fill = QColor(0x10, 0xB9, 0x81);
        path.strokeOn = false;
        doc->addObject(path);

        // 4. Bitmap object (should become base64 data-URI <img>)
        VObject bmp;
        bmp.type = ObjType::Bitmap;
        bmp.name = QStringLiteral("PhotoTile");
        bmp.rect = QRectF(300, 180, 40, 40);
        bmp.image = QImage(40, 40, QImage::Format_ARGB32_Premultiplied);
        bmp.image.fill(QColor(0xF5, 0x9E, 0x0B));
        doc->addObject(bmp);

        return doc;
    }

private slots:
    void cssForObjectAndSelection() {
        std::unique_ptr<Document> doc(makeRichDoc());
        const auto &objs = doc->s.frames[0].layers[0];
        QCOMPARE(objs.size(), 4);

        const QString rectCss = cssexport::cssForObject(objs[0]);
        QVERIFY(rectCss.contains(QStringLiteral("linear-gradient(")));
        QVERIFY(rectCss.contains(QStringLiteral("#1e40af")));
        QVERIFY(rectCss.contains(QStringLiteral("#3b82f6")));
        QVERIFY(rectCss.contains(QStringLiteral("border: 2px solid #1d4ed8")));
        QVERIFY(rectCss.contains(QStringLiteral("border-radius: 10px")));
        QVERIFY(rectCss.contains(QStringLiteral("box-shadow:")));

        const QString txtCss = cssexport::cssForObject(objs[1]);
        QVERIFY(txtCss.contains(QStringLiteral("font-family: 'Inter', sans-serif")));
        QVERIFY(txtCss.contains(QStringLiteral("font-size: 24px")));
        QVERIFY(txtCss.contains(QStringLiteral("color: #111827")));

        const QString multiCss = cssexport::cssForSelection(QVector<const VObject *>{&objs[0], &objs[1]});
        QVERIFY(multiCss.contains(QStringLiteral(".herocard {")));
        QVERIFY(multiCss.contains(QStringLiteral(".headline {")));
    }

    void copyAsCssViaMainWindow() {
        qApp->setProperty("lw_testing", true);
        MainWindow w;
        Document *doc = makeRichDoc();
        w.addDocument(doc);
        const quint64 rectId = doc->s.frames[0].layers[0][0].id;
        doc->selectOnly(rectId);
        QVERIFY(w.editCopyAsCss());
        const QString clip = QApplication::clipboard()->text();
        QVERIFY(clip.contains(QStringLiteral("linear-gradient(")));
        QVERIFY(clip.contains(QStringLiteral("border-radius:")));
        QVERIFY(clip.contains(QStringLiteral("box-shadow:")));
    }

    void cssVariablesExport() {
        std::unique_ptr<Document> doc(makeRichDoc());
        doc->exportOptions.customPalette = {qRgb(0xAA, 0xBB, 0xCC)};
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cssPath = dir.filePath(QStringLiteral("vars.css"));
        QString err;
        QVERIFY2(cssexport::exportCssVariables(*doc, cssPath, 0, {}, &err), qPrintable(err));
        const QString css = readText(cssPath);
        QVERIFY(css.contains(QStringLiteral(":root {")));
        QVERIFY(css.contains(QStringLiteral("--color-1:")));
        QVERIFY(css.contains(QStringLiteral("#aabbcc")));
        QVERIFY(css.contains(QStringLiteral("#ef4444"))); // from TextRun
        QVERIFY(css.contains(QStringLiteral("--font-1: 'Inter', sans-serif;")));
        QVERIFY(css.contains(QStringLiteral("--shadow-1:")));
    }

    void singleFileHtmlCssCanvasExport() {
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString htmlPath = dir.filePath(QStringLiteral("canvas.html"));
        QString err;
        QVERIFY2(cssexport::exportCanvasHtml(*doc, htmlPath, 0, {}, &err), qPrintable(err));
        const QString html = readText(htmlPath);
        QVERIFY(html.contains(QStringLiteral("<!DOCTYPE html>")));
        QVERIFY(html.contains(QStringLiteral(".lw-canvas")));
        QVERIFY(html.contains(QStringLiteral("width: 400px; height: 300px")));
        // Rect CSS
        QVERIFY(html.contains(QStringLiteral("linear-gradient(")));
        QVERIFY(html.contains(QStringLiteral("border-radius: 10px")));
        QVERIFY(html.contains(QStringLiteral("box-shadow:")));
        // Rich text runs -> <span> with bold/italic/underline/color/font-size
        QVERIFY(html.contains(QStringLiteral("Hello ")));
        QVERIFY(html.contains(QStringLiteral(">Rich</span>")));
        QVERIFY(html.contains(QStringLiteral("font-weight:700")));
        QVERIFY(html.contains(QStringLiteral("font-style:italic")));
        QVERIFY(html.contains(QStringLiteral("text-decoration:underline")));
        QVERIFY(html.contains(QStringLiteral("color:#ef4444")));
        QVERIFY(html.contains(QStringLiteral("font-size:30px")));
        // Complex path -> inline <svg>
        QVERIFY(html.contains(QStringLiteral("<svg")));
        QVERIFY(html.contains(QStringLiteral("<path")));
        // Bitmap -> self-contained base64 data URI <img>
        QVERIFY(html.contains(QStringLiteral("src=\"data:image/png;base64,")));
    }

    void sliceSvgExportAndGridLazyLoad() {
        std::unique_ptr<Document> doc(makeRichDoc());
        const int web = doc->ensureWebLayer();
        VObject s1;
        s1.id = doc->newId();
        s1.type = ObjType::Slice;
        s1.name = QStringLiteral("LogoSlice");
        s1.rect = QRectF(0, 0, 200, 150);
        s1.sliceCustomOpt = true;
        s1.sliceOpt.format = Fmt::SVG;
        doc->s.frames[0].layers[web].append(s1);

        VObject s2;
        s2.id = doc->newId();
        s2.type = ObjType::Slice;
        s2.name = QStringLiteral("BannerSlice");
        s2.rect = QRectF(200, 0, 200, 150);
        doc->s.frames[0].layers[web].append(s2);

        QTemporaryDir dir;
        QVERIFY(dir.isValid());

        // 1. Export individual slices (including SVG slice)
        QString err;
        QStringList sliceFiles;
        QVERIFY2(html::exportSlices(*doc, dir.filePath(QStringLiteral("slices")), &err, &sliceFiles), qPrintable(err));
        QCOMPARE(sliceFiles.size(), 2);
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("slices/LogoSlice.svg"))));
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("slices/BannerSlice.png"))));
        const QString svgText = readText(dir.filePath(QStringLiteral("slices/LogoSlice.svg")));
        QVERIFY(svgText.contains(QStringLiteral("viewBox=\"0 0 200 150\"")));
        QVERIFY(svgText.contains(QStringLiteral("lwSliceClip")));

        // 2. Modern CSS Grid layout + lazy-loading + per-slice SVG in HTML export
        html::Options o;
        o.layout = html::Layout::Grid;
        o.lazyLoad = true;
        const QString htmlPath = dir.filePath(QStringLiteral("grid.html"));
        QStringList written;
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err, &written), qPrintable(err));
        const QString out = readText(htmlPath);
        QVERIFY(out.contains(QStringLiteral("display:grid")));
        QVERIFY(out.contains(QStringLiteral("grid-template-columns:200px 200px")));
        QVERIFY(out.contains(QStringLiteral("grid-template-rows:150px 150px")));
        QVERIFY(out.contains(QStringLiteral("grid-area:1 / 1 / 2 / 2")));
        QVERIFY(out.contains(QStringLiteral("loading=\"lazy\" decoding=\"async\"")));
        QVERIFY(out.contains(QStringLiteral("images/LogoSlice.svg")));
    }

    void retinaAvifAutoFallbackAndBreakpoints() {
        // Test chooseFallbackFormat: transparent -> PNG, low-colour graphic -> PNG, opaque photo -> JPEG
        QImage trans(32, 32, QImage::Format_ARGB32);
        trans.fill(QColor(10, 20, 30, 128));
        QCOMPARE(html::chooseFallbackFormat(trans), Fmt::PNG);

        QImage flat(32, 32, QImage::Format_ARGB32);
        flat.fill(QColor(40, 80, 120, 255));
        QCOMPARE(html::chooseFallbackFormat(flat), Fmt::PNG);

        QImage photo(64, 64, QImage::Format_ARGB32);
        for (int y = 0; y < 64; ++y)
            for (int x = 0; x < 64; ++x)
                photo.setPixel(x, y, qRgba((x * 17 + y * 31) & 255, (x * 43 + y * 11) & 255, (x * 7 + y * 53) & 255, 255));
        QCOMPARE(html::chooseFallbackFormat(photo), Fmt::JPEG);

        // Full HTML export with @2x, @3x, and AVIF + auto fallback
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        html::Options o;
        o.layout = html::Layout::Grid;
        o.retina2x = true;
        o.retina3x = true;
        o.avifWithFallback = true;
        QString err;
        QStringList written;
        const QString htmlPath = dir.filePath(QStringLiteral("retina.html"));
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err, &written), qPrintable(err));
        const QString out = readText(htmlPath);
        QVERIFY(out.contains(QStringLiteral("2x")));
        QVERIFY(out.contains(QStringLiteral("3x")));
        if (ImageIO::available(Fmt::AVIF)) {
            QVERIFY(out.contains(QStringLiteral("<picture>")));
            QVERIFY(out.contains(QStringLiteral("type=\"image/avif\"")));
            QVERIFY(out.contains(QStringLiteral("@2x.avif 2x")));
            QVERIFY(out.contains(QStringLiteral("@3x.avif 3x")));
        }

        // Responsive breakpoints export
        html::Options bo;
        bo.layout = html::Layout::Grid;
        bo.breakpoints = {200, 400, 800};
        bo.sizes = QStringLiteral("(max-width: 600px) 100vw, 50vw");
        bo.avifWithFallback = true;
        const QString bpHtmlPath = dir.filePath(QStringLiteral("resp.html"));
        QStringList bpWritten;
        QVERIFY2(html::exportHtml(*doc, bpHtmlPath, bo, &err, &bpWritten), qPrintable(err));
        const QString bpOut = readText(bpHtmlPath);
        QVERIFY(bpOut.contains(QStringLiteral("200w")));
        QVERIFY(bpOut.contains(QStringLiteral("400w")));
        QVERIFY(bpOut.contains(QStringLiteral("800w")));
        QVERIFY(bpOut.contains(QStringLiteral("sizes=\"(max-width: 600px) 100vw, 50vw\"")));
    }

    void cssSpriteSheetExport() {
        std::unique_ptr<Document> doc(makeRichDoc());
        const int web = doc->ensureWebLayer();
        auto addSlice = [&](const QString &name, const QRectF &r) {
            VObject sl;
            sl.id = doc->newId();
            sl.type = ObjType::Slice;
            sl.name = name;
            sl.rect = r;
            doc->s.frames[0].layers[web].append(sl);
        };
        addSlice(QStringLiteral("icon-home"), QRectF(0, 0, 64, 64));
        addSlice(QStringLiteral("icon-search"), QRectF(80, 0, 48, 48));
        addSlice(QStringLiteral("badge-new"), QRectF(140, 0, 100, 32));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString cssPath = dir.filePath(QStringLiteral("icons.css"));
        cssexport::SpriteOptions o;
        o.format = Fmt::PNG;
        o.padding = 4;
        o.retina2x = true;
        o.classPrefix = QStringLiteral("sp-");
        cssexport::SpriteResult res;
        QString err;
        QVERIFY2(cssexport::exportSpriteSheet(*doc, cssPath, 0, o, &res, &err), qPrintable(err));
        QCOMPARE(res.entries.size(), 3);
        QVERIFY(res.atlasSize.width() > 0 && res.atlasSize.height() > 0);
        // Verify no packed sprites overlap
        for (int i = 0; i < res.entries.size(); ++i) {
            const QRect ri(res.entries[i].dstPos, res.entries[i].srcRect.size());
            QVERIFY(QRect(QPoint(0, 0), res.atlasSize).contains(ri));
            for (int j = i + 1; j < res.entries.size(); ++j) {
                const QRect rj(res.entries[j].dstPos, res.entries[j].srcRect.size());
                QVERIFY(!ri.intersects(rj));
            }
        }
        // Verify 1x and 2x atlas files exist and have exact dimensions
        const QString img1x = dir.filePath(QStringLiteral("icons.png"));
        const QString img2x = dir.filePath(QStringLiteral("icons@2x.png"));
        QVERIFY(QFile::exists(img1x));
        QVERIFY(QFile::exists(img2x));
        QImage i1(img1x), i2(img2x);
        QCOMPARE(i1.size(), res.atlasSize);
        QCOMPARE(i2.size(), res.atlasSize * 2);
        // Verify CSS rules
        const QString css = readText(cssPath);
        QVERIFY(css.contains(QStringLiteral(".sp-icon-home")));
        QVERIFY(css.contains(QStringLiteral(".sp-icon-search")));
        QVERIFY(css.contains(QStringLiteral(".sp-badge-new")));
        QVERIFY(css.contains(QStringLiteral("background-image: url('icons.png')")));
        QVERIFY(css.contains(QStringLiteral("background-position:")));
        QVERIFY(css.contains(QStringLiteral("icons@2x.png")));
        QVERIFY(css.contains(QStringLiteral("min-resolution: 192dpi")));
    }

    void socialSharePresetsAndMetaSnippet() {
        const auto &presets = cssexport::socialPresets();
        QVERIFY(presets.size() >= 3);
        QCOMPARE(presets[0].width, 1200);
        QCOMPARE(presets[0].height, 630);

        // NewDocumentDialog preset selector
        NewDocumentDialog nd(nullptr, false);
        auto *presetCombo = nd.findChild<QComboBox *>(QStringLiteral("newDocPreset"));
        QVERIFY(presetCombo != nullptr);
        QCOMPARE(presetCombo->currentIndex(), 0); // Custom default
        presetCombo->setCurrentIndex(1);          // Open Graph 1200x630
        QCOMPARE(nd.w(), 1200);
        QCOMPARE(nd.h(), 630);
        presetCombo->setCurrentIndex(3);          // Twitter/X Square 1200x1200
        QCOMPARE(nd.w(), 1200);
        QCOMPARE(nd.h(), 1200);

        // Social share image export + meta snippet
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        const QString ogPath = dir.filePath(QStringLiteral("share-og.png"));
        ExportOptions eo;
        eo.format = Fmt::PNG;
        cssexport::SocialMetaOptions meta;
        meta.title = QStringLiteral("LibreWorks Launch");
        meta.description = QStringLiteral("Modern web graphics editor");
        meta.imageUrl = QStringLiteral("https://example.com/share-og.png");
        meta.pageUrl = QStringLiteral("https://example.com/");
        meta.twitterCard = QStringLiteral("summary_large_image");
        QString snippet, err;
        QVERIFY2(cssexport::exportSocialShareImage(*doc, 0, ogPath, 1200, 630, eo, meta, &snippet, &err), qPrintable(err));
        QImage exported(ogPath);
        QCOMPARE(exported.size(), QSize(1200, 630));
        QVERIFY(snippet.contains(QStringLiteral("property=\"og:title\" content=\"LibreWorks Launch\"")));
        QVERIFY(snippet.contains(QStringLiteral("property=\"og:image:width\" content=\"1200\"")));
        QVERIFY(snippet.contains(QStringLiteral("property=\"og:image:height\" content=\"630\"")));
        QVERIFY(snippet.contains(QStringLiteral("name=\"twitter:card\" content=\"summary_large_image\"")));
        QVERIFY(QFile::exists(dir.filePath(QStringLiteral("share-og-meta.html"))));
    }
    // ---------------- LIB audit regressions ----------------
    void inlineSvgGradientIdsAreUnique() {
        Document *doc = Document::createNew(400, 200, Qt::white);
        std::unique_ptr<Document> guard(doc);
        for (int i = 0; i < 2; ++i) {
            VObject path;
            path.type = ObjType::Path;
            path.name = QStringLiteral("Grad%1").arg(i);
            path.points = QPolygonF({QPointF(20 + i * 180, 20), QPointF(160 + i * 180, 30), QPointF(90 + i * 180, 160)});
            path.closed = true;
            path.fillOn = true;
            path.fillKind = FillKind::Linear;
            path.gradient = {{0.0, QColor(Qt::red)}, {1.0, QColor(Qt::blue)}};
            path.gradP0 = QPointF(0, 0.5);
            path.gradP1 = QPointF(1, 0.5);
            path.strokeOn = false;
            doc->addObject(path);
        }
        const QString html = cssexport::canvasToHtml(*doc, 0);
        QCOMPARE(html.count(QStringLiteral("<svg")), 2);
        QRegularExpression re(QStringLiteral("id=\"([^\"]+)\""));
        QStringList ids;
        auto it = re.globalMatch(html);
        while (it.hasNext()) ids << it.next().captured(1);
        QVERIFY(ids.size() >= 2);
        QCOMPARE(QSet<QString>(ids.begin(), ids.end()).size(), ids.size());
        // every url(#...) reference resolves to an id in the same document
        QRegularExpression ur(QStringLiteral("url\\(#([^\\)]+)\\)"));
        auto ui = ur.globalMatch(html);
        int refs = 0;
        while (ui.hasNext()) { ++refs; QVERIFY2(ids.contains(ui.next().captured(1)), "dangling url(#) reference"); }
        QVERIFY(refs >= 2);
    }

    void copyAsCssUsesElementLocalTransform() {
        VObject r;
        r.type = ObjType::Rect;
        r.rect = QRectF(100, 100, 80, 40);
        r.fillOn = true;
        r.strokeOn = false;
        QTransform rot;
        rot.translate(140, 120);
        rot.rotate(30);
        rot.translate(-140, -120);
        r.xform = rot;
        QVERIFY(r.hasXform());
        const QString css = cssexport::cssForObject(r, false);
        QVERIFY2(css.contains(QStringLiteral("transform: matrix(")), qPrintable(css));
        QVERIFY(css.contains(QStringLiteral("transform-origin: 0 0")));
        QRegularExpression re(QStringLiteral("matrix\\(([^\\)]*)\\)"));
        const auto m = re.match(css);
        QVERIFY(m.hasMatch());
        const QStringList v = m.captured(1).split(QLatin1Char(','));
        QCOMPARE(v.size(), 6);
        // pure rotation: no translation, and the linear part is the rotation
        QCOMPARE(v[4].trimmed(), QStringLiteral("0"));
        QCOMPARE(v[5].trimmed(), QStringLiteral("0"));
        QVERIFY(std::abs(v[0].trimmed().toDouble() - std::cos(qDegreesToRadians(30.0))) < 0.01);
        // the local origin stays put: mapping the box top-left through the local matrix gives (0, 0)
        // and the positioned export still places it correctly
        const QString placed = cssexport::cssForObject(r, true);
        QVERIFY(placed.contains(QStringLiteral("transform-origin: 0 0")));
    }

    void cssStrokeAlignmentAndTextStroke() {
        VObject r;
        r.type = ObjType::Rect;
        r.rect = QRectF(0, 0, 50, 50);
        r.fillOn = true;
        r.strokeOn = true;
        r.stroke = QColor(Qt::black);
        r.strokeWidth = 4;
        r.strokeAlign = 2;
        QString css = cssexport::cssForObject(r, true);
        QVERIFY2(css.contains(QStringLiteral("outline: 4px solid #000000")), qPrintable(css));
        QVERIFY(css.contains(QStringLiteral("outline-offset: 0")));
        QVERIFY(!css.contains(QStringLiteral("border: 4px")));
        r.strokeAlign = 1;
        css = cssexport::cssForObject(r, true);
        QVERIFY(css.contains(QStringLiteral("border: 4px solid #000000")));
        QVERIFY(css.contains(QStringLiteral("box-sizing: border-box")));
        r.strokeAlign = 0;
        css = cssexport::cssForObject(r, true);
        QVERIFY(css.contains(QStringLiteral("border: 4px solid #000000")));

        VObject t;
        t.type = ObjType::Text;
        t.rect = QRectF(0, 0, 100, 30);
        t.text = QStringLiteral("Stroke");
        t.fillOn = true;
        t.strokeOn = true;
        t.stroke = QColor(Qt::red);
        t.strokeWidth = 2;
        css = cssexport::cssForObject(t, true);
        QVERIFY2(css.contains(QStringLiteral("-webkit-text-stroke: 2px #ff0000")), qPrintable(css));
    }

    void spritePrefixSanitizedAndRetinaMatchesPerSprite() {
        Document *doc = Document::createNew(300, 120, QColor(250, 250, 240));
        std::unique_ptr<Document> guard(doc);
        VObject a;
        a.type = ObjType::Ellipse;
        a.rect = QRectF(10.3, 8.2, 70.4, 50.6);
        a.fillOn = true;
        a.fill = QColor(Qt::blue);
        a.strokeOn = true;
        a.strokeWidth = 3;
        doc->addObject(a);
        VObject b;
        b.type = ObjType::Rect;
        b.rect = QRectF(120, 20, 150, 80);
        b.fillOn = true;
        b.fill = QColor(Qt::red);
        b.strokeOn = false;
        QTransform rot;
        rot.translate(195, 60);
        rot.rotate(17);
        rot.translate(-195, -60);
        b.xform = rot;
        doc->addObject(b);
        const int web = doc->ensureWebLayer();
        auto addSlice = [&](const QString &name, const QRectF &rct) {
            VObject sl;
            sl.id = doc->newId();
            sl.type = ObjType::Slice;
            sl.name = name;
            sl.rect = rct;
            doc->s.frames[0].layers[web].append(sl);
        };
        addSlice(QStringLiteral("one"), QRectF(0, 0, 100, 70));
        addSlice(QStringLiteral("two"), QRectF(110, 10, 120, 90));
        addSlice(QStringLiteral("three"), QRectF(230, 0, 70, 120));

        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        cssexport::SpriteOptions o;
        o.retina2x = true;
        o.classPrefix = QStringLiteral("My Icons!");
        cssexport::SpriteResult res;
        QString err;
        const QString cssPath = dir.filePath(QStringLiteral("s.css"));
        QVERIFY2(cssexport::exportSpriteSheet(*doc, cssPath, 0, o, &res, &err), qPrintable(err));
        for (const auto &e : res.entries) {
            QVERIFY2(e.className.startsWith(QStringLiteral("my-icons")), qPrintable(e.className));
            QVERIFY2(!e.className.contains(QLatin1Char(' ')) && !e.className.contains(QLatin1Char('!')), qPrintable(e.className));
        }
        QVERIFY(res.css.contains(QStringLiteral(".my-icons")));
        o.classPrefix = QStringLiteral("sp-");
        QVERIFY(cssexport::exportSpriteSheet(*doc, cssPath, 0, o, &res, &err));
        QVERIFY(res.css.contains(QStringLiteral(".sp-one")));

        // Reference: the previous per-sprite 2x rendering
        const QImage atlas = QImage(dir.filePath(QStringLiteral("s@2x.png"))).convertToFormat(QImage::Format_ARGB32);
        int atlasW = res.atlasSize.width(), atlasH = res.atlasSize.height();
        QImage ref(atlasW * 2, atlasH * 2, QImage::Format_ARGB32_Premultiplied);
        ref.fill(Qt::transparent);
        {
            QPainter p(&ref);
            p.setRenderHint(QPainter::Antialiasing, true);
            p.setRenderHint(QPainter::SmoothPixmapTransform, true);
            const QRect clip(0, 0, doc->s.width, doc->s.height);
            for (const auto &e : res.entries) {
                p.save();
                const QRect dst2x(e.dstPos.x() * 2, e.dstPos.y() * 2, e.srcRect.width() * 2, e.srcRect.height() * 2);
                p.setClipRect(dst2x);
                p.fillRect(dst2x, doc->s.canvasColor);
                p.translate(e.dstPos.x() * 2, e.dstPos.y() * 2);
                p.scale(2.0, 2.0);
                p.translate(-e.srcRect.left(), -e.srcRect.top());
                const Frame &fr = doc->s.frames[0];
                for (int li = 0; li < doc->s.layers.size() && li < fr.layers.size(); ++li) {
                    if (!doc->s.layers[li].visible || doc->s.layers[li].web) continue;
                    for (const VObject &obj : fr.layers[li]) render::drawObject(p, obj, clip);
                }
                p.restore();
            }
        }
        QCOMPARE(atlas.size(), ref.size());
        QVERIFY2(atlas == ref.convertToFormat(QImage::Format_ARGB32), "@2x sprite atlas differs from per-sprite rendering");
    }

    void duplicateBreakpointWidthsDeduplicated() {
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        html::Options o;
        o.breakpoints = {400, 401, 800};   // 400 and 401 both give full-size slices for the 400px canvas regions
        const QString htmlPath = dir.filePath(QStringLiteral("dup.html"));
        QString err;
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err), qPrintable(err));
        const QString html = readText(htmlPath);
        QRegularExpression re(QStringLiteral("srcset=\"([^\"]*)\""));
        auto it = re.globalMatch(html);
        int sets = 0;
        while (it.hasNext()) {
            ++sets;
            QStringList ws;
            for (const QString &cand : it.next().captured(1).split(QLatin1Char(','))) {
                const QStringList parts = cand.trimmed().split(QLatin1Char(' '));
                QVERIFY(!ws.contains(parts.last()));
                ws << parts.last();
            }
        }
        QVERIFY(sets > 0);
    }

    void retinaSlicesMatchPerSliceRendering() {
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        html::Options o;
        o.retina2x = true;
        o.retina3x = true;
        o.imagesDir.clear();
        const QString htmlPath = dir.filePath(QStringLiteral("ret.html"));
        QString err;
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err), qPrintable(err));
        const html::Plan p = html::plan(*doc, QStringLiteral("ret"));
        QVERIFY(!p.regions.isEmpty());
        for (int sc : {2, 3}) {
            for (const html::Region &g : p.regions) {
                const QString f = dir.filePath(QStringLiteral("%1@%2x.png")).arg(g.name).arg(sc);
                if (!QFile::exists(f)) continue;
                QImage got(f);
                QImage ref(g.rect.width() * sc, g.rect.height() * sc, QImage::Format_ARGB32_Premultiplied);
                ref.fill(doc->s.canvasColor);
                {
                    QPainter pt(&ref);
                    pt.setRenderHint(QPainter::Antialiasing, true);
                    pt.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    pt.scale(sc, sc);
                    pt.translate(-g.rect.left(), -g.rect.top());
                    const QRect clip(0, 0, doc->s.width, doc->s.height);
                    const Frame &fr = doc->s.frames[0];
                    for (int li = 0; li < doc->s.layers.size() && li < fr.layers.size(); ++li) {
                        if (!doc->s.layers[li].visible || doc->s.layers[li].web) continue;
                        for (const VObject &obj : fr.layers[li]) render::drawObject(pt, obj, clip);
                    }
                }
                QCOMPARE(got.size(), ref.size());
                QVERIFY2(got.convertToFormat(QImage::Format_ARGB32) == ref.convertToFormat(QImage::Format_ARGB32),
                         qPrintable(QStringLiteral("%1 differs").arg(f)));
            }
        }
    }

    void breakpointSlicesMatchPerSliceRendering() {
        std::unique_ptr<Document> doc(makeRichDoc());
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        html::Options o;
        o.breakpoints = {250, 333, 400};
        o.imagesDir.clear();
        const QString htmlPath = dir.filePath(QStringLiteral("bp.html"));
        QString err;
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err), qPrintable(err));
        const html::Plan p = html::plan(*doc, QStringLiteral("bp"));
        int checked = 0;
        for (const html::Region &g : p.regions) {
            for (int bp : {250, 333}) {
                const int rw = qMax(1, qRound(double(g.rect.width()) * bp / double(doc->s.width)));
                const int rh = qMax(1, qRound(double(g.rect.height()) * bp / double(doc->s.width)));
                if (rw == g.rect.width() && rh == g.rect.height()) continue;
                const QString f = dir.filePath(QStringLiteral("%1-%2w.png")).arg(g.name).arg(rw);
                if (!QFile::exists(f)) continue;
                QImage got(f);
                QImage ref(rw, rh, QImage::Format_ARGB32_Premultiplied);
                ref.fill(doc->s.canvasColor);
                {
                    QPainter pt(&ref);
                    pt.setRenderHint(QPainter::Antialiasing, true);
                    pt.setRenderHint(QPainter::SmoothPixmapTransform, true);
                    pt.scale(double(rw) / g.rect.width(), double(rh) / g.rect.height());
                    pt.translate(-g.rect.left(), -g.rect.top());
                    const QRect clip(0, 0, doc->s.width, doc->s.height);
                    const Frame &fr = doc->s.frames[0];
                    for (int li = 0; li < doc->s.layers.size() && li < fr.layers.size(); ++li) {
                        if (!doc->s.layers[li].visible || doc->s.layers[li].web) continue;
                        for (const VObject &obj : fr.layers[li]) render::drawObject(pt, obj, clip);
                    }
                }
                QCOMPARE(got.size(), ref.size());
                QVERIFY2(got.convertToFormat(QImage::Format_ARGB32) == ref.convertToFormat(QImage::Format_ARGB32),
                         qPrintable(QStringLiteral("%1 differs").arg(f)));
                ++checked;
            }
        }
        QVERIFY(checked > 0);
    }

    void rolloverScriptHandlesSrcsetAndPicture() {
        std::unique_ptr<Document> doc(makeRichDoc());
        doc->addFrame(true);
        const int web = doc->ensureWebLayer();
        VObject sl;
        sl.id = doc->newId();
        sl.type = ObjType::Slice;
        sl.name = QStringLiteral("Roll");
        sl.rect = QRectF(0, 0, 200, 150);
        sl.behavior = WebBehavior::SimpleRollover;
        doc->s.frames[0].layers[web].append(sl);
        QTemporaryDir dir;
        QVERIFY(dir.isValid());
        html::Options o;
        o.retina2x = true;
        o.avifWithFallback = true;
        o.imagesDir.clear();
        const QString htmlPath = dir.filePath(QStringLiteral("roll.html"));
        QString err;
        QVERIFY2(html::exportHtml(*doc, htmlPath, o, &err), qPrintable(err));
        const QString html = readText(htmlPath);
        QVERIFY(html.contains(QStringLiteral("lwSwap(")));
        QVERIFY(html.contains(QStringLiteral("srcset")));
        QVERIFY(html.contains(QStringLiteral("function lwSources")));
        QVERIFY(html.contains(QStringLiteral("removeAttribute('srcset')")));

        if (!QFile::exists(QStringLiteral("/usr/bin/google-chrome"))) QSKIP("chrome not available");
        // Drive the swap in a real DOM and check srcset / <source> handling.
        const QString js = QStringLiteral(
            "<script>window.addEventListener('load',function(){var i=document.querySelector('img[id^=lw_]');var r=[];"
            "var hadSet=i.hasAttribute('srcset');var srcs=lwSources(i);var hadSrc=srcs.length;var s0=srcs.length?srcs[0].getAttribute('srcset'):'';"
            "var up=i.getAttribute('src');lwSwap(i.id,'hover.png');"
            "r.push(i.getAttribute('src')=='hover.png');r.push(!i.hasAttribute('srcset'));"
            "for(var k=0;k<srcs.length;k++)r.push(!srcs[k].hasAttribute('srcset'));"
            "lwRestore(i.id);r.push(i.getAttribute('src')==up);r.push(i.hasAttribute('srcset')==hadSet);"
            "for(var k2=0;k2<srcs.length;k2++)r.push(srcs[k2].getAttribute('srcset')==s0);"
            "document.title='R:'+hadSet+':'+hadSrc+':'+r.join(',');});</" "script>");
        QString page = html;
        page.replace(QStringLiteral("</body>"), js + QStringLiteral("</body>"));
        const QString p2 = dir.filePath(QStringLiteral("roll-test.html"));
        QFile f(p2);
        QVERIFY(f.open(QIODevice::WriteOnly));
        f.write(page.toUtf8());
        f.close();
        QProcess proc;
        proc.start(QStringLiteral("/usr/bin/google-chrome"),
                   {QStringLiteral("--headless=new"), QStringLiteral("--no-sandbox"), QStringLiteral("--disable-gpu"),
                    QStringLiteral("--virtual-time-budget=3000"), QStringLiteral("--dump-dom"), QUrl::fromLocalFile(p2).toString()});
        QVERIFY(proc.waitForFinished(60000));
        const QString dom = QString::fromUtf8(proc.readAllStandardOutput());
        const auto m = QRegularExpression(QStringLiteral("<title>(R:[^<]*)</title>")).match(dom);
        QVERIFY2(m.hasMatch(), qPrintable(dom.left(500)));
        const QStringList parts = m.captured(1).split(QLatin1Char(':'));
        QCOMPARE(parts[1], QStringLiteral("true"));
        if (ImageIO::available(Fmt::AVIF)) QVERIFY(parts[2].toInt() >= 1);
        QVERIFY2(!parts[3].contains(QStringLiteral("false")), qPrintable(m.captured(1)));
    }

    void fixedWidthPlainTextWrapsAtWordsOnly() {
        VObject t;
        t.type = ObjType::Text;
        t.text = QStringLiteral("Supercalifragilistic word");
        t.fontSize = 16;
        t.textFixedWidth = true;
        t.rect = QRectF(0, 0, 60, 200);
        const textlayout::Layout plain = textlayout::build(t);
        int lines = 0;
        for (const auto &pl : plain.paras) lines += pl.layout->lineCount();
        // old word-boundary wrapping: the long word stays on one line (overflows), "word" wraps
        QCOMPARE(lines, 2);
        QCOMPARE(plain.paras[0].layout->lineAt(0).textLength(), QStringLiteral("Supercalifragilistic ").size());

        TextRun run;
        run.start = 0;
        run.length = 5;
        run.bold = 1;
        t.textRuns << run;
        const textlayout::Layout rich = textlayout::build(t);
        int rl = 0;
        for (const auto &pl : rich.paras) rl += pl.layout->lineCount();
        QVERIFY(rl > 2);   // rich text still breaks the long word
    }

    void perRunBaselineShiftInSelectionAndHitTest() {
        VObject t;
        t.type = ObjType::Text;
        t.text = QStringLiteral("abcdef");
        t.fontSize = 20;
        t.rect = QRectF(0, 0, 400, 60);
        TextRun run;
        run.start = 3;
        run.length = 3;
        run.hasBaselineShift = true;
        run.baselineShift = 25;
        t.textRuns << run;
        const textlayout::Layout lay = textlayout::build(t);
        const QVector<QRectF> sel = lay.selectionRects(0, 6);
        QCOMPARE(sel.size(), 2);
        QVERIFY(std::abs((sel[0].top() - sel[1].top()) - 25.0) < 0.01);
        const QRectF c0 = lay.caretRect(t, 1);
        const QRectF c1 = lay.caretRect(t, 5);
        QVERIFY(std::abs(sel[0].top() - c0.top()) < 0.01);
        QVERIFY(std::abs(sel[1].top() - c1.top()) < 0.01);
        // hit inside the shifted run's band returns a position in that run
        const QRectF sr = sel[1];
        const int hit = lay.hitTest(QPointF(sr.center().x(), sr.center().y()));
        QVERIFY2(hit >= 3 && hit <= 6, qPrintable(QString::number(hit)));
        const QRectF s0 = sel[0];
        const int hit0 = lay.hitTest(QPointF(s0.center().x(), s0.center().y()));
        QVERIFY2(hit0 >= 0 && hit0 <= 3, qPrintable(QString::number(hit0)));
    }

    void editTextDialogKeepsRunAlignment() {
        qApp->setProperty("lw_testing", true);
        MainWindow w;
        Document *doc = Document::createNew(300, 200, Qt::white);
        w.addDocument(doc);
        VObject t;
        t.type = ObjType::Text;
        t.text = QStringLiteral("abcdef");
        t.textOrientation = 1;
        t.rect = QRectF(10, 10, 40, 120);
        t.fillOn = true;
        TextRun run;
        run.start = 4;
        run.length = 2;   // "ef" bold
        run.bold = 1;
        t.textRuns << run;
        doc->addObject(t);
        const quint64 id = doc->s.frames[0].layers[0].last().id;
        Canvas *c = w.findChild<Canvas *>();
        QVERIFY(c);
        auto answer = [](const QString &text, bool accept) {
            QTimer::singleShot(30, [text, accept] {
                for (QWidget *wd : QApplication::topLevelWidgets())
                    if (auto *dlg = qobject_cast<QInputDialog *>(wd); dlg && dlg->isVisible()) {
                        dlg->setTextValue(text);
                        if (accept) dlg->accept(); else dlg->reject();
                        return;
                    }
            });
        };
        answer(QStringLiteral("abXXcdef"), true);   // insert in the middle
        c->editText(doc->find(id));
        VObject *o = doc->find(id);
        QCOMPARE(o->text, QStringLiteral("abXXcdef"));
        QCOMPARE(textruns::styleAt(*o, 6).bold, true);
        QCOMPARE(textruns::styleAt(*o, 7).bold, true);
        QCOMPARE(textruns::styleAt(*o, 5).bold, false);
        QCOMPARE(textruns::styleAt(*o, 2).bold, false);

        answer(QStringLiteral("abXef"), true);   // delete in the middle
        c->editText(doc->find(id));
        o = doc->find(id);
        QCOMPARE(o->text, QStringLiteral("abXef"));
        QCOMPARE(textruns::styleAt(*o, 3).bold, true);
        QCOMPARE(textruns::styleAt(*o, 4).bold, true);
        QCOMPARE(textruns::styleAt(*o, 2).bold, false);
    }

    void newVerticalTextUsesDialogAndCancelRemovesIt() {
        MainWindow w;
        w.show();
        Document *d = Document::createNew(200, 160, Qt::white);
        DocumentView *v = w.addDocument(d);
        Canvas *c = v->canvas();
        appState().textOrientation = 1;
        appState().setTool(Tool::Text);
        bool sawDialog = false;
        QTimer::singleShot(30, [&] {
            for (QWidget *wd : QApplication::topLevelWidgets())
                if (auto *dlg = qobject_cast<QInputDialog *>(wd); dlg && dlg->isVisible()) { sawDialog = true; dlg->reject(); return; }
        });
        const QPointF vp = c->toView(QPointF(40, 40));
        QMouseEvent ev(QEvent::MouseButtonPress, vp, c->mapToGlobal(vp.toPoint()), Qt::LeftButton, Qt::LeftButton, Qt::NoModifier);
        QApplication::sendEvent(c, &ev);
        QMouseEvent ev2(QEvent::MouseButtonRelease, vp, c->mapToGlobal(vp.toPoint()), Qt::LeftButton, Qt::NoButton, Qt::NoModifier);
        QApplication::sendEvent(c, &ev2);
        appState().textOrientation = 0;
        QVERIFY(sawDialog);
        QVERIFY(!c->isTextEditing());
        for (const VObject &o : d->s.frames[0].layers[0]) QVERIFY(o.type != ObjType::Text);
    }

};

QTEST_MAIN(WebExportTest)
#include "web_export_test.moc"
