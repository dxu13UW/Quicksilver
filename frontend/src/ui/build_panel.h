#pragma once
// The "Build" page (0.3.0; PROTOCOL "Builds: Path of Building") and the
// "Passive tree" work-in-progress page.
//
// Build: pick a saved Path of Building build (build.list) or paste an export
// code / pobb.in / pastebin link (build.load); then the header (name, class,
// level, main skill, Open in Path of Building, Copy PoB code), the passive
// tree stages (with what each stage adds, highlighted), the gear per item set
// with an inline price per item (BuildController: one price.request at a
// time, never the overlay or the game), and the notes.
// Build and user strings are only ever plain text.

#include <QColor>
#include <QProcessEnvironment>
#include <QWidget>

#include <functional>

class QComboBox;
class QFrame;
class QLabel;
class QLineEdit;
class QListWidget;
class QPlainTextEdit;
class QPushButton;
class QTableWidget;
class QToolButton;
class QTreeWidget;
class QUrl;

namespace qs {

class BuildController;
class CurrencyIcons;

namespace ui {
// Item name colours per rarity, ≥ 4.5:1 on the table backgrounds of the
// light and dark palettes. Unknown rarities: invalid QColor (default text).
QColor rarityColor(const QString &rarity, bool dark);
} // namespace ui

class BuildPanel : public QWidget {
    Q_OBJECT
public:
    enum GearColumn { SlotCol, ItemCol, PriceCol, ActionCol, GearColumnCount };

    using ExeFinder = std::function<QString()>;
    using Launcher = std::function<bool(const QString &exe)>;
    using UrlOpener = std::function<bool(const QUrl &)>;

    explicit BuildPanel(BuildController *controller, QWidget *parent = nullptr);

    void setCurrencyIcons(CurrencyIcons *icons);
    // Tests: where Path of Building is (default: build::findPathOfBuilding),
    // how it's started (default: QProcess::startDetached, no arguments) and
    // how trade links open (default: QDesktopServices).
    void setExeFinder(ExeFinder finder);
    void setLauncher(Launcher launcher) { m_launch = std::move(launcher); }
    void setUrlOpener(UrlOpener opener) { m_openUrl = std::move(opener); }

    // For tests and snapshots.
    QComboBox *savedCombo() const { return m_saved; }
    QPushButton *loadSavedButton() const { return m_loadSaved; }
    QPushButton *refreshButton() const { return m_refresh; }
    QLineEdit *pasteEdit() const { return m_paste; }
    QPushButton *loadPastedButton() const { return m_loadPasted; }
    QLabel *noFolderLabel() const { return m_noFolder; }
    QString statusTitle() const;
    QString statusBody() const;
    bool contentShown() const;
    QLabel *nameLabel() const { return m_name; }
    QLabel *headerLabel() const { return m_header; }
    QPushButton *openPobButton() const { return m_openPob; }
    QPushButton *copyCodeButton() const { return m_copy; }
    QLabel *copiedLabel() const { return m_copied; }
    QListWidget *stageList() const { return m_stages; }
    QLabel *stageSummaryLabel() const { return m_stageSummary; }
    QLabel *treeNote() const { return m_treeNote; }
    QTreeWidget *stageDetails() const { return m_details; }
    QComboBox *itemSetCombo() const { return m_sets; }
    QPushButton *priceAllButton() const { return m_priceAll; }
    QTableWidget *gearTable() const { return m_gear; }
    QPushButton *priceButton(int row) const;
    QPushButton *tradeButton(int row) const;
    QToolButton *notesToggle() const { return m_notesToggle; }
    QPlainTextEdit *notesView() const { return m_notes; }

    // "New in this stage" group's title in the details tree.
    static QString newInStageTitle();

private:
    void showList();
    void showBuild();
    void showStage(int index);
    void showItemSet(int index);
    void showPrice(int set, int item);
    void refreshPob();
    int currentSet() const;

    BuildController *m_controller;
    CurrencyIcons *m_icons = nullptr;
    ExeFinder m_findExe;
    Launcher m_launch;
    UrlOpener m_openUrl;
    QString m_pobExe;

    QComboBox *m_saved;
    QPushButton *m_loadSaved;
    QPushButton *m_refresh;
    QLabel *m_noFolder;
    QWidget *m_savedRow;
    QLineEdit *m_paste;
    QPushButton *m_loadPasted;
    QFrame *m_status;
    QLabel *m_statusTitle;
    QLabel *m_statusBody;
    QWidget *m_content;
    QLabel *m_name;
    QLabel *m_header;
    QPushButton *m_openPob;
    QPushButton *m_copy;
    QLabel *m_copied;
    QListWidget *m_stages;
    QLabel *m_stageSummary;
    QLabel *m_treeNote;
    QTreeWidget *m_details;
    QComboBox *m_sets;
    QPushButton *m_priceAll;
    QTableWidget *m_gear;
    QToolButton *m_notesToggle;
    QPlainTextEdit *m_notes;
};

// "Passive tree" (work in progress): a card and a button to the Build page.
class PassiveTreeWipPage : public QWidget {
    Q_OBJECT
public:
    explicit PassiveTreeWipPage(QWidget *parent = nullptr);
    QPushButton *goToBuildButton() const { return m_go; }
    static QString message();

signals:
    void goToBuildRequested();

private:
    QPushButton *m_go;
};

} // namespace qs
