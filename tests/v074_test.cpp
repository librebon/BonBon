// Auto Shape quarter turns / flips keep their orientation, moving an object with Live Effects
// reuses its cached render, and partial repaints keep the transparency checkerboard.
#include "core/Document.h"
#include "core/Effects.h"
#include "core/AutoShape.h"
#include "core/Transform.h"
#include "core/Render.h"
#include "ui/AppState.h"
#include "ui/Canvas.h"
#include "ui/DocumentView.h"
#include "ui/MainWindow.h"
#include <QAction>
#include <QContextMenuEvent>
#include <QMenu>
#include <QPainterPath>
#include <QApplication>
#include <QtTest>
#include <cmath>
#include <memory>

static void drain() {
    for (int i = 0; i < 6; ++i) {
        QCoreApplication::sendPostedEvents(nullptr, 0);
        QCoreApplication::processEvents();
    }
}

static int diffCount(const QImage &a, const QImage &b) {
    if (a.size() != b.size()) return -1;
    int n = 0;
    for (int y = 0; y < a.height(); ++y)
        for (int x = 0; x < a.width(); ++x)
            if (a.pixel(x, y) != b.pixel(x, y)) ++n;
    return n;
}

class V074Test : public QObject {
    Q_OBJECT
    std::unique_ptr<MainWindow> w;

    quint64 addArrow(Document *d) {
        VObject o;
        o.type = ObjType::AutoShape;
        autoshape::init(o, "arrow");
        o.rect = QRectF(60, 110, 160, 60);
        o.fillOn = true;
        o.fill = Qt::black;
        o.id = d->newId();
        d->addObject(o, 0, false);
        return o.id;
    }
    static int strongDiff(const QImage &img, const QImage &exp) {
        int n = 0;
        for (int y = 0; y < img.height(); ++y)
            for (int x = 0; x < img.width(); ++x)
                if ((qGray(img.pixel(x, y)) < 128) != (qGray(exp.pixel(x, y)) < 128)) ++n;
        return n;
    }
    static QImage transformed(const QImage &src, const QTransform &t) {
        QImage out(src.size(), QImage::Format_ARGB32_Premultiplied);
        out.fill(Qt::white);
        QPainter q(&out);
        q.setTransform(t);
        q.drawImage(0, 0, src);
        return out;
    }

private slots:
    void initTestCase() {
        QCoreApplication::instance()->setProperty("lw_testing", true);
        w = std::make_unique<MainWindow>();
        w->resize(1100, 850);
        w->show();
        drain();
    }
    void cleanupTestCase() { w.reset(); }

    void autoShapeMenuTransforms_data() {
        QTest::addColumn<QString>("action");
        QTest::addColumn<int>("kind");
        QTest::newRow("rot180") << QStringLiteral("modify.rot180") << 0;
        QTest::newRow("rot90cw") << QStringLiteral("modify.rot90cw") << 1;
        QTest::newRow("rot90ccw") << QStringLiteral("modify.rot90ccw") << 2;
        QTest::newRow("flipH") << QStringLiteral("modify.fliph") << 3;
        QTest::newRow("flipV") << QStringLiteral("modify.flipv") << 4;
    }
    void autoShapeMenuTransforms() {
        QFETCH(QString, action);
        QFETCH(int, kind);
        Document *d = Document::createNew(300, 300, Qt::white);
        w->addDocument(d);
        drain();
        const quint64 id = addArrow(d);
        d->selectOnly(id);
        drain();
        const QImage before = d->render(0, true);
        const QPointF c = d->find(id)->bounds().center();
        const QTransform ops[] = {QTransform(-1, 0, 0, -1, 0, 0), QTransform(0, 1, -1, 0, 0, 0), QTransform(0, -1, 1, 0, 0, 0),
                                  QTransform(-1, 0, 0, 1, 0, 0), QTransform(1, 0, 0, -1, 0, 0)};
        const QTransform t = QTransform::fromTranslate(-c.x(), -c.y()) * ops[kind] * QTransform::fromTranslate(c.x(), c.y());
        QAction *a = w->findChild<QAction *>(action);
        QVERIFY2(a, qPrintable(action));
        a->trigger();
        drain();
        const QImage after = d->render(0, true);
        const int sd = strongDiff(after, transformed(before, t));
        QVERIFY2(sd < 150, qPrintable(QStringLiteral("%1 diff %2").arg(action).arg(sd)));
        QCOMPARE(d->find(id)->type, ObjType::AutoShape);
        QVERIFY(!autoshape::handles(*d->find(id)).isEmpty());
    }

    void autoShapeQuarterTurns() {
        for (double deg : {90.0, 180.0, 270.0, -90.0, 45.0}) {
            Document *d = Document::createNew(300, 300, Qt::white);
            DocumentView *v = w->addDocument(d);
            drain();
            Canvas *cv = v->canvas();
            const quint64 id = addArrow(d);
            d->selectOnly(id);
            appState().setTool(Tool::Scale);
            drain();
            const QImage before = d->render(0, true);
            QVERIFY(cv->transformActive());
            const QPointF c = cv->transformCentre();
            QVERIFY(cv->rotateSelection(deg));
            drain();
            const QImage after = d->render(0, true);
            const int sd = strongDiff(after, transformed(before, xf::rotationAbout(c, deg)));
            QVERIFY2(sd < 60, qPrintable(QStringLiteral("rotate %1 diff %2").arg(deg).arg(sd)));
            QCOMPARE(d->find(id)->type, ObjType::AutoShape);
        }
        appState().setTool(Tool::Pointer);
    }

    void autoShapeShiftRotateDrag() {
        Document *d = Document::createNew(300, 300, Qt::white);
        DocumentView *v = w->addDocument(d);
        drain();
        Canvas *cv = v->canvas();
        cv->setZoom(1, QPointF(cv->width() / 2.0, cv->height() / 2.0));
        const quint64 id = addArrow(d);
        d->selectOnly(id);
        appState().setTool(Tool::Scale);
        drain();
        cv->repaint();
        QVERIFY(cv->transformActive());
        const QImage before = d->render(0, true);
        const QPointF c = cv->transformCentre();
        const QPointF corner = cv->transformQuad()[1];
        const QPointF dir = (corner - c) / QLineF(c, corner).length();
        const QPointF out = corner + dir * 12.0;
        const double r = QLineF(c, out).length();
        const double a0 = std::atan2(out.y() - c.y(), out.x() - c.x());
        auto vp = [&](QPointF p) { return cv->toView(p).toPoint(); };
        QTest::mouseMove(cv, vp(out));
        QTest::mousePress(cv, Qt::LeftButton, Qt::ShiftModifier, vp(out));
        for (int k = 1; k <= 6; ++k) {
            const double a = a0 + qDegreesToRadians(90.0) * k / 6.0;
            QTest::mouseMove(cv, vp(c + QPointF(std::cos(a), std::sin(a)) * r), Qt::ShiftModifier);
        }
        const double aEnd = a0 + qDegreesToRadians(90.0);
        QTest::mouseRelease(cv, Qt::LeftButton, Qt::ShiftModifier, vp(c + QPointF(std::cos(aEnd), std::sin(aEnd)) * r));
        drain();
        const double ang = cv->transformAngle();
        const QImage after = d->render(0, true);
        qInfo("shift rotate angle %f", ang);
        QVERIFY2(qAbs(ang) > 1.0, "rotate drag did not rotate");
        const int sd = strongDiff(after, transformed(before, xf::rotationAbout(c, ang)));
        QVERIFY2(sd < 80, qPrintable(QStringLiteral("angle %1 diff %2").arg(ang).arg(sd)));
        QCOMPARE(d->find(id)->type, ObjType::AutoShape);
        appState().setTool(Tool::Pointer);
    }

    void moveReusesEffectCache() {
        Document *d = Document::createNew(1200, 900, Qt::transparent);
        DocumentView *v = w->addDocument(d);
        drain();
        Canvas *cv = v->canvas();
        cv->setZoom(0.5, QPointF(cv->width() / 2.0, cv->height() / 2.0));
        VObject o;
        o.type = ObjType::Bitmap;
        o.rect = QRectF(100, 100, 800, 600);
        QImage im(800, 600, QImage::Format_ARGB32_Premultiplied);
        im.fill(QColor(200, 30, 30, 180));
        o.image = im;
        o.effects << LiveEffect::make(EffectType::DropShadow) << LiveEffect::make(EffectType::GaussianBlur);
        o.id = d->newId();
        d->addObject(o, 0, false);
        d->resetHistory();
        appState().setTool(Tool::Pointer);
        d->selectOnly(o.id);
        drain();
        cv->repaint();
        auto vp = [&](QPointF p) { return cv->toView(p).toPoint(); };
        const QPointF a(500, 400);
        QTest::mouseMove(cv, vp(a));
        QTest::mousePress(cv, Qt::LeftButton, Qt::NoModifier, vp(a));
        const qint64 h0 = render::objectVisualCacheHits(), m0 = render::objectVisualCacheMisses();
        for (int k = 1; k <= 12; ++k) {
            QTest::mouseMove(cv, vp(a + QPointF(2.0 * k, 2.0 * k)));
            cv->repaint();
            QCOMPARE(diffCount(cv->renderedFrame(), d->render(d->curFrame, true)), 0);
        }
        const qint64 hits = render::objectVisualCacheHits() - h0, misses = render::objectVisualCacheMisses() - m0;
        QVERIFY2(hits >= 10, qPrintable(QStringLiteral("hits %1 misses %2").arg(hits).arg(misses)));
        QVERIFY2(misses <= 1, qPrintable(QStringLiteral("hits %1 misses %2").arg(hits).arg(misses)));
        QTest::mouseRelease(cv, Qt::LeftButton, Qt::NoModifier, vp(a + QPointF(24, 24)));
        drain();
        QCOMPARE(diffCount(cv->renderedFrame(), d->render(d->curFrame, true)), 0);
        d->find(o.id)->effects[1].softness += 3;
        d->notifyChanged();
        cv->repaint();
        QCOMPARE(diffCount(cv->renderedFrame(), d->render(d->curFrame, true)), 0);
        d->find(o.id)->moveBy(QPointF(0.5, 0.25));
        d->notifyChanged();
        cv->repaint();
        QCOMPARE(diffCount(cv->renderedFrame(), d->render(d->curFrame, true)), 0);
    }

    void canvasContextMenuFitSelection() {
        Document *d = Document::createNew(1000, 800, Qt::white);
        DocumentView *v = w->addDocument(d);
        drain();
        Canvas *cv = v->canvas();
        appState().setTool(Tool::Pointer);
        auto addRect = [&](QRectF r) {
            VObject o;
            o.type = ObjType::Rect;
            o.rect = r;
            o.fillOn = true;
            o.fill = Qt::blue;
            o.strokeOn = false;
            o.id = d->newId();
            d->addObject(o, 0, false);
            return o.id;
        };
        const quint64 a = addRect(QRectF(100, 100, 40, 30));
        const quint64 b = addRect(QRectF(180, 140, 40, 30));
        const quint64 c = addRect(QRectF(240, 180, 40, 30));
        d->clearSelection();
        v->fit();
        drain();

        QAction *fit = w->action(QStringLiteral("view.fitsel"));
        QVERIFY(fit);
        auto hasFit = [&](QMenu *m) {
            for (QAction *act : m->actions()) {
                QString text = act->text();
                text.remove(QLatin1Char('&'));
                if (act == fit || text == QStringLiteral("Fit Selection")) return true;
            }
            return false;
        };
        auto rclick = [&](QPointF doc) -> QMenu * {
            if (QMenu *old = w->lastContextMenu()) old->close();
            const QPoint vp = cv->toView(doc).toPoint();
            QContextMenuEvent ev(QContextMenuEvent::Mouse, vp, cv->mapToGlobal(vp));
            QApplication::sendEvent(cv, &ev);
            QCoreApplication::processEvents();
            return w->lastContextMenu();
        };

        // no objects selected
        QMenu *m = rclick(QPointF(900, 700));
        QVERIFY(m);
        QVERIFY(d->selection.isEmpty());
        QVERIFY(!hasFit(m));
        m->close();

        // a pixel selection alone is not multiple objects
        QPainterPath pp;
        pp.addRect(600, 500, 50, 40);
        d->combinePixelSelection(pp, Qt::NoModifier);
        m = w->buildCanvasContextMenu(d);
        QVERIFY(d->selection.isEmpty());
        QVERIFY(!hasFit(m));
        d->clearPixelSelection();

        // one object selected
        d->selectOnly(a);
        m = rclick(QPointF(120, 115));
        QVERIFY(m);
        QCOMPARE(d->selection, QSet<quint64>({a}));
        QVERIFY(!hasFit(m));
        m->close();

        // two and three objects: the shared Fit Selection action fits all of them
        QSignalSpy triggered(fit, &QAction::triggered);
        const QList<QSet<quint64>> selections = {{a, b}, {a, b, c}};
        for (const QSet<quint64> &selection : selections) {
            v->fit();
            drain();
            d->setSelection(selection);
            m = rclick(QPointF(120, 115));
            QVERIFY(m);
            QCOMPARE(d->selection, selection);
            QVERIFY(hasFit(m));
            QCOMPARE(m->actions().count(fit), 1);
            QVERIFY(fit->isEnabled());

            const double before = cv->zoom();
            v->fitSelection();
            const double expectedZoom = cv->zoom();
            const QPointF expectedCenter = cv->docCenter();
            v->fit();
            QCOMPARE(cv->zoom(), before);

            const int count = int(triggered.count());
            fit->trigger();
            drain();
            QCOMPARE(int(triggered.count()), count + 1);
            QVERIFY(cv->zoom() > before);
            QCOMPARE(cv->zoom(), expectedZoom);
            QVERIFY(QLineF(cv->docCenter(), expectedCenter).length() < 1.0);
            QVERIFY(QLineF(cv->docCenter(), d->selectionBounds().center()).length() < 1.0);
            QCOMPARE(d->selection, selection);
            m->close();
        }

        // right clicking empty canvas clears the selection and removes the entry
        v->fit();
        m = rclick(QPointF(900, 700));
        QVERIFY(m);
        QVERIFY(d->selection.isEmpty());
        QVERIFY(!hasFit(m));
        m->close();
    }

    void transparentCanvasCheckerboardDuringDrag() {
        Document *d = Document::createNew(400, 300, Qt::transparent);
        DocumentView *v = w->addDocument(d);
        drain();
        Canvas *cv = v->canvas();
        cv->setZoom(1, QPointF(cv->width() / 2.0, cv->height() / 2.0));
        VObject o;
        o.type = ObjType::Bitmap;
        o.rect = QRectF(150, 100, 120, 90);
        QImage im(120, 90, QImage::Format_ARGB32_Premultiplied);
        im.fill(QColor(200, 30, 30));
        o.image = im;
        o.id = d->newId();
        d->addObject(o, 0, false);
        d->resetHistory();
        appState().setTool(Tool::Pointer);
        d->selectOnly(o.id);
        drain();
        cv->repaint();
        auto vp = [&](QPointF p) { return cv->toView(p).toPoint(); };
        const QPointF a(200, 140);
        QTest::mouseMove(cv, vp(a));
        QTest::mousePress(cv, Qt::LeftButton, Qt::NoModifier, vp(a));
        QImage during;
        for (int k = 1; k <= 8; ++k) {
            QTest::mouseMove(cv, vp(a + QPointF(-20.0 * k, 5.0 * k)));
            cv->repaint();
            during = cv->grab().toImage();
        }
        QTest::mouseRelease(cv, Qt::LeftButton, Qt::NoModifier, vp(a + QPointF(-160, 40)));
        drain();
        cv->repaint();
        const QImage after = cv->grab().toImage();
        QCOMPARE(diffCount(during, after), 0);
        const QPointF tl = cv->toView(QPointF(0, 0));
        int grey = 0;
        for (int y = int(tl.y()) + 1; y < int(tl.y()) + 8; ++y)
            for (int x = int(tl.x()) + 1; x < during.width() - 1; ++x)
                if (during.pixel(x, y) == qRgb(0xCC, 0xCC, 0xCC)) ++grey;
        QVERIFY2(grey > 50, qPrintable(QStringLiteral("grey %1").arg(grey)));
    }
};

QTEST_MAIN(V074Test)
#include "v074_test.moc"
