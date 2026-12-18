#pragma once
#include <QDialog>
#include <QPointer>
#include "AppState.h"

class QComboBox;
class QCheckBox;
class QLabel;
class ColorButton;
class QWindow;

// First-run welcome screen: pick the interface theme (and the other Themes-tab appearance
// settings) with a live preview on the main window behind it. Shown once, the first time the
// application starts with no settings of its own, or on demand with --welcome.
class WelcomeDialog : public QDialog {
    Q_OBJECT
public:
    // firstRun: the automatic first-launch showing (closing keeps the previewed choices);
    // otherwise opened by --welcome, where Cancel / closing restores the previous settings.
    explicit WelcomeDialog(QWidget *parent, bool firstRun);

    // QSettings key (top level, outside the "prefs" group so Export / Import Settings and
    // Restore Defaults never touch it).
    static QString settingsKey() { return QStringLiteral("ui/welcomeShown"); }
    static bool wasShown();
    static void markShown();
    // True when this launch should show the welcome screen automatically: not shown before and
    // no stored preferences (an upgrade of an existing installation is not a first run; it is
    // marked as shown instead).
    static bool isFirstRun();
    // Whether this launch shows the welcome screen. forced (--welcome) always does; otherwise only
    // on a first run, and never for automated / headless runs (a --screenshot capture, the
    // offscreen platform) or startup-timing runs, which a modal dialog would block.
    static bool shouldShow(bool forced, bool screenshot, bool startupTrace, const QString &platformName);
    // Show the dialog modally over the main window, then record that it has been shown.
    static void run(QWidget *parent, bool firstRun);
    // Startup: open the dialog modally once the main window has been mapped and placed by the
    // window manager (first expose, plus a short settle time), so it is centred over the main
    // window's real position. Falls back to opening after a short timeout.
    static void runWhenParentPlaced(QWidget *parent, bool firstRun);

protected:
    void reject() override;   // Esc / window close
    void showEvent(QShowEvent *e) override;
    void hideEvent(QHideEvent *e) override;
    void moveEvent(QMoveEvent *e) override;
    bool eventFilter(QObject *o, QEvent *e) override;
    void accept() override;   // Continue

private:
    void fillThemeCombo(const QString &select);
    void preview();
    void syncPasteboard();
    void syncAccent();
    void finish(bool keep);
    void centerOverParent();
    void scheduleRecenter();
    void startKeepingCentered();
    void stopKeepingCentered();
    QRect parentFrame() const;

    bool m_firstRun = false;
    bool m_loading = false;
    bool m_finished = false;
    Prefs m_original;
    QComboBox *m_theme = nullptr;
    QCheckBox *m_followSystem = nullptr, *m_accentOverride = nullptr, *m_pasteboardOverride = nullptr;
    QCheckBox *m_systemIcons = nullptr;
    ColorButton *m_accent = nullptr, *m_pasteboard = nullptr;

    // Startup placement tracking (see centerOverParent).
    bool m_keepCentered = false;     // still in the initial placement window
    bool m_recenterQueued = false;
    bool m_placing = false;          // inside our own move()
    QPoint m_placedFrame;            // frame top-left we last asked for
    bool m_havePlaced = false;
    int m_corrections = 0;
    QPointer<QWidget> m_watchedParent;
    QPointer<QWindow> m_watchedWindow;
};
