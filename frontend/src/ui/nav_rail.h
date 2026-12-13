#pragma once
// The command center's navigation sidebar (0.3.0). It drives the window's
// QTabWidget (whose own tab bar is hidden), so everything that follows the
// current tab (Ctrl+F on the Dashboard, snapshot names, tests) still works.
//
// - Collapsed (default): a narrow rail, one icon per page; the tooltip names
//   the page. Expanded: icon + page name. The toggle at the top switches;
//   the window remembers the state (client.ini `ui/nav_expanded`).
// - Icons are loaded by file name from a folder (default the `:/nav`
//   resource, built from frontend/resources/nav/*.png): white-on-transparent
//   PNGs, tinted to the text colour (accent when selected). A missing file
//   gets a text monogram in a rounded square instead.
// - Every item is a focusable button with an accessible name.
// Pure UI: sends nothing to the backend or the game.

#include <QAbstractButton>
#include <QColor>
#include <QHash>
#include <QImage>
#include <QList>
#include <QPixmap>
#include <QWidget>

class QTabWidget;
class QVBoxLayout;

namespace qs::ui {

// Rail colours for a dark or light palette. `text` and `accent` are at least
// 4.5:1 against `rail`, `hover` and `selected` (tst_nav_rail checks).
struct NavColors {
    QColor rail, border, hover, selected, text, accent, monogramFill;
};
NavColors navColors(bool dark);

// A white-on-transparent icon recoloured to `color` (only its alpha is
// kept), `px` logical pixels square at device pixel ratio `dpr`.
QPixmap tintedPixmap(const QImage &white, const QColor &color, int px, qreal dpr);

class NavButton : public QAbstractButton {
    Q_OBJECT
public:
    NavButton(const QString &name, const QString &iconName, const QString &monogram, QWidget *parent = nullptr);

    QString name() const { return m_name; }
    QString iconName() const { return m_iconName; }
    QString monogram() const { return m_monogram; }
    // From `dir`/`iconName`; a null image when missing (monogram then).
    void loadIcon(const QString &dir);
    // Changes the icon file and monogram (the toggle's expand / collapse).
    void setGlyph(const QString &iconName, const QString &monogram, const QString &dir);
    bool hasIcon() const { return !m_source.isNull(); }
    void setExpanded(bool expanded);
    void setShortcutText(const QString &text); // "Ctrl+1", for the tooltip
    // Rendered icon (tinted image or monogram) for tests.
    QPixmap iconPixmap(bool selected) const;

    QSize sizeHint() const override;
    QSize minimumSizeHint() const override { return sizeHint(); }

protected:
    void paintEvent(QPaintEvent *event) override;
    void enterEvent(QEnterEvent *event) override;
    void leaveEvent(QEvent *event) override;
    void focusInEvent(QFocusEvent *event) override;
    void focusOutEvent(QFocusEvent *event) override;

private:
    void refreshTooltip();
    int iconPx() const;

    QString m_name;
    QString m_iconName;
    QString m_monogram;
    QString m_shortcut;
    QImage m_source;
    bool m_expanded = false;
    bool m_keyboardFocus = false; // the ring shows for Tab focus, not mouse or window activation
    mutable QHash<QString, QPixmap> m_cache;
};

class NavRail : public QWidget {
    Q_OBJECT
public:
    static constexpr int kCollapsedWidth = 56; // logical px, at 100 % scaling
    static constexpr int kMaxPages = 9;         // Ctrl+1 … Ctrl+9

    explicit NavRail(QTabWidget *pages, QWidget *parent = nullptr);

    // Where the icon PNGs are (default ":/nav"); reloads them.
    void setIconDir(const QString &dir);
    QString iconDir() const { return m_iconDir; }
    // Rebuilds the page items from the tab widget (after a tab is added).
    void syncPages();

    bool isExpanded() const { return m_expanded; }
    void setExpanded(bool expanded);
    void toggle() { setExpanded(!m_expanded); }
    int expandedWidth() const;

    int pageCount() const { return m_pageButtons.size(); }
    NavButton *pageButton(int index) const { return m_pageButtons.value(index); }
    NavButton *toggleButton() const { return m_toggle; }
    NavButton *helpButton() const { return m_help; }
    NavButton *settingsButton() const { return m_settings; }

    // "Price checks" → "nav-price-checks.png"; "Dashboard" → "D".
    static QString iconFileFor(const QString &name);
    static QString monogramFor(const QString &name);

signals:
    void expandedChanged(bool expanded);
    void helpRequested();
    void settingsRequested();

protected:
    void paintEvent(QPaintEvent *event) override;

private:
    void showCurrent(int index);
    void applyWidth();
    void refreshToggle();

    QTabWidget *m_pages;
    QVBoxLayout *m_pageBox;
    QString m_iconDir = QStringLiteral(":/nav");
    bool m_expanded = false;
    NavButton *m_toggle;
    NavButton *m_help;
    NavButton *m_settings;
    QList<NavButton *> m_pageButtons;
};

} // namespace qs::ui
