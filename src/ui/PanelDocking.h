#pragma once
#include <QObject>
#include <QPoint>
#include <QPointer>
#include <QList>
#include <QStringList>

class QMainWindow;
class QDockWidget;
class QSettings;
class QWidget;
#include <QLabel>
class CollapsiblePanel;
class PanelStack;
#include "DragReorder.h"

// Panel docking (feedback 2.3): every CollapsiblePanel can be dragged by its header to
//  - another position in a stack (an accent insertion line shows where it lands),
//  - another stack (the main Panels dock, or a panel group dock),
//  - a new column at the left / right edge of the canvas (a highlighted band shows it),
//  - or anywhere else, where it floats in its own panel group window (a ghost follows the cursor).
// Panel group docks are ordinary QDockWidgets holding a PanelStack, so they can also be moved,
// docked and floated with their title bar. The whole layout (stack order, groups, floating
// positions, dock areas) is saved on close and restored at startup.
class PanelDockManager : public QObject {
    Q_OBJECT
public:
    enum class TargetKind { None, Stack, LeftEdge, RightEdge, Float };
    struct Target {
        TargetKind kind = TargetKind::None;
        PanelStack *stack = nullptr;
        int index = -1;   // insertion slot in stack->panels() (before removal of the dragged panel)
    };
    static constexpr int kHitMargin = 24;    // stacks catch drops this far outside their viewport
    static constexpr int kEdgeZone = 48;     // canvas edge band that makes a new column
    static constexpr int kGroupMinWidth = 270;
    static constexpr int kStateVersion = 0x4C57;

    PanelDockManager(QMainWindow *mw, PanelStack *mainStack, QDockWidget *mainDock);

    PanelStack *mainStack() const { return m_main; }
    QList<PanelStack *> stacks() const;              // the main stack first, then the groups
    QList<PanelStack *> groupStacks() const;
    PanelStack *stackOf(const CollapsiblePanel *cp) const;
    QDockWidget *dockOf(const PanelStack *s) const;
    QList<CollapsiblePanel *> allPanels() const;
    CollapsiblePanel *panel(const QString &title) const;

    // Where a drop at a global point would go for the dragged panel.
    Target targetAt(const QPoint &global, const CollapsiblePanel *dragged) const;

    // Header drag (CollapsiblePanel calls these; tests call them too)
    bool beginDrag(CollapsiblePanel *cp, const QPoint &global);
    void dragMove(const QPoint &global);
    bool endDrag(const QPoint &global);   // true when the layout changed
    void cancelDrag();
    bool isDragging() const { return m_drag != nullptr; }
    Target currentTarget() const { return m_target; }
    DragInsertIndicator *indicator() const { return m_indicator; }
    QWidget *ghost() const;

    // Operations
    bool dockPanel(CollapsiblePanel *cp, PanelStack *target, int index);
    QDockWidget *floatPanel(CollapsiblePanel *cp, const QPoint &global = QPoint());
    QDockWidget *dockToEdge(CollapsiblePanel *cp, bool left);
    bool redockPanel(CollapsiblePanel *cp);   // back into the main Panels stack (at the end)
    void revealPanel(CollapsiblePanel *cp);   // show the dock / window that holds it
    void resetLayout();                       // every panel back in the main stack, default order
    void showPanelMenu(CollapsiblePanel *cp, const QPoint &global);

    // Persistence: workspace/docking in QSettings
    void saveLayout(QSettings &st) const;     // order, groups, heights and the main window state
    void saveHeights(QSettings &st) const;    // heights / collapsed only
    void restoreLayout(QSettings &st);        // order + groups (call once the docks exist)
    bool restoreWindowState(QSettings &st);   // QMainWindow::restoreState (call last)

signals:
    void layoutChanged();

protected:
    bool eventFilter(QObject *o, QEvent *e) override;

private:
    struct Group { QPointer<QDockWidget> dock; QPointer<PanelStack> stack; };
    PanelStack *createGroup(const QString &name);
    void pruneEmptyGroups();
    void updateGroupTitle(PanelStack *s);
    void fitFloating(PanelStack *s);
    void placeFloating(QDockWidget *dock, const QPoint &global, const QSize &size);
    void ensureOnScreen(QDockWidget *dock);
    void showIndicator(const Target &t);
    void clearIndicator();
    void autoScroll(const Target &t, const QPoint &global);
    QWidget *hitArea(PanelStack *s) const;
    void endDragCleanup();

    QMainWindow *m_mw;
    PanelStack *m_main;
    QPointer<QDockWidget> m_mainDock;
    QList<Group> m_groups;
    QStringList m_defaultOrder;
    int m_nextGroup = 1;

    QPointer<CollapsiblePanel> m_drag;
    QPoint m_dragOffset;     // cursor offset inside the dragged panel's header at the start
    Target m_target;
    QPointer<DragInsertIndicator> m_indicator;
    QPointer<QLabel> m_ghost;
    bool m_cursorOverridden = false;
};
