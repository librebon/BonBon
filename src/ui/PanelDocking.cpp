#include "PanelDocking.h"
#include "Panels.h"
#include "DragReorder.h"
#include <QAbstractScrollArea>
#include <QApplication>
#include <QDockWidget>
#include <QGuiApplication>
#include <QKeyEvent>
#include <QLabel>
#include <QMainWindow>
#include <QMenu>
#include <QPixmap>
#include <QRegularExpression>
#include <QScreen>
#include <QScrollBar>
#include <QSettings>
#include <QStyle>
#include <climits>

namespace {
QStringList titlesOf(const PanelStack *s) {
    QStringList out;
    if (s) for (const CollapsiblePanel *cp : s->panels()) out << cp->title();
    return out;
}
QDockWidget *dockAncestor(QWidget *w) {
    for (; w; w = w->parentWidget())
        if (auto *d = qobject_cast<QDockWidget *>(w)) return d;
    return nullptr;
}
}

PanelDockManager::PanelDockManager(QMainWindow *mw, PanelStack *mainStack, QDockWidget *mainDock)
    : QObject(mw), m_mw(mw), m_main(mainStack), m_mainDock(mainDock) {
    m_main->setManager(this);
    m_defaultOrder = titlesOf(m_main);
}

QList<PanelStack *> PanelDockManager::groupStacks() const {
    QList<PanelStack *> out;
    for (const Group &g : m_groups)
        if (g.stack && g.dock) out << g.stack;
    return out;
}

QList<PanelStack *> PanelDockManager::stacks() const {
    QList<PanelStack *> out;
    out << m_main;
    out << groupStacks();
    return out;
}

PanelStack *PanelDockManager::stackOf(const CollapsiblePanel *cp) const {
    if (!cp) return nullptr;
    for (PanelStack *s : stacks())
        if (s->indexOf(const_cast<CollapsiblePanel *>(cp)) >= 0) return s;
    return nullptr;
}

QDockWidget *PanelDockManager::dockOf(const PanelStack *s) const {
    if (!s) return nullptr;
    if (s == m_main) return m_mainDock;
    for (const Group &g : m_groups)
        if (g.stack == s) return g.dock;
    return nullptr;
}

QList<CollapsiblePanel *> PanelDockManager::allPanels() const {
    QList<CollapsiblePanel *> out;
    for (PanelStack *s : stacks()) out << s->panels();
    return out;
}

CollapsiblePanel *PanelDockManager::panel(const QString &title) const {
    for (CollapsiblePanel *cp : allPanels())
        if (cp->title() == title) return cp;
    return nullptr;
}

QWidget *PanelDockManager::hitArea(PanelStack *s) const {
    for (QWidget *w = s ? s->parentWidget() : nullptr; w; w = w->parentWidget())
        if (auto *sa = qobject_cast<QAbstractScrollArea *>(w)) return sa->viewport();
    return s;
}

PanelDockManager::Target PanelDockManager::targetAt(const QPoint &g, const CollapsiblePanel *dragged) const {
    Target t;
    PanelStack *own = dragged ? stackOf(dragged) : nullptr;
    auto usable = [&](PanelStack *s) {
        QWidget *area = hitArea(s);
        if (!area || !area->isVisible() || !s->window()->isVisible()) return false;
        // a group that holds only the dragged panel is moved by the drop, it does not catch it
        if (s == own && s != m_main && s->panels().size() == 1) return false;
        return true;
    };
    auto slot = [&](PanelStack *s) {
        t.kind = TargetKind::Stack;
        t.stack = s;
        t.index = s->insertionIndexAt(s->mapFromGlobal(g).y());
        return t;
    };
    // 1) floating stacks are windows above the main window: the whole window catches the drop
    for (PanelStack *s : stacks()) {
        QDockWidget *d = dockOf(s);
        if (!d || !d->isFloating() || !usable(s)) continue;
        if (d->frameGeometry().contains(g)) return slot(s);
    }
    // 2) docked stacks: the viewport plus a generous margin (no dead zone along the dock
    //    edges or over its title bar); the nearest one wins
    PanelStack *best = nullptr;
    int bestDist = INT_MAX;
    for (PanelStack *s : stacks()) {
        QDockWidget *d = dockOf(s);
        if ((d && d->isFloating()) || !usable(s)) continue;
        QWidget *area = hitArea(s);
        const QRect r(area->mapToGlobal(QPoint(0, 0)), area->size());
        if (!r.adjusted(-kHitMargin, -kHitMargin, kHitMargin, kHitMargin).contains(g)) continue;
        const int dx = g.x() < r.left() ? r.left() - g.x() : (g.x() > r.right() ? g.x() - r.right() : 0);
        const int dy = g.y() < r.top() ? r.top() - g.y() : (g.y() > r.bottom() ? g.y() - r.bottom() : 0);
        if (dx + dy < bestDist) { best = s; bestDist = dx + dy; }
    }
    if (best) return slot(best);
    // 3) a band along the canvas' left / right edge: a new column in that dock area
    if (m_mw->isVisible()) {
        if (QWidget *c = m_mw->centralWidget()) {
            const QRect cr(c->mapToGlobal(QPoint(0, 0)), c->size());
            if (cr.contains(g)) {
                if (g.x() < cr.left() + kEdgeZone) { t.kind = TargetKind::LeftEdge; return t; }
                if (g.x() > cr.right() - kEdgeZone) { t.kind = TargetKind::RightEdge; return t; }
            }
        }
    }
    // 4) anywhere else: float
    t.kind = TargetKind::Float;
    return t;
}

QWidget *PanelDockManager::ghost() const { return m_ghost; }

bool PanelDockManager::beginDrag(CollapsiblePanel *cp, const QPoint &global) {
    if (!cp || m_drag || !stackOf(cp)) return false;
    m_drag = cp;
    m_dragOffset = cp->mapFromGlobal(global);
    qApp->installEventFilter(this);
    if (!m_cursorOverridden) {
        QApplication::setOverrideCursor(Qt::ClosedHandCursor);
        m_cursorOverridden = true;
    }
    // a translucent picture of the panel follows the cursor while the drop would float it
    auto *gh = new QLabel(nullptr, Qt::ToolTip | Qt::FramelessWindowHint | Qt::WindowTransparentForInput);
    gh->setObjectName(QStringLiteral("PanelDragGhost"));
    gh->setAttribute(Qt::WA_TransparentForMouseEvents);
    gh->setAttribute(Qt::WA_ShowWithoutActivating);
    QPixmap pm = cp->grab(QRect(0, 0, cp->width(), qMin(cp->height(), 140)));
    if (pm.width() > 240 * pm.devicePixelRatio())
        pm = pm.scaledToWidth(int(240 * pm.devicePixelRatio()), Qt::SmoothTransformation);
    gh->setPixmap(pm);
    gh->adjustSize();
    gh->setWindowOpacity(0.75);
    m_ghost = gh;
    dragMove(global);
    return true;
}

void PanelDockManager::autoScroll(const Target &t, const QPoint &global) {
    if (t.kind != TargetKind::Stack || !t.stack) return;
    for (QWidget *w = t.stack->parentWidget(); w; w = w->parentWidget()) {
        if (auto *sa = qobject_cast<QAbstractScrollArea *>(w)) {
            QScrollBar *vb = sa->verticalScrollBar();
            const int y = sa->viewport()->mapFromGlobal(global).y();
            const int h = sa->viewport()->height();
            if (vb && vb->maximum() > 0) {
                if (y < 20) vb->setValue(vb->value() - 16);
                else if (y > h - 20) vb->setValue(vb->value() + 16);
            }
            return;
        }
    }
}

void PanelDockManager::dragMove(const QPoint &global) {
    if (!m_drag) return;
    autoScroll(targetAt(global, m_drag), global);
    m_target = targetAt(global, m_drag);
    showIndicator(m_target);
    if (m_ghost) {
        if (m_target.kind == TargetKind::Float) {
            m_ghost->move(global - QPoint(qMin(m_dragOffset.x(), qMax(0, m_ghost->width() - 8)), qMin(m_dragOffset.y(), 8)));
            m_ghost->show();
        } else {
            m_ghost->hide();
        }
    }
}

void PanelDockManager::showIndicator(const Target &t) {
    QWidget *parent = nullptr;
    QRect r;
    bool line = false;
    if (t.kind == TargetKind::Stack && t.stack) {
        parent = hitArea(t.stack);
        if (t.stack->panels().isEmpty()) {
            r = parent->rect().adjusted(2, 2, -2, -2);
        } else {
            int y = t.stack->insertionLineY(t.index);
            if (parent != t.stack) y = t.stack->mapTo(parent, QPoint(0, y)).y();
            r = QRect(2, qBound(5, y, qMax(5, parent->height() - 6)), qMax(1, parent->width() - 4), 1);
            line = true;
        }
    } else if ((t.kind == TargetKind::LeftEdge || t.kind == TargetKind::RightEdge) && m_mw->centralWidget()) {
        parent = m_mw;
        QWidget *c = m_mw->centralWidget();
        const QRect cr(c->mapTo(m_mw, QPoint(0, 0)), c->size());
        r = t.kind == TargetKind::LeftEdge ? QRect(cr.left(), cr.top(), kEdgeZone, cr.height())
                                           : QRect(cr.right() - kEdgeZone + 1, cr.top(), kEdgeZone, cr.height());
    }
    if (!parent) { clearIndicator(); return; }
    if (!m_indicator || m_indicator->parentWidget() != parent) {
        delete m_indicator.data();
        m_indicator = new DragInsertIndicator(parent);
        m_indicator->setObjectName(QStringLiteral("PanelDropIndicator"));
    }
    if (line) m_indicator->showLine(r);
    else m_indicator->showInto(r);
}

void PanelDockManager::clearIndicator() {
    delete m_indicator.data();
    m_indicator = nullptr;
}

void PanelDockManager::endDragCleanup() {
    clearIndicator();
    delete m_ghost.data();
    m_ghost = nullptr;
    if (m_cursorOverridden) {
        QApplication::restoreOverrideCursor();
        m_cursorOverridden = false;
    }
    qApp->removeEventFilter(this);
    m_drag = nullptr;
    m_target = Target();
}

bool PanelDockManager::endDrag(const QPoint &global) {
    if (!m_drag) return false;
    QPointer<CollapsiblePanel> cp = m_drag;
    const QPoint offset = m_dragOffset;
    const Target t = targetAt(global, cp);
    endDragCleanup();
    if (!cp) return false;
    switch (t.kind) {
    case TargetKind::Stack: return dockPanel(cp, t.stack, t.index);
    case TargetKind::LeftEdge: return dockToEdge(cp, true) != nullptr;
    case TargetKind::RightEdge: return dockToEdge(cp, false) != nullptr;
    case TargetKind::Float: {
        // the floating window opens with the panel header where it was let go
        QPoint topLeft = global - offset - QPoint(0, 22);
        if (topLeft.isNull()) topLeft = QPoint(1, 1);
        return floatPanel(cp, topLeft) != nullptr;
    }
    case TargetKind::None: break;
    }
    return false;
}

void PanelDockManager::cancelDrag() {
    if (m_drag) endDragCleanup();
}

bool PanelDockManager::eventFilter(QObject *o, QEvent *e) {
    if (m_drag && e->type() == QEvent::KeyPress && static_cast<QKeyEvent *>(e)->key() == Qt::Key_Escape) {
        cancelDrag();
        return true;
    }
    return QObject::eventFilter(o, e);
}

PanelStack *PanelDockManager::createGroup(const QString &name) {
    static const QRegularExpression re(QStringLiteral("^PanelGroup(\\d+)$"));
    QString n = name;
    if (const auto mt = re.match(n); mt.hasMatch())
        m_nextGroup = qMax(m_nextGroup, mt.captured(1).toInt() + 1);
    else
        n.clear();
    auto taken = [this](const QString &nm) {
        return m_mw->findChild<QDockWidget *>(nm, Qt::FindDirectChildrenOnly) != nullptr;
    };
    if (n.isEmpty() || taken(n)) {
        do n = QStringLiteral("PanelGroup%1").arg(m_nextGroup++); while (taken(n));
    }
    auto *dock = new QDockWidget(QStringLiteral("Panels"), m_mw);
    dock->setObjectName(n);
    dock->setFeatures(QDockWidget::DockWidgetMovable | QDockWidget::DockWidgetFloatable | QDockWidget::DockWidgetClosable);
    dock->setAllowedAreas(Qt::LeftDockWidgetArea | Qt::RightDockWidgetArea);
    auto *stack = new PanelStack;
    stack->setManager(this);
    auto *scroll = new PanelScrollArea;
    scroll->setObjectName(QStringLiteral("PanelGroupScroll"));
    scroll->setWidget(stack);
    scroll->setMinimumWidth(kGroupMinWidth);
    dock->setWidget(scroll);
    m_mw->addDockWidget(Qt::RightDockWidgetArea, dock);
    connect(stack, &PanelStack::panelsChanged, this, [this, stack] { updateGroupTitle(stack); });
    // a floating panel window follows its content (expand / collapse / add a panel); queued so
    // the resize never runs inside the stack's own layout pass
    connect(stack, &PanelStack::contentHeightChanged, this, [this, stack] {
        QMetaObject::invokeMethod(this, [this, p = QPointer<PanelStack>(stack)] { if (p) fitFloating(p); }, Qt::QueuedConnection);
    });
    m_groups.append({dock, stack});
    return stack;
}

void PanelDockManager::updateGroupTitle(PanelStack *s) {
    if (QDockWidget *d = dockOf(s); d && s != m_main) {
        const QStringList t = titlesOf(s);
        d->setWindowTitle(t.isEmpty() ? QStringLiteral("Panels") : t.join(QStringLiteral(", ")));
    }
}

void PanelDockManager::pruneEmptyGroups() {
    for (int i = m_groups.size() - 1; i >= 0; --i) {
        Group g = m_groups[i];
        if (g.stack && !g.stack->panels().isEmpty() && g.dock) continue;
        m_groups.removeAt(i);
        if (g.dock) {
            m_mw->removeDockWidget(g.dock);
            g.dock->deleteLater();
        }
    }
}

void PanelDockManager::ensureOnScreen(QDockWidget *dock) {
    if (!dock || !dock->isFloating()) return;
    QScreen *s = QGuiApplication::screenAt(dock->frameGeometry().center());
    if (!s) s = m_mw->screen();
    if (!s) s = QGuiApplication::primaryScreen();
    if (!s) return;
    const QRect a = s->availableGeometry();
    QRect f = dock->frameGeometry();
    if (f.width() > a.width() || f.height() > a.height()) {
        dock->resize(qMin(dock->width(), a.width()), qMin(dock->height(), a.height()));
        f = dock->frameGeometry();
    }
    const int x = qBound(a.left(), f.left(), a.right() - f.width() + 1);
    const int y = qBound(a.top(), f.top(), a.bottom() - f.height() + 1);
    if (x != f.left() || y != f.top()) dock->move(dock->pos() + QPoint(x - f.left(), y - f.top()));
}

void PanelDockManager::fitFloating(PanelStack *s) {
    QDockWidget *d = dockOf(s);
    if (!d || s == m_main || !d->isFloating() || m_drag) return;
    QWidget *area = hitArea(s);
    int chrome = d->height() - (area ? area->height() : 0);
    if (!area || area->height() <= 0 || chrome < 0 || chrome > 80)
        chrome = d->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, d)
                 + 2 * d->style()->pixelMetric(QStyle::PM_DockWidgetFrameWidth, nullptr, d) + 2;
    const QScreen *scr = d->screen() ? d->screen() : QGuiApplication::primaryScreen();
    const int maxH = qMax(chrome + 24, scr ? int(scr->availableGeometry().height() * 0.8) : 800);
    const int want = qBound(chrome + 24, s->minimumHeight() + chrome, maxH);
    if (d->height() != want) {
        d->resize(d->width(), want);
        ensureOnScreen(d);
    }
}

void PanelDockManager::placeFloating(QDockWidget *dock, const QPoint &topLeft, const QSize &size) {
    if (size.isValid()) dock->resize(size);
    QPoint p = topLeft;
    if (p.isNull()) p = m_mw->geometry().center() - QPoint(dock->width() / 2, dock->height() / 2);
    dock->move(p);
    ensureOnScreen(dock);
}

bool PanelDockManager::dockPanel(CollapsiblePanel *cp, PanelStack *target, int index) {
    PanelStack *from = stackOf(cp);
    if (!cp || !from || !target || !stacks().contains(target)) return false;
    bool changed = false;
    if (from == target) {
        changed = from->movePanel(cp, index);
    } else {
        int stretch = 0, h = 0;
        from->takePanel(cp, &stretch, &h);
        target->insertPanel(cp, index, stretch, h);
        if (QDockWidget *d = dockOf(target)) d->show();
        changed = true;
    }
    pruneEmptyGroups();
    if (changed) emit layoutChanged();
    return changed;
}

QDockWidget *PanelDockManager::floatPanel(CollapsiblePanel *cp, const QPoint &global) {
    PanelStack *from = stackOf(cp);
    if (!from) return nullptr;
    const int width = qMax(kGroupMinWidth, hitArea(from)->width());
    if (from != m_main && from->panels().size() == 1) {
        // already alone in a group: float that window (or move it) instead of making another
        QDockWidget *d = dockOf(from);
        if (!d) return nullptr;
        if (!d->isFloating()) d->setFloating(true);
        placeFloating(d, global, QSize());
        d->show();
        d->raise();
        emit layoutChanged();
        return d;
    }
    int stretch = 0, h = 0;
    from->takePanel(cp, &stretch, &h);
    PanelStack *g = createGroup(QString());
    QDockWidget *dock = dockOf(g);
    g->insertPanel(cp, 0, stretch, h);
    dock->setFloating(true);
    const QScreen *scr = m_mw->screen() ? m_mw->screen() : QGuiApplication::primaryScreen();
    const int maxH = scr ? int(scr->availableGeometry().height() * 0.8) : 800;
    const int titleH = dock->style()->pixelMetric(QStyle::PM_TitleBarHeight, nullptr, dock);
    const int hh = qBound(titleH + 24, g->sizeHint().height() + titleH + 8, qMax(titleH + 24, maxH));
    placeFloating(dock, global, QSize(width, hh));
    dock->show();
    dock->raise();
    fitFloating(g);
    pruneEmptyGroups();
    emit layoutChanged();
    return dock;
}

QDockWidget *PanelDockManager::dockToEdge(CollapsiblePanel *cp, bool left) {
    PanelStack *from = stackOf(cp);
    if (!from) return nullptr;
    const Qt::DockWidgetArea area = left ? Qt::LeftDockWidgetArea : Qt::RightDockWidgetArea;
    QDockWidget *dock = nullptr;
    if (from != m_main && from->panels().size() == 1) {
        dock = dockOf(from);
        if (!dock) return nullptr;
        m_mw->removeDockWidget(dock);
    } else {
        int stretch = 0, h = 0;
        from->takePanel(cp, &stretch, &h);
        PanelStack *g = createGroup(QString());
        g->insertPanel(cp, 0, stretch, h);
        dock = dockOf(g);
        m_mw->removeDockWidget(dock);
    }
    dock->setFloating(false);
    m_mw->addDockWidget(area, dock, Qt::Horizontal);   // its own column beside the area's docks
    dock->show();
    pruneEmptyGroups();
    emit layoutChanged();
    return dock;
}

bool PanelDockManager::redockPanel(CollapsiblePanel *cp) {
    if (!cp || stackOf(cp) == m_main) return false;
    const bool ok = dockPanel(cp, m_main, m_main->panels().size());
    if (ok && m_mainDock) { m_mainDock->show(); m_mainDock->raise(); }
    return ok;
}

void PanelDockManager::revealPanel(CollapsiblePanel *cp) {
    if (!cp) return;
    cp->show();
    if (QDockWidget *d = dockAncestor(cp)) {
        d->show();
        d->raise();
    }
}

void PanelDockManager::resetLayout() {
    cancelDrag();
    for (int i = 0; i < m_defaultOrder.size(); ++i) {
        CollapsiblePanel *cp = panel(m_defaultOrder[i]);
        if (!cp) continue;
        PanelStack *from = stackOf(cp);
        const int at = qMin(i, int(m_main->panels().size()));
        if (from == m_main) {
            m_main->movePanel(cp, at);
        } else {
            int stretch = 0, h = 0;
            from->takePanel(cp, &stretch, &h);
            m_main->insertPanel(cp, at, stretch, h);
        }
    }
    pruneEmptyGroups();
    struct D { const char *name; Qt::DockWidgetArea area; };
    for (const D &dd : {D{"ToolsDock", Qt::LeftDockWidgetArea}, D{"PropertiesDock", Qt::BottomDockWidgetArea},
                        D{"PanelsDock", Qt::RightDockWidgetArea}, D{"FindDock", Qt::RightDockWidgetArea}}) {
        auto *d = m_mw->findChild<QDockWidget *>(QLatin1String(dd.name), Qt::FindDirectChildrenOnly);
        if (!d) continue;
        const bool visible = d->objectName() == QLatin1String("FindDock") ? d->isVisible() : true;
        m_mw->removeDockWidget(d);
        d->setFloating(false);
        m_mw->addDockWidget(dd.area, d);
        d->setVisible(visible);
    }
    emit layoutChanged();
}

void PanelDockManager::showPanelMenu(CollapsiblePanel *cp, const QPoint &global) {
    PanelStack *s = stackOf(cp);
    if (!s) return;
    QMenu menu;
    menu.setObjectName(QStringLiteral("PanelHeaderMenu"));
    const int i = s->indexOf(cp);
    QAction *fl = menu.addAction(QStringLiteral("&Float Panel"));
    QDockWidget *own = dockOf(s);
    fl->setEnabled(!(s != m_main && s->panels().size() == 1 && own && own->isFloating()));
    QAction *dk = menu.addAction(QStringLiteral("&Dock in Panels"));
    dk->setEnabled(s != m_main);
    menu.addSeparator();
    QAction *up = menu.addAction(QStringLiteral("Move &Up"));
    up->setEnabled(i > 0);
    QAction *down = menu.addAction(QStringLiteral("Move Do&wn"));
    down->setEnabled(i >= 0 && i < s->panels().size() - 1);
    menu.addSeparator();
    QAction *reset = menu.addAction(QStringLiteral("&Reset Panel Layout"));
    QAction *got = menu.exec(global);
    QPointer<CollapsiblePanel> guard(cp);
    if (!got || !guard) return;
    if (got == fl) floatPanel(cp);
    else if (got == dk) redockPanel(cp);
    else if (got == up) dockPanel(cp, s, i - 1);
    else if (got == down) dockPanel(cp, s, i + 2);
    else if (got == reset) resetLayout();
}

void PanelDockManager::saveHeights(QSettings &st) const {
    m_main->saveLayout(st, true);
    for (PanelStack *g : groupStacks()) g->saveLayout(st, false);
}

void PanelDockManager::saveLayout(QSettings &st) const {
    saveHeights(st);
    st.beginGroup(QStringLiteral("workspace"));
    st.beginGroup(QStringLiteral("docking"));
    st.remove(QString());
    st.setValue(QStringLiteral("version"), 1);
    st.setValue(QStringLiteral("main"), titlesOf(m_main));
    QStringList names;
    for (const Group &g : m_groups) {
        if (!g.dock || !g.stack || g.stack->panels().isEmpty()) continue;
        names << g.dock->objectName();
        st.setValue(QStringLiteral("group_") + g.dock->objectName(), titlesOf(g.stack));
    }
    st.setValue(QStringLiteral("groups"), names);
    st.setValue(QStringLiteral("windowState"), m_mw->saveState(kStateVersion));
    st.endGroup();
    st.endGroup();
}

void PanelDockManager::restoreLayout(QSettings &st) {
    st.beginGroup(QStringLiteral("workspace"));
    st.beginGroup(QStringLiteral("docking"));
    const bool ok = st.value(QStringLiteral("version")).toInt() == 1;
    const QStringList mainOrder = st.value(QStringLiteral("main")).toStringList();
    const QStringList names = st.value(QStringLiteral("groups")).toStringList();
    QList<QStringList> groups;
    for (const QString &n : names) groups << st.value(QStringLiteral("group_") + n).toStringList();
    st.endGroup();
    st.endGroup();
    if (!ok) return;
    for (int gi = 0; gi < names.size(); ++gi) {
        PanelStack *g = nullptr;
        for (const QString &title : groups[gi]) {
            CollapsiblePanel *cp = panel(title);
            PanelStack *from = stackOf(cp);
            if (!cp || from != m_main) continue;   // unknown, or already placed
            if (!g) g = createGroup(names[gi]);
            int stretch = 0, h = 0;
            from->takePanel(cp, &stretch, &h);
            g->insertPanel(cp, g->panels().size(), stretch, h);
        }
        if (g) g->restoreLayout(st);   // heights / collapsed of the moved panels
    }
    int at = 0;
    for (const QString &title : mainOrder) {
        CollapsiblePanel *cp = panel(title);
        if (!cp || stackOf(cp) != m_main) continue;
        m_main->movePanel(cp, at++);
    }
    pruneEmptyGroups();
}

bool PanelDockManager::restoreWindowState(QSettings &st) {
    const QByteArray state = st.value(QStringLiteral("workspace/docking/windowState")).toByteArray();
    if (state.isEmpty()) return false;
    const bool ok = m_mw->restoreState(state, kStateVersion);
    // a floating panel window saved on a monitor that is gone comes back onto a screen
    for (QDockWidget *d : m_mw->findChildren<QDockWidget *>(QString(), Qt::FindDirectChildrenOnly))
        ensureOnScreen(d);
    return ok;
}
