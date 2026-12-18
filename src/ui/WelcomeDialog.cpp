#include "WelcomeDialog.h"
#include "Brand.h"
#include "ColorPicker.h"
#include "Dialogs.h"
#include "Icons.h"
#include "Theme.h"
#include <QCheckBox>
#include <QComboBox>
#include <QDialogButtonBox>
#include <QFormLayout>
#include <QHBoxLayout>
#include <QLabel>
#include <QPushButton>
#include <QScreen>
#include <QGuiApplication>
#include <QWindow>
#include <QMoveEvent>
#include <QHideEvent>
#include <QSettings>
#include <QShowEvent>
#include <QTimer>
#include <QVBoxLayout>

namespace {
constexpr int kPlacementWindowMs = 400;
}

WelcomeDialog::WelcomeDialog(QWidget *parent, bool firstRun) : QDialog(parent), m_firstRun(firstRun), m_original(appState().prefs) {
    setObjectName(QStringLiteral("WelcomeDialog"));
    setWindowTitle(QStringLiteral("Welcome to %1").arg(brand::name()));
    setModal(true);

    auto *v = new QVBoxLayout(this);
    v->setSpacing(10);

    // Header: brand icon, title and a short introduction
    auto *head = new QHBoxLayout;
    head->setSpacing(14);
    auto *icon = new QLabel;
    icon->setObjectName(QStringLiteral("welcomeIcon"));
    icon->setPixmap(icons::appIcon(72));
    icon->setFixedSize(72, 72);
    head->addWidget(icon, 0, Qt::AlignTop);
    auto *text = new QVBoxLayout;
    text->setSpacing(4);
    auto *title = new QLabel(QStringLiteral("<span style=\"font-size: 15pt; font-weight: bold;\">Welcome to %1</span>").arg(brand::name()));
    title->setObjectName(QStringLiteral("welcomeTitle"));
    text->addWidget(title);
    auto *intro = new QLabel(firstRun
        ? QStringLiteral("Thanks for installing %1. Choose how it should look; the window behind this dialog updates as you pick, so you can see each theme straight away.").arg(brand::name())
        : QStringLiteral("Choose how %1 should look; the window behind this dialog updates as you pick.").arg(brand::name()));
    intro->setObjectName(QStringLiteral("welcomeIntro"));
    intro->setWordWrap(true);
    text->addWidget(intro);
    head->addLayout(text, 1);
    v->addLayout(head);

    auto *form = new QFormLayout;
    form->setFieldGrowthPolicy(QFormLayout::AllNonFixedFieldsGrow);
    m_theme = new QComboBox;
    m_theme->setObjectName(QStringLiteral("welcomeTheme"));
    form->addRow(QStringLiteral("Theme:"), m_theme);
    m_followSystem = new QCheckBox(QStringLiteral("Follow system light / dark setting"));
    m_followSystem->setObjectName(QStringLiteral("welcomeFollowSystem"));
    m_followSystem->setToolTip(QStringLiteral("Use a dark theme while the desktop prefers dark and a light one while it prefers light "
                                              "(the chosen theme when it already matches)."));
    form->addRow(m_followSystem);
    m_accentOverride = new QCheckBox(QStringLiteral("Custom accent color:"));
    m_accentOverride->setObjectName(QStringLiteral("welcomeAccentOverride"));
    m_accent = new ColorButton(this, false);
    m_accent->setObjectName(QStringLiteral("welcomeAccentColor"));
    form->addRow(m_accentOverride, m_accent);
    m_pasteboardOverride = new QCheckBox(QStringLiteral("Custom pasteboard color:"));
    m_pasteboardOverride->setObjectName(QStringLiteral("welcomePasteboardOverride"));
    m_pasteboard = new ColorButton(this, false);
    m_pasteboard->setObjectName(QStringLiteral("welcomePasteboardColor"));
    form->addRow(m_pasteboardOverride, m_pasteboard);
    m_systemIcons = new QCheckBox(QStringLiteral("Use system icon theme"));
    m_systemIcons->setObjectName(QStringLiteral("welcomeSystemIcons"));
    m_systemIcons->setToolTip(QStringLiteral("When off (default), %1 uses its bundled GNOME-Wine icons, hue-shifted to match the current interface theme. When on, toolbar and menu icons come from the desktop icon theme.").arg(brand::name()));
    form->addRow(m_systemIcons);
    v->addLayout(form);

    auto *note = new QLabel(QStringLiteral("You can change any of these later in Edit > Preferences."));
    note->setObjectName(QStringLiteral("welcomeNote"));
    note->setWordWrap(true);
    note->setEnabled(false);
    v->addWidget(note);

    auto *bb = new QDialogButtonBox;
    QPushButton *cont = bb->addButton(QStringLiteral("Continue"), QDialogButtonBox::AcceptRole);
    cont->setObjectName(QStringLiteral("welcomeContinue"));
    cont->setDefault(true);
    if (!firstRun) {
        QPushButton *cancel = bb->addButton(QDialogButtonBox::Cancel);
        cancel->setObjectName(QStringLiteral("welcomeCancel"));
        cancel->setAutoDefault(false);
    }
    connect(bb, &QDialogButtonBox::accepted, this, &QDialog::accept);
    connect(bb, &QDialogButtonBox::rejected, this, &QDialog::reject);
    v->addWidget(bb);

    // initial state from the current preferences
    m_loading = true;
    fillThemeCombo(m_original.theme);
    m_followSystem->setChecked(m_original.themeFollowSystem);
    m_accentOverride->setChecked(m_original.accentOverride);
    m_accent->setColor(m_original.accentOverride ? m_original.accentColor
                                                : theme::accent(theme::resolve(m_original.theme, m_original.themeFollowSystem)));
    m_pasteboardOverride->setChecked(m_original.pasteboardOverride);
    m_pasteboard->setColor(m_original.pasteboardColor);
    m_systemIcons->setChecked(m_original.useSystemIcons);
    m_loading = false;

    connect(m_theme, &QComboBox::currentIndexChanged, this, [this] { syncAccent(); syncPasteboard(); preview(); });
    connect(m_followSystem, &QCheckBox::toggled, this, [this] { syncAccent(); syncPasteboard(); preview(); });
    connect(m_accentOverride, &QCheckBox::toggled, this, [this] { syncAccent(); preview(); });   // swatch stays clickable while unchecked
    connect(m_accent, &ColorButton::colorPicked, this, [this] { m_accentOverride->setChecked(true); preview(); });
    connect(m_pasteboardOverride, &QCheckBox::toggled, this, [this] { syncPasteboard(); preview(); });
    connect(m_pasteboard, &ColorButton::colorPicked, this, [this] { m_pasteboardOverride->setChecked(true); preview(); });
    connect(m_systemIcons, &QCheckBox::toggled, this, [this] { preview(); });

    setMinimumWidth(460);
    adjustSize();
}

void WelcomeDialog::fillThemeCombo(const QString &select) {
    m_theme->clear();
    for (const theme::Info &i : theme::list()) m_theme->addItem(i.name, i.id);
    m_theme->insertSeparator(m_theme->count());
    m_theme->addItem(QStringLiteral("Custom from colour"), theme::customId());
    for (const theme::Spec &s : m_original.userThemes) m_theme->addItem(s.name, theme::userId(s.name));
    m_theme->setCurrentIndex(std::max(0, m_theme->findData(select)));
}

// While "Custom accent color" is unchecked the swatch shows the resolved theme's own accent (like the
// pasteboard swatch), so ticking the box starts from the colour currently in use.
void WelcomeDialog::syncAccent() {
    if (m_loading || m_accentOverride->isChecked()) return;
    m_accent->setColor(theme::accent(theme::resolve(m_theme->currentData().toString(), m_followSystem->isChecked())));
}

void WelcomeDialog::syncPasteboard() {
    if (m_loading || m_pasteboardOverride->isChecked()) return;
    m_pasteboard->setColor(theme::pasteboard(theme::resolve(m_theme->currentData().toString(), m_followSystem->isChecked())));
}

// Live preview: apply the chosen appearance to the running application straight away (not saved
// until Continue).
void WelcomeDialog::preview() {
    if (m_loading) return;
    Prefs p = appState().prefs;
    p.theme = m_theme->currentData().toString();
    p.themeFollowSystem = m_followSystem->isChecked();
    p.accentColor = m_accent->color();
    // an accent colour that differs from the theme's is an override even if the box was not ticked
    p.accentOverride = m_accentOverride->isChecked()
        || p.accentColor != theme::accent(theme::resolve(p.theme, p.themeFollowSystem));
    if (!p.accentOverride) p.accentColor = m_original.accentColor;
    const QColor pb = m_pasteboard->color();
    p.pasteboardOverride = m_pasteboardOverride->isChecked()
        || pb != theme::pasteboard(theme::resolve(p.theme, p.themeFollowSystem));
    p.pasteboardColor = p.pasteboardOverride ? pb : theme::pasteboard(theme::resolve(p.theme, p.themeFollowSystem));
    p.useSystemIcons = m_systemIcons->isChecked();
    appState().setPrefs(p);
}

void WelcomeDialog::finish(bool keep) {
    if (m_finished) return;
    m_finished = true;
    if (!keep) appState().setPrefs(m_original);
    appState().savePrefs();
    markShown();
}

void WelcomeDialog::accept() {
    finish(true);
    QDialog::accept();
}

void WelcomeDialog::reject() {
    // --welcome: Cancel / close puts the previous settings back. First run: whatever is previewed
    // stays, since there is nothing earlier to go back to.
    finish(m_firstRun);
    QDialog::reject();
}

bool WelcomeDialog::wasShown() {
    return QSettings().value(settingsKey(), false).toBool();
}

void WelcomeDialog::markShown() {
    QSettings st;
    if (!st.value(settingsKey(), false).toBool()) st.setValue(settingsKey(), true);
}

bool WelcomeDialog::shouldShow(bool forced, bool screenshot, bool startupTrace, const QString &platformName) {
    if (forced) return true;
    if (screenshot || startupTrace || platformName.startsWith(QLatin1String("offscreen"))) return false;
    return isFirstRun();
}

bool WelcomeDialog::isFirstRun() {
    QSettings st;
    if (st.value(settingsKey(), false).toBool()) return false;
    if (st.childGroups().contains(QStringLiteral("prefs"))) {
        // existing installation being upgraded: keep its settings and do not interrupt it
        st.setValue(settingsKey(), true);
        return false;
    }
    return true;
}

// The main window's frame on screen. Before the window manager has decorated / placed it the
// frame may still equal the client rectangle, which is the best information available.
QRect WelcomeDialog::parentFrame() const {
    QWidget *p = parentWidget() ? parentWidget()->window() : nullptr;
    if (!p) return QRect();
    QRect target = p->frameGeometry();
    if (!p->isVisible() || target.isEmpty()) target = p->geometry();
    return target;
}

// Put the dialog in the middle of the main window's frame, kept inside that screen's work area.
//
// On X11 the window manager decides where a window really goes: it places and may move, resize or
// maximize the main window after it is mapped, and many window managers (minimal, tiling and
// some floating ones) ignore the position requested before a dialog is mapped and place the
// dialog themselves, reporting the result only afterwards. So besides centring before exec() and
// in showEvent(), the dialog keeps itself centred for a short window after it is shown
// (startKeepingCentered): it centres again once its own window is exposed and whenever the main
// window's frame changes or the dialog is moved somewhere else by the window manager. The
// tracking stops when that window ends, when the user moves the dialog, or when it closes, so
// nothing keeps running afterwards.
void WelcomeDialog::centerOverParent() {
    const QRect target = parentFrame();
    if (target.isEmpty()) return;
    // Before the dialog is mapped its frame size is unknown; the client size is a close start,
    // and the later passes use the real frame size.
    QSize sz = isVisible() && !frameGeometry().isEmpty() ? frameGeometry().size() : size();
    if (sz.isEmpty()) sz = sizeHint().expandedTo(minimumSize());
    QRect r(QPoint(0, 0), sz);
    r.moveCenter(target.center());
    // The screen the main window is on: on multi-monitor setups QWidget::screen() can lag behind
    // the window's actual position, so look the screen up from the target centre first.
    QWidget *p = parentWidget() ? parentWidget()->window() : nullptr;
    const QScreen *scr = QGuiApplication::screenAt(target.center());
    if (!scr && p) scr = p->screen();
    if (!scr) scr = screen();
    if (scr) {
        const QRect avail = scr->availableGeometry();
        if (r.width() <= avail.width()) r.moveLeft(qBound(avail.left(), r.left(), avail.right() - r.width() + 1));
        else r.moveLeft(avail.left());
        if (r.height() <= avail.height()) r.moveTop(qBound(avail.top(), r.top(), avail.bottom() - r.height() + 1));
        else r.moveTop(avail.top());
    }
    m_placedFrame = r.topLeft();
    m_havePlaced = true;
    if (frameGeometry().topLeft() == r.topLeft() && isVisible()) return;
    m_placing = true;
    move(r.topLeft());   // for a window, move() positions the frame (including decorations)
    m_placing = false;
}

void WelcomeDialog::scheduleRecenter() {
    if (!m_keepCentered || m_recenterQueued) return;
    m_recenterQueued = true;
    QTimer::singleShot(0, this, [this] {
        m_recenterQueued = false;
        if (m_keepCentered && isVisible()) centerOverParent();
    });
}

void WelcomeDialog::startKeepingCentered() {
    m_keepCentered = true;
    m_corrections = 0;
    if (QWidget *p = parentWidget() ? parentWidget()->window() : nullptr) {
        m_watchedParent = p;
        p->installEventFilter(this);
    }
    if (QWindow *wh = windowHandle()) {
        m_watchedWindow = wh;
        wh->installEventFilter(this);
    }
    QTimer::singleShot(0, this, [this] { if (m_keepCentered) centerOverParent(); });
    // The placement window: long enough for a slow window manager to finish placing and
    // decorating both windows, short enough that the user has not started moving the dialog.
    QTimer::singleShot(kPlacementWindowMs, this, [this] {
        if (m_keepCentered) centerOverParent();
        stopKeepingCentered();
    });
}

void WelcomeDialog::stopKeepingCentered() {
    m_keepCentered = false;
    if (m_watchedParent) m_watchedParent->removeEventFilter(this);
    if (m_watchedWindow) m_watchedWindow->removeEventFilter(this);
    m_watchedParent = nullptr;
    m_watchedWindow = nullptr;
}

void WelcomeDialog::showEvent(QShowEvent *e) {
    QDialog::showEvent(e);
    // The window manager has now added the frame, so the frame size is known.
    centerOverParent();
    startKeepingCentered();
}

void WelcomeDialog::hideEvent(QHideEvent *e) {
    stopKeepingCentered();
    QDialog::hideEvent(e);
}

void WelcomeDialog::moveEvent(QMoveEvent *e) {
    QDialog::moveEvent(e);
    if (!m_keepCentered || m_placing || !m_havePlaced) return;
    if (QGuiApplication::mouseButtons() != Qt::NoButton) {
        // the user is dragging the dialog: leave it where they put it
        stopKeepingCentered();
        return;
    }
    // Moved by the window manager (e.g. its own placement applied after mapping).
    if (frameGeometry().topLeft() != m_placedFrame && m_corrections < 20) {
        ++m_corrections;
        scheduleRecenter();
    }
}

bool WelcomeDialog::eventFilter(QObject *o, QEvent *e) {
    if (m_keepCentered) {
        if (o == m_watchedParent) {
            switch (e->type()) {
            case QEvent::Move:
            case QEvent::Resize:
            case QEvent::WindowStateChange:
            case QEvent::Show:
                // The main window was placed / moved / resized / maximized by the window manager.
                scheduleRecenter();
                break;
            default:
                break;
            }
        } else if (o == m_watchedWindow && e->type() == QEvent::Expose) {
            if (m_watchedWindow && m_watchedWindow->isExposed()) scheduleRecenter();
        }
    }
    return QDialog::eventFilter(o, e);
}

void WelcomeDialog::run(QWidget *parent, bool firstRun) {
    WelcomeDialog dlg(parent ? parent->window() : nullptr, firstRun);
    dlg.adjustSize();
    dlg.centerOverParent();
    dlg.exec();
    dlg.stopKeepingCentered();
    if (!dlg.m_finished) dlg.finish(firstRun); // closed some other way
}

namespace {
// Opens the welcome dialog once the main window is really on screen where the window manager
// put it. On X11 QWidget::show() only sends a map request: the window manager places, moves,
// resizes or maximizes the window afterwards and reports it with ConfigureNotify, which Qt turns
// into the frame geometry. Opening the dialog on the next event-loop turn (singleShot(0)) often
// happens before that, so it would be centred over the main window's requested position (e.g.
// 0,0) instead of where it ends up. The first expose means the window is mapped and its
// placement is known; a short settle lets a maximize / move that follows right after land too.
class WelcomeOpener : public QObject {
public:
    WelcomeOpener(QWidget *parent, bool firstRun) : QObject(parent), m_parent(parent), m_firstRun(firstRun) {
        QWindow *wh = parent ? parent->windowHandle() : nullptr;
        if (wh) {
            m_window = wh;
            wh->installEventFilter(this);
            if (wh->isExposed()) settle();
        } else {
            settle();
        }
        QTimer::singleShot(kFallbackMs, this, [this] { open(); });
    }

protected:
    bool eventFilter(QObject *o, QEvent *e) override {
        if (o == m_window && e->type() == QEvent::Expose && m_window && m_window->isExposed()) settle();
        return QObject::eventFilter(o, e);
    }

private:
    static constexpr int kSettleMs = 60;
    static constexpr int kFallbackMs = 250;

    void settle() {
        if (m_settling || m_opened) return;
        m_settling = true;
        QTimer::singleShot(kSettleMs, this, [this] { open(); });
    }
    void open() {
        if (m_opened) return;
        m_opened = true;
        if (m_window) m_window->removeEventFilter(this);
        QWidget *p = m_parent;
        const bool firstRun = m_firstRun;
        deleteLater();
        if (p) WelcomeDialog::run(p, firstRun);
    }

    QPointer<QWidget> m_parent;
    QPointer<QWindow> m_window;
    bool m_firstRun = false;
    bool m_settling = false;
    bool m_opened = false;
};
} // namespace

void WelcomeDialog::runWhenParentPlaced(QWidget *parent, bool firstRun) {
    QWidget *top = parent ? parent->window() : nullptr;
    if (!top) { run(parent, firstRun); return; }
    new WelcomeOpener(top, firstRun);   // owned by the main window, deletes itself after opening
}
