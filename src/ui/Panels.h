#pragma once
#include "core/Document.h"
#include "core/Styles.h"
#include <QComboBox>
#include <QPointer>
#include <QTimer>
#include <QScrollArea>
#include <QWidget>

class QResizeEvent;
class QToolButton;
class QTreeWidget;
class QTreeWidgetItem;
class DragInsertIndicator;
class PanelDockManager;
class QListWidget;
class QSpinBox;
class QCheckBox;
class QLabel;
class OptimizeWidget;
struct EncodeResult;
template <typename T> class QFutureWatcher;

// A Fireworks style panel: a grey title bar with a disclosure arrow over a body.
class CollapsiblePanel : public QWidget {
    Q_OBJECT
public:
    CollapsiblePanel(const QString &title, QWidget *body, QWidget *parent = nullptr);
    void setCollapsed(bool c);
    bool isCollapsed() const { return m_collapsed; }
    QWidget *body() const { return m_body; }
    QString title() const { return m_title; }
    // the text shown in the title bar (e.g. "Optimize: pane 3"); title() stays the panel's name
    void setHeaderText(const QString &t);
    QString headerText() const;
    int headerHeight() const;
    // Content-sized panels (Optimize, Align, Auto Shapes) follow their sizeHint
    // and are not resized by a splitter handle.
    void setContentSized(bool on);
    bool isContentSized() const { return m_contentSized; }
    QToolButton *header() const { return m_header; }
    // Dragging the header moves the panel (PanelDockManager); a click still collapses it.
    bool isHeaderDragging() const { return m_headerDragging; }
signals:
    void collapsedChanged(bool c);
protected:
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    PanelDockManager *dockManager() const;
    QPoint m_pressGlobal;
    bool m_headerPressed = false;
    bool m_headerDragging = false;
    QToolButton *m_header;
    QWidget *m_body;
    QString m_title;
    bool m_collapsed = false;
    bool m_contentSized = false;
};

class QSettings;
class PanelSplitterHandle;

// Right-dock scroll area: the stack's width always follows the viewport, so a
// vertical scrollbar never steals space from the panels (no horizontal bar).
class PanelScrollArea : public QScrollArea {
    Q_OBJECT
public:
    explicit PanelScrollArea(QWidget *parent = nullptr);
protected:
    void resizeEvent(QResizeEvent *e) override;
    bool event(QEvent *e) override;
    bool viewportEvent(QEvent *e) override;
private:
    void fitContentsToViewport();
};


// Vertical stack of CollapsiblePanels with splitter handles between expanded neighbours.
class PanelStack : public QWidget {
    Q_OBJECT
public:
    static constexpr int kHandleHeight = 5;
    static constexpr int kMaxPanelHeight = 2400;   // a splitter drag / saved height never runs away
    explicit PanelStack(QWidget *parent = nullptr);
    void addPanel(CollapsiblePanel *cp, int defaultStretch);
    // Docking: insert at a slot (height <= 0 = the default for the stretch), take a panel out
    // (it keeps its stretch and height for the next stack), or move it to another slot. Slots
    // count the panels before the move: moving to i puts the panel above the one now at i.
    void insertPanel(CollapsiblePanel *cp, int index, int defaultStretch, int height = 0);
    CollapsiblePanel *takePanel(CollapsiblePanel *cp, int *defaultStretch = nullptr, int *height = nullptr);
    bool movePanel(CollapsiblePanel *cp, int toIndex);
    int indexOf(CollapsiblePanel *cp) const { return m_panels.indexOf(cp); }
    int insertionIndexAt(int y) const;   // the slot a drop at y (stack coordinates) goes to
    int insertionLineY(int index) const; // where that slot's insertion line is drawn
    PanelDockManager *manager() const { return m_manager; }
    void setManager(PanelDockManager *m) { m_manager = m; }
    QList<CollapsiblePanel *> panels() const { return m_panels; }
    QList<PanelSplitterHandle *> handles() const { return m_handles; }
    int visibleHandleCount() const;
    void saveLayout(QSettings &st, bool clearFirst = true) const;
    void restoreLayout(QSettings &st);
    // Grow (or shrink) the expanded resizable panel `above` by dy pixels and push
    // everything below down (or up), keeping those panels' heights. For tests and the handle.
    bool dragBetween(CollapsiblePanel *above, int dy);
    int storedHeight(CollapsiblePanel *cp) const;
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    void relayout();
signals:
    void panelsChanged();
    void contentHeightChanged(int height);   // the stacked panels' total height changed
private:
    void rebuildLayout();
    PanelDockManager *m_manager = nullptr;
    void refreshHandles();
    void applyHeights();
    int minExpandedHeight(CollapsiblePanel *cp) const;
    int contentHeight(CollapsiblePanel *cp) const;
    int panelHeight(int i) const;
    int totalHeight() const;
    bool event(QEvent *e) override;
    QList<CollapsiblePanel *> m_panels;
    QList<int> m_defaultStretch;
    QList<int> m_heights; // stored content height for each panel (including header)
    QList<PanelSplitterHandle *> m_handles;
    class QVBoxLayout *m_layout = nullptr;
};

class DocPanel : public QWidget {
    Q_OBJECT
public:
    using QWidget::QWidget;
    virtual void setDocument(Document *doc);
protected:
    virtual void rebuild() = 0;
    // A selection change alone (P3): panels whose content does not show the selection do nothing;
    // the Layers panel updates its row selection in place instead of rebuilding the tree.
    virtual void syncSelection() {}
    void scheduleRebuild();
    void scheduleSyncSelection();
    virtual void onHistoryChanged() { scheduleRebuild(); }
    QPointer<Document> m_doc;
private:
    bool m_rebuildPending = false;
    bool m_syncPending = false;
};

class LayersPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit LayersPanel(QWidget *parent = nullptr);
    // In-place rename (v0.3.4): opens the inline editor on the current row (or the current layer)
    void renameCurrent();
    bool startRename(QTreeWidgetItem *it);
    void moveCurrent(int dir); // +1 visually up (layer up / bring forward)
    bool applyLayersDrop(const QPoint &viewportPos); // also used by tests
protected:
    void rebuild() override;
    void syncSelection() override;
    void onHistoryChanged() override;
    void resizeEvent(QResizeEvent *e) override;
private:
    int m_builtLayer = -1, m_builtFrame = -1;   // what the tree was built for (syncSelection rebuilds
    quint64 m_builtGroup = 0;                    // when they changed along with the selection)
    void onClicked(QTreeWidgetItem *it, int col);
    void applyRename(int kind, quint64 id, const QString &text);
    void deleteFromLayers(); // right-click: the clicked row, or the selection if that row is in it
    class QMenu *m_menu = nullptr;
    int m_ctxKind = -1;
    quint64 m_ctxId = 0;
    int m_ctxLayer = -1;
    bool m_ctxMenu = false;
    bool m_rebuildDeferred = false;   // a rebuild arrived while the inline editor was open
    bool eventFilter(QObject *o, QEvent *e) override;
    void fitNameColumn();
    static constexpr int kIndent = 12, kIconCol = 22, kThumbW = 20, kMinNameText = 64;
    QTreeWidget *m_tree;
    class QToolButton *m_share = nullptr;
    QSet<quint64> m_collapsedLayers;
    QSet<quint64> m_openGroups;   // expanded group rows (v0.3.2); groups holding the selection open too
    void addObjectItem(QTreeWidgetItem *parent, const VObject &o, int layer);
    // history-driven: update existing rows/thumbs when the tree shape is unchanged.
    // refreshThumbs = false: only visibility / lock changed, so the thumbnails are left as they are
    // (no per-object copy, JSON and SHA-1 just to find the thumbnail unchanged).
    // groupThumbs (refreshThumbs = false only): groups whose thumbnails are refreshed anyway,
    // e.g. the ancestors of rows hidden / shown by the eye drag-toggle.
    bool refreshInPlace(bool refreshThumbs = true, const QSet<quint64> *groupThumbs = nullptr);
    void updateLayerInsertIndicator(const QPoint &viewportPos);
    DragInsertIndicator *m_insert = nullptr;
    bool m_building = false;
    // Click-and-drag across the eye / lock columns toggles several rows in one gesture (one undo step)
    struct ToggleRow { int kind = 0; quint64 id = 0; int layer = -1; quint64 group = 0; };
    bool dragTogglePress(const QPoint &viewportPos);
    void dragToggleTo(int viewportY);
    void dragToggleFinish();
    QString dragToggleLabel() const;
    bool dragToggleState(const ToggleRow &r) const;
    void dragToggleApply(const ToggleRow &r, bool on);
    QVector<QTreeWidgetItem *> visibleRows() const;
    bool m_dtActive = false;      // left button went down on an eye / lock cell
    int m_dtCol = -1;             // 0 eye, 1 lock
    bool m_dtTarget = false;      // state every visited row is set to
    int m_dtChanged = 0;
    int m_dtLastRow = -1;         // visible-row index last visited (rows skipped between moves are filled in)
    ToggleRow m_dtFirst;
    bool m_dtSuppressClick = false;
    QSet<quint64> m_dtVisited;    // row keys already set in this drag
    QSet<quint64> m_dtThumbGroups;   // groups above the rows toggled in this drag (their thumbnails change)
    void noteThumbGroups(const ToggleRow &r);
    bool refreshDragToggles();       // refreshInPlace without leaf thumbnails, but with m_dtThumbGroups
};

class FramesPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit FramesPanel(QWidget *parent = nullptr);
    void setDocument(Document *doc) override;
    void renameCurrent();   // inline editor on the current frame (double-click / F2 do the same)
    bool isPlaying() const { return m_timer.isActive(); }
    void play(bool on);
    int renderedThumbCount() const { return m_thumbRenders; }   // thumbnails rendered so far (tests, bench)
protected:
    void rebuild() override;
    void showEvent(QShowEvent *e) override;
    void resizeEvent(QResizeEvent *e) override;
private:
    // Frame thumbnails are cached (P2) by lwd::contentKey(): a frame is rendered again only when what
    // it draws changed (selection changes, frame switches and playback render nothing)
    struct Thumb { QByteArray key; QPixmap pix; };
    void fillThumbs();
    QVector<Thumb> m_thumbs;
    QTimer m_thumbTimer;
    int m_thumbRenders = 0;
    QListWidget *m_list;
    QSpinBox *m_delay, *m_loops;
    QToolButton *m_play;
    QToolButton *m_onion;
    QTimer m_timer;
    bool m_building = false;
    bool m_rebuildDeferred = false;
    bool eventFilter(QObject *o, QEvent *e) override;
};

class HistoryPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit HistoryPanel(QWidget *parent = nullptr);
protected:
    void rebuild() override;
    void resizeEvent(QResizeEvent *e) override;
private:
    QListWidget *m_list;
    bool m_building = false;
};

class OptimizePanel final : public DocPanel {
    Q_OBJECT
public:
    explicit OptimizePanel(QWidget *parent = nullptr);
    void setDocument(Document *doc) override;
    OptimizeWidget *widget() const { return m_w; }
    QSize sizeHint() const override;
    QSize minimumSizeHint() const override;
    bool hasHeightForWidth() const override { return true; }
    int heightForWidth(int w) const override;
signals:
    void optionsChanged();
    void exportRequested();
protected:
    void rebuild() override;
    void showEvent(QShowEvent *e) override;
public:
    // The size estimate encodes a snapshot of the document on a worker thread (P1), debounced and
    // only while the panel is visible; these let tests wait for it.
    bool estimatePending() const;
    int estimatesRun() const { return m_estimatesRun; }
private:
    void estimate();
    void estimateDone();
    OptimizeWidget *m_w;
    QTimer m_estimate;
    QFutureWatcher<EncodeResult> *m_watch;
    QPointer<Document> m_estimateDoc;          // the document the running estimate belongs to
    bool m_estimateAgain = false;               // changed while an estimate ran: run another one
    bool m_estimateStale = false;               // skipped while hidden: run one when shown
    int m_estimatesRun = 0;
};

class AlignPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit AlignPanel(QWidget *parent = nullptr);
protected:
    void rebuild() override {}
private:
    void align(int how);
    QToolButton *m_toCanvas;
};

namespace align {
// how: 0 left, 1 h-centre, 2 right, 3 top, 4 v-centre, 5 bottom, 6 distribute h, 7 distribute v, 8 same width, 9 same height
bool apply(Document *doc, int how, bool toCanvas);
}

// Styles panel: built-in presets plus user styles, kept in panel order in
// ~/.config/libreworks/styles.json. Click selects (Ctrl/Shift for several), double-click or Enter
// applies to the selected objects, Delete removes. Every style -- built-in or not -- can be renamed,
// reordered (drag, or Move Earlier/Later) and deleted; Reset Styles brings the built-ins back.
class StylesPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit StylesPanel(QWidget *parent = nullptr);
    const QVector<Style> &styles() const { return m_styles; }
    int indexOf(const QString &name) const;
    QList<int> selectedRows() const;   // sorted
    bool applyStyle(int index);
    // New Style from the first selected object (or the current fill/stroke colours when nothing is
    // selected); `fill` etc. pick the attributes (Fireworks' New Style dialog)
    bool addStyle(const QString &name, bool fill, bool stroke, bool effects, bool text, bool opacityBlend = false, const QString &category = QString());
    int deleteStyles(QList<int> rows);   // returns how many went
    bool renameStyle(int index, const QString &name);
    bool moveStyle(int from, int to);
    bool duplicateStyle(int index);
    bool resetStyles();                  // the built-ins restored (in their original order), user styles kept after them
    int importStyles(const QString &path, QString *err = nullptr);   // appended, names made unique
    bool exportStyles(const QString &path, QList<int> rows = {}, QString *err = nullptr);   // empty = all
    void newStyleDialog();
    // Edit Style: name, category, which attributes it carries, and optionally redefine it from
    // the selected object. Returns false when cancelled / invalid.
    void editStyleDialog(int index);
    bool editStyle(int index, const QString &name, const QString &category, bool fill, bool stroke, bool effects, bool text,
                   bool opacityBlend, bool redefineFromSelection);
    bool updateStyleFromSelection(int index);   // redefine the style's attributes from the selected object
    // categories / collections
    QStringList categories() const;              // All-less list: Built-in, Custom, then the others in use / created
    QString categoryFilter() const { return m_category; }
    void setCategoryFilter(const QString &category);   // empty or "All" shows everything
    int visibleCount() const;
    bool addCategory(const QString &name);
    bool renameCategory(const QString &from, const QString &to);
    bool deleteCategory(const QString &name);    // its styles go back to Built-in / Custom
    int setStyleCategory(QList<int> rows, const QString &category);
    void deleteSelectedAsk();            // Delete key / trash button (asks unless testing)
    void renameDialog(int index);
    void reload();                       // re-read the library file
    QMenu *optionsMenu() const { return m_menu; }
protected:
    void rebuild() override;
    bool eventFilter(QObject *o, QEvent *e) override;
private:
    void fillList();
    void syncOrderFromList();
    bool saveUser();
    QString uniqueName(const QString &base, int except = -1) const;
    int styleIndexOfRow(int row) const;
    void refreshCategories();
    const VObject *sourceObject() const;
    QListWidget *m_list;
    QToolButton *m_new, *m_del, *m_opts;
    QComboBox *m_catCombo = nullptr;
    QMenu *m_menu;
    QVector<Style> m_styles;
    QStringList m_categories;   // user-created categories (may be empty)
    QString m_category;         // current filter; empty = All
    bool m_filling = false;
};

// Symbol Properties / Convert to Symbol dialog (name + Graphic / Animation / Button).
bool symbolPropertiesDialog(QWidget *parent, const QString &title, QString &name, SymbolKind &kind);

// Library panel (F11): the document's symbols. Double-click edits, drag to the canvas inserts.
class LibraryPanel final : public DocPanel {
    Q_OBJECT
public:
    explicit LibraryPanel(QWidget *parent = nullptr);
    quint64 currentSymbol() const;
    void setCurrentSymbol(quint64 id);
    bool insertCurrent();               // instance centred on the canvas
    bool deleteCurrent(bool ask = true);
    quint64 duplicateCurrent();
    bool propertiesCurrent();           // dialog
    quint64 newSymbol();                // dialog, then emits editSymbol
    static QIcon preview(const Document &doc, const Symbol &sym, int size = 32);
signals:
    void editSymbol(quint64 id);
protected:
    void rebuild() override;
private:
    QListWidget *m_list;
    QLabel *m_count;
    QToolButton *m_newB, *m_dupB, *m_editB, *m_insB, *m_delB, *m_propB;
};

// Auto Shapes (v0.3.0): a grid of the parametric shapes; a click picks the shape's tool,
// drag on the canvas to draw it, then edit it with the yellow diamonds or the Property Inspector.
class AutoShapesPanel : public QWidget {
    Q_OBJECT
public:
    explicit AutoShapesPanel(QWidget *parent = nullptr);
private:
    void sync();
    QList<class QToolButton *> m_buttons;
};

class StubPanel : public QWidget {
    Q_OBJECT
public:
    StubPanel(const QString &what, QWidget *parent = nullptr);
};
