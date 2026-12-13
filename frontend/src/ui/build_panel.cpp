#include "ui/build_panel.h"

#include "core/build_controller.h"
#include "core/build_data.h"
#include "core/price_result.h"
#include "ui/currency_text.h"
#include "ui/text_tone.h"

#include <QApplication>
#include <QClipboard>
#include <QComboBox>
#include <QDesktopServices>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFrame>
#include <QGroupBox>
#include <QGuiApplication>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QListWidget>
#include <QPlainTextEdit>
#include <QProcess>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSplitter>
#include <QTableWidget>
#include <QTimer>
#include <QToolButton>
#include <QTreeWidget>
#include <QUrl>
#include <QVBoxLayout>

namespace qs {

namespace ui {
QColor rarityColor(const QString &rarity, bool dark)
{
    struct Pair {
        const char *name;
        QRgb dark, light;
    };
    static const Pair table[] = {
        {"unique", 0xe0a064, 0x8a4a12},   {"rare", 0xe8d56e, 0x6f5c00},     {"magic", 0x93aeff, 0x2f4fbf},
        {"gem", 0x4cc9b8, 0x0f6e63},      {"currency", 0xcfc39e, 0x625630}, {"divination_card", 0xb7c6d6, 0x3d5068},
    };
    for (const Pair &p : table)
        if (rarity == QLatin1String(p.name))
            return QColor(dark ? p.dark : p.light);
    return {};
}
} // namespace ui

namespace {
using Phase = BuildController::ItemPrice::Phase;

QLabel *plainLabel(const QString &text = QString())
{
    auto *l = new QLabel(text);
    l->setTextFormat(Qt::PlainText);
    return l;
}

QString priceCell(const BuildController::ItemPrice &p, QString *tip)
{
    switch (p.phase) {
    case Phase::None: return QString();
    case Phase::Queued: *tip = QStringLiteral("Waits for the price before it"); return QStringLiteral("In line…");
    case Phase::Sending: return QStringLiteral("Checking…");
    case Phase::Pending: *tip = price::pendingText(p.pending); return QStringLiteral("Queued…");
    case Phase::Failed: {
        if (p.errorCode == QLatin1String("no_item_text")) {
            *tip = QStringLiteral("Path of Building has no item text for this slot.");
            return QStringLiteral("Can't price");
        }
        const price::ErrorText e = price::errorText(p.errorCode, p.errorMessage);
        *tip = e.body;
        return e.title;
    }
    case Phase::Done: break;
    }
    const price::Result &r = p.result;
    switch (r.status) {
    case price::Status::Priced: {
        QStringList meta{price::sourceText(r.source), price::confidenceText(r.confidence)};
        if (r.listingCount)
            meta << price::listingText(r.listingCount);
        meta.removeAll(QString());
        *tip = price::isFloor(r) ? price::floorNoteText(r) : meta.join(QStringLiteral(" · "));
        return price::estimateText(r);
    }
    case price::Status::TradeLink: *tip = price::tradeLinkReasonText(r.reason); break;
    case price::Status::NoMatches: *tip = r.message; break;
    default: *tip = r.message; break;
    }
    return price::statusLabel(r.status);
}
} // namespace

BuildPanel::BuildPanel(BuildController *controller, QWidget *parent) : QWidget(parent), m_controller(controller)
{
    m_findExe = [] {
        return build::findPathOfBuilding(QProcessEnvironment::systemEnvironment(),
                                         [](const QString &p) { return QFileInfo(p).isFile(); });
    };
    m_launch = [](const QString &exe) {
        // No arguments, nothing sent to it afterwards (PROTOCOL "Opening PoB").
        return QProcess::startDetached(exe, {}, QFileInfo(exe).absolutePath());
    };
    m_openUrl = [](const QUrl &url) { return QDesktopServices::openUrl(url); };

    auto *heading = plainLabel(QStringLiteral("Build"));
    QFont hf = heading->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    heading->setFont(hf);
    heading->setObjectName(QStringLiteral("buildHeading"));
    auto *intro = plainLabel(QStringLiteral("Load a build from Path of Building to see its passive tree stages and "
                                            "gear, and price the gear."));
    intro->setWordWrap(true);
    intro->setStyleSheet(ui::toneStyle(ui::Tone::Muted));

    // --- source: saved builds ---
    m_saved = new QComboBox;
    m_saved->setObjectName(QStringLiteral("buildSaved"));
    m_saved->setAccessibleName(QStringLiteral("Saved builds"));
    m_saved->setSizeAdjustPolicy(QComboBox::AdjustToMinimumContentsLengthWithIcon);
    m_saved->setMinimumContentsLength(24);
    m_loadSaved = new QPushButton(QStringLiteral("Load"));
    m_loadSaved->setObjectName(QStringLiteral("buildLoadSaved"));
    m_refresh = new QPushButton(QStringLiteral("Refresh"));
    m_refresh->setObjectName(QStringLiteral("buildRefresh"));
    m_refresh->setToolTip(QStringLiteral("Read Path of Building's saved builds again"));
    m_savedRow = new QWidget;
    {
        auto *row = new QHBoxLayout(m_savedRow);
        row->setContentsMargins(0, 0, 0, 0);
        auto *label = plainLabel(QStringLiteral("Saved builds"));
        label->setBuddy(m_saved);
        row->addWidget(label);
        row->addWidget(m_saved, 1);
        row->addWidget(m_loadSaved);
        row->addWidget(m_refresh);
    }
    m_noFolder = plainLabel(QStringLiteral("Path of Building's saved builds folder wasn't found. Paste an export "
                                           "code or a pobb.in link instead."));
    m_noFolder->setObjectName(QStringLiteral("buildNoFolder"));
    m_noFolder->setWordWrap(true);
    m_noFolder->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    m_noFolder->hide();

    // --- source: paste ---
    m_paste = new QLineEdit;
    m_paste->setObjectName(QStringLiteral("buildPaste"));
    m_paste->setAccessibleName(QStringLiteral("Export code or link"));
    m_paste->setPlaceholderText(QStringLiteral("Export code, or a pobb.in / pastebin.com link"));
    m_paste->setClearButtonEnabled(true);
    m_loadPasted = new QPushButton(QStringLiteral("Load"));
    m_loadPasted->setObjectName(QStringLiteral("buildLoadPasted"));
    auto *pasteRow = new QHBoxLayout;
    {
        auto *label = plainLabel(QStringLiteral("Paste code or link"));
        label->setBuddy(m_paste);
        pasteRow->addWidget(label);
        pasteRow->addWidget(m_paste, 1);
        pasteRow->addWidget(m_loadPasted);
    }

    // --- status (loading / errors) ---
    m_status = new QFrame;
    m_status->setObjectName(QStringLiteral("buildStatus"));
    m_statusTitle = plainLabel();
    m_statusTitle->setObjectName(QStringLiteral("buildStatusTitle"));
    QFont bf = m_statusTitle->font();
    bf.setBold(true);
    m_statusTitle->setFont(bf);
    m_statusBody = plainLabel();
    m_statusBody->setObjectName(QStringLiteral("buildStatusBody"));
    m_statusBody->setWordWrap(true);
    m_statusBody->setTextInteractionFlags(Qt::TextSelectableByMouse);
    {
        auto *box = new QVBoxLayout(m_status);
        box->setContentsMargins(0, 4, 0, 4);
        box->addWidget(m_statusTitle);
        box->addWidget(m_statusBody);
    }

    // --- content: header ---
    m_name = plainLabel();
    m_name->setObjectName(QStringLiteral("buildName"));
    QFont nf = m_name->font();
    nf.setPointSizeF(nf.pointSizeF() * 1.2);
    nf.setBold(true);
    m_name->setFont(nf);
    m_header = plainLabel();
    m_header->setObjectName(QStringLiteral("buildHeader"));
    m_header->setWordWrap(true);
    m_openPob = new QPushButton(QStringLiteral("Open in Path of Building"));
    m_openPob->setObjectName(QStringLiteral("buildOpenPob"));
    m_copy = new QPushButton(QStringLiteral("Copy PoB code"));
    m_copy->setObjectName(QStringLiteral("buildCopyCode"));
    m_copy->setToolTip(QStringLiteral("Copies the build's export code; paste it in Path of Building's "
                                      "Import/Export Build"));
    m_copied = plainLabel(QStringLiteral("Copied"));
    m_copied->setObjectName(QStringLiteral("buildCopied"));
    m_copied->setStyleSheet(ui::toneStyle(ui::Tone::Green));
    m_copied->hide();
    auto *headRow = new QHBoxLayout;
    {
        auto *names = new QVBoxLayout;
        names->addWidget(m_name);
        names->addWidget(m_header);
        headRow->addLayout(names, 1);
        headRow->addWidget(m_copied, 0, Qt::AlignVCenter);
        headRow->addWidget(m_copy, 0, Qt::AlignVCenter);
        headRow->addWidget(m_openPob, 0, Qt::AlignVCenter);
    }

    // --- stages ---
    m_stages = new QListWidget;
    m_stages->setObjectName(QStringLiteral("buildStages"));
    m_stages->setAccessibleName(QStringLiteral("Passive tree stages"));
    m_stages->setMaximumHeight(150);
    m_stageSummary = plainLabel();
    m_stageSummary->setObjectName(QStringLiteral("buildStageSummary"));
    m_stageSummary->setWordWrap(true);
    m_treeNote = plainLabel(QStringLiteral("Node names unavailable (passive tree data couldn't be downloaded)."));
    m_treeNote->setObjectName(QStringLiteral("buildTreeNote"));
    m_treeNote->setWordWrap(true);
    m_treeNote->setStyleSheet(ui::toneStyle(ui::Tone::Amber));
    m_treeNote->hide();
    m_details = new QTreeWidget;
    m_details->setObjectName(QStringLiteral("buildStageDetails"));
    m_details->setAccessibleName(QStringLiteral("Stage details"));
    m_details->setHeaderHidden(true);
    m_details->setRootIsDecorated(true);
    m_details->setSelectionMode(QAbstractItemView::NoSelection);
    m_details->setFocusPolicy(Qt::StrongFocus);
    auto *treeBox = new QGroupBox(QStringLiteral("Passive tree stages"));
    {
        auto *v = new QVBoxLayout(treeBox);
        v->addWidget(m_stages);
        v->addWidget(m_stageSummary);
        v->addWidget(m_treeNote);
        v->addWidget(m_details, 1);
    }

    // --- gear ---
    m_sets = new QComboBox;
    m_sets->setObjectName(QStringLiteral("buildItemSets"));
    m_sets->setAccessibleName(QStringLiteral("Item set"));
    m_priceAll = new QPushButton(QStringLiteral("Price all"));
    m_priceAll->setObjectName(QStringLiteral("buildPriceAll"));
    m_priceAll->setToolTip(QStringLiteral("Prices the set's items one after another"));
    m_gear = new QTableWidget(0, GearColumnCount);
    m_gear->setObjectName(QStringLiteral("buildGear"));
    m_gear->setHorizontalHeaderLabels({QStringLiteral("Slot"), QStringLiteral("Item"), QStringLiteral("Price"), QString()});
    m_gear->verticalHeader()->hide();
    m_gear->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_gear->setSelectionMode(QAbstractItemView::NoSelection);
    m_gear->setWordWrap(false);
    m_gear->horizontalHeader()->setSectionResizeMode(SlotCol, QHeaderView::ResizeToContents);
    m_gear->horizontalHeader()->setSectionResizeMode(ItemCol, QHeaderView::Stretch);
    m_gear->horizontalHeader()->setSectionResizeMode(PriceCol, QHeaderView::ResizeToContents);
    m_gear->horizontalHeader()->setSectionResizeMode(ActionCol, QHeaderView::ResizeToContents);
    auto *gearBox = new QGroupBox(QStringLiteral("Gear"));
    {
        auto *v = new QVBoxLayout(gearBox);
        auto *row = new QHBoxLayout;
        auto *label = plainLabel(QStringLiteral("Item set"));
        label->setBuddy(m_sets);
        row->addWidget(label);
        row->addWidget(m_sets, 1);
        row->addWidget(m_priceAll);
        v->addLayout(row);
        v->addWidget(m_gear, 1);
    }

    auto *split = new QSplitter(Qt::Horizontal);
    split->setObjectName(QStringLiteral("buildSplit"));
    split->setChildrenCollapsible(false);
    split->addWidget(treeBox);
    split->addWidget(gearBox);
    split->setStretchFactor(0, 1);
    split->setStretchFactor(1, 2);

    // --- notes ---
    m_notesToggle = new QToolButton;
    m_notesToggle->setObjectName(QStringLiteral("buildNotesToggle"));
    m_notesToggle->setText(QStringLiteral("Notes"));
    m_notesToggle->setCheckable(true);
    m_notesToggle->setToolButtonStyle(Qt::ToolButtonTextBesideIcon);
    m_notesToggle->setArrowType(Qt::RightArrow);
    m_notesToggle->setAutoRaise(true);
    m_notes = new QPlainTextEdit;
    m_notes->setObjectName(QStringLiteral("buildNotes"));
    m_notes->setReadOnly(true);
    m_notes->setMaximumHeight(180);
    m_notes->hide();
    connect(m_notesToggle, &QToolButton::toggled, this, [this](bool on) {
        m_notesToggle->setArrowType(on ? Qt::DownArrow : Qt::RightArrow);
        m_notes->setVisible(on);
    });

    m_content = new QWidget;
    m_content->setObjectName(QStringLiteral("buildContent"));
    {
        auto *v = new QVBoxLayout(m_content);
        v->setContentsMargins(0, 0, 0, 0);
        v->addLayout(headRow);
        v->addWidget(split, 1);
        v->addWidget(m_notesToggle, 0, Qt::AlignLeft);
        v->addWidget(m_notes);
    }
    m_content->hide();

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(heading);
    layout->addWidget(intro);
    layout->addWidget(m_savedRow);
    layout->addWidget(m_noFolder);
    layout->addLayout(pasteRow);
    layout->addWidget(m_status);
    layout->addWidget(m_content, 1);
    layout->addStretch(0);

    connect(m_loadSaved, &QPushButton::clicked, this, [this] {
        const QString id = m_saved->currentData().toString();
        if (!id.isEmpty())
            m_controller->loadSaved(id);
    });
    connect(m_refresh, &QPushButton::clicked, m_controller, &BuildController::refreshList);
    auto loadPasted = [this] {
        if (!m_controller->loadPasted(m_paste->text())) {
            m_status->show();
            m_statusTitle->setText(QStringLiteral("Nothing to load"));
            m_statusBody->setText(QStringLiteral("Paste a Path of Building export code or a pobb.in / pastebin.com "
                                                 "link first."));
            m_statusBody->setStyleSheet(ui::toneStyle(ui::Tone::Red));
        }
    };
    connect(m_loadPasted, &QPushButton::clicked, this, loadPasted);
    connect(m_paste, &QLineEdit::returnPressed, this, loadPasted);
    connect(m_openPob, &QPushButton::clicked, this, [this] {
        refreshPob();
        if (!m_pobExe.isEmpty())
            m_launch(m_pobExe);
    });
    connect(m_copy, &QPushButton::clicked, this, [this] {
        const QString code = m_controller->build().exportCode;
        if (code.isEmpty())
            return;
        QGuiApplication::clipboard()->setText(code);
        m_copied->show();
        QTimer::singleShot(2500, m_copied, &QWidget::hide); // UI only
    });
    connect(m_stages, &QListWidget::currentRowChanged, this, &BuildPanel::showStage);
    connect(m_sets, &QComboBox::currentIndexChanged, this, &BuildPanel::showItemSet);
    connect(m_priceAll, &QPushButton::clicked, this, [this] { m_controller->priceAll(currentSet()); });

    connect(m_controller, &BuildController::listChanged, this, &BuildPanel::showList);
    connect(m_controller, &BuildController::buildChanged, this, &BuildPanel::showBuild);
    connect(m_controller, &BuildController::priceChanged, this, &BuildPanel::showPrice);

    refreshPob();
    showList();
    showBuild();
}

void BuildPanel::setCurrencyIcons(CurrencyIcons *icons)
{
    m_icons = icons;
    ui::attachCurrencyIcons(m_gear, icons);
}

void BuildPanel::setExeFinder(ExeFinder finder)
{
    m_findExe = std::move(finder);
    refreshPob();
}

void BuildPanel::refreshPob()
{
    m_pobExe = m_findExe ? m_findExe() : QString();
    const bool found = !m_pobExe.isEmpty();
    m_openPob->setEnabled(found);
    m_openPob->setToolTip(found ? QStringLiteral("Starts Path of Building (%1)").arg(QDir::toNativeSeparators(m_pobExe))
                                : QStringLiteral("Path of Building isn't installed"));
}

QString BuildPanel::statusTitle() const { return m_status->isHidden() ? QString() : m_statusTitle->text(); }
QString BuildPanel::statusBody() const { return m_status->isHidden() ? QString() : m_statusBody->text(); }
bool BuildPanel::contentShown() const { return !m_content->isHidden(); }

QString BuildPanel::newInStageTitle() { return QStringLiteral("New in this stage"); }

void BuildPanel::showList()
{
    using LS = BuildController::ListState;
    const LS state = m_controller->listState();
    const build::SavedList &list = m_controller->savedList();
    const QString keep = m_saved->currentData().toString();
    m_saved->clear();
    for (const build::SavedBuild &s : list.builds)
        m_saved->addItem(build::savedLabel(s), s.id);
    const int again = m_saved->findData(keep);
    if (again >= 0)
        m_saved->setCurrentIndex(again);
    const bool noFolder = state == LS::Ready && !list.hasFolder;
    m_noFolder->setVisible(noFolder);
    m_savedRow->setVisible(!noFolder);
    if (state == LS::Loading) {
        m_saved->setPlaceholderText(QStringLiteral("Reading saved builds…"));
    } else if (state == LS::Failed) {
        m_saved->setPlaceholderText(m_controller->listErrorCode() == QLatin1String("not_connected")
                                        ? QStringLiteral("Waiting for the backend")
                                        : QStringLiteral("Couldn't read the saved builds"));
    } else {
        m_saved->setPlaceholderText(list.builds.isEmpty() ? QStringLiteral("No saved builds in %1")
                                                                .arg(QDir::toNativeSeparators(list.folder))
                                                          : QString());
    }
    m_saved->setEnabled(!list.builds.isEmpty());
    m_loadSaved->setEnabled(!list.builds.isEmpty());
    m_saved->setToolTip(list.hasFolder ? QDir::toNativeSeparators(list.folder) : QString());
}

void BuildPanel::showBuild()
{
    using LS = BuildController::LoadState;
    const LS state = m_controller->loadState();
    m_status->setVisible(state == LS::Loading || state == LS::Failed);
    if (state == LS::Loading) {
        m_statusTitle->setText(QStringLiteral("Loading %1…").arg(m_controller->loadingWhat()));
        m_statusBody->setText(QStringLiteral("Reading the build. A link is fetched first, which can take a few "
                                             "seconds."));
        m_statusBody->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    } else if (state == LS::Failed) {
        const build::ErrorText e = build::errorText(m_controller->loadErrorCode(), m_controller->loadErrorMessage());
        m_statusTitle->setText(e.title);
        m_statusBody->setText(e.body);
        m_statusBody->setStyleSheet(ui::toneStyle(ui::Tone::Red));
    }
    // While loading, or after a failed load, the previous build (if any) stays below the message.
    if (state != LS::Loaded) {
        m_content->setVisible(m_controller->hasBuild());
        return;
    }
    const build::Build &b = m_controller->build();
    m_content->show();
    m_name->setText(b.name.isEmpty() ? QStringLiteral("Unnamed build") : b.name);
    m_header->setText(build::headerLine(b));
    m_copy->setEnabled(!b.exportCode.isEmpty());
    m_copied->hide();
    refreshPob();

    {
        const QSignalBlocker quiet(m_stages);
        m_stages->clear();
        for (const build::Stage &s : b.stages)
            m_stages->addItem(build::stageLabel(s));
    }
    m_treeNote->setVisible(b.treeDataMissing);
    m_details->setVisible(!b.treeDataMissing);
    if (b.stages.isEmpty()) {
        m_stageSummary->setText(QStringLiteral("This build has no passive tree."));
        m_details->clear();
    } else {
        m_stages->setCurrentRow(int(b.stages.size()) - 1); // the final tree first
        showStage(m_stages->currentRow());
    }

    {
        const QSignalBlocker quiet(m_sets);
        m_sets->clear();
        for (const build::ItemSet &s : b.itemSets)
            m_sets->addItem(s.title);
        m_sets->setEnabled(b.itemSets.size() > 1);
    }
    showItemSet(b.itemSets.isEmpty() ? -1 : 0);

    m_notes->setPlainText(b.notes.isEmpty() ? QStringLiteral("This build has no notes.") : b.notes);
}

void BuildPanel::showStage(int index)
{
    const build::Build &b = m_controller->build();
    m_details->clear();
    if (index < 0 || index >= b.stages.size())
        return;
    const build::Stage &s = b.stages.at(index);
    m_stageSummary->setText(build::stageSummary(s, b.treeDataMissing));
    if (b.treeDataMissing)
        return;

    const bool dark = ui::isDarkPalette(palette());
    QFont bold = m_details->font();
    bold.setBold(true);
    auto group = [&](const QString &title, const QStringList &names, const QString &prefix = QString()) {
        auto *g = new QTreeWidgetItem(m_details, {QStringLiteral("%1 (%2)").arg(title).arg(names.size())});
        g->setFont(0, bold);
        for (const QString &n : names)
            new QTreeWidgetItem(g, {prefix + n});
        return g;
    };
    // What this stage adds, first and highlighted.
    QStringList added;
    for (const QString &k : s.added.keystones)
        added << QStringLiteral("%1 (keystone)").arg(k);
    added << s.added.notables;
    auto *fresh = new QTreeWidgetItem(m_details, {QStringLiteral("%1: +%2 points").arg(newInStageTitle()).arg(s.added.points)});
    fresh->setFont(0, bold);
    fresh->setForeground(0, ui::toneColor(ui::Tone::Green, dark));
    fresh->setData(0, Qt::UserRole, QStringLiteral("new"));
    for (const QString &n : added) {
        auto *c = new QTreeWidgetItem(fresh, {QStringLiteral("+ ") + n});
        c->setForeground(0, ui::toneColor(ui::Tone::Green, dark));
    }
    if (added.isEmpty())
        new QTreeWidgetItem(fresh, {QStringLiteral("No new keystones or notables (small passives only)")});
    group(QStringLiteral("Keystones"), s.keystones);
    group(QStringLiteral("Notables"), s.notables);
    group(QStringLiteral("Ascendancy"), s.ascendancy);
    m_details->expandAll();
}

int BuildPanel::currentSet() const { return m_sets->currentIndex(); }

void BuildPanel::showItemSet(int index)
{
    m_gear->setRowCount(0);
    const build::Build &b = m_controller->build();
    if (index < 0 || index >= b.itemSets.size()) {
        m_priceAll->setEnabled(false);
        return;
    }
    const build::ItemSet &set = b.itemSets.at(index);
    m_priceAll->setEnabled(!set.items.isEmpty());
    m_gear->setRowCount(int(set.items.size()));
    const bool dark = ui::isDarkPalette(palette());
    for (int row = 0; row < set.items.size(); ++row) {
        const build::Item &it = set.items.at(row);
        m_gear->setItem(row, SlotCol, new QTableWidgetItem(it.slot));
        auto *name = new QTableWidgetItem(build::itemText(it));
        const QColor c = ui::rarityColor(it.rarity, dark);
        if (c.isValid())
            name->setForeground(c);
        QString tip = build::itemText(it); // the full name when the column elides it
        if (!it.rarity.isEmpty())
            tip += QLatin1Char('\n') + price::rarityName(it.rarity);
        if (it.itemLevel)
            tip += QStringLiteral(" · item level %1").arg(*it.itemLevel);
        name->setToolTip(tip);
        m_gear->setItem(row, ItemCol, name);
        m_gear->setItem(row, PriceCol, new QTableWidgetItem);

        auto *actions = new QWidget;
        auto *h = new QHBoxLayout(actions);
        h->setContentsMargins(2, 0, 2, 0);
        auto *priceBtn = new QPushButton(QStringLiteral("Price"));
        priceBtn->setObjectName(QStringLiteral("buildPrice"));
        priceBtn->setAccessibleName(QStringLiteral("Price %1").arg(it.slot));
        auto *trade = new QPushButton(QStringLiteral("Trade site"));
        trade->setToolTip(QStringLiteral("Open this search on the official trade site"));
        trade->setObjectName(QStringLiteral("buildTrade"));
        trade->hide();
        h->addWidget(priceBtn);
        h->addWidget(trade);
        const int setIndex = index;
        connect(priceBtn, &QPushButton::clicked, this, [this, setIndex, row] { m_controller->priceItem(setIndex, row); });
        connect(trade, &QPushButton::clicked, this, [this, setIndex, row] {
            const QUrl url = m_controller->price(setIndex, row).result.tradeUrl; // already safeTradeUrl-checked
            if (url.isValid())
                m_openUrl(url);
        });
        m_gear->setCellWidget(row, ActionCol, actions);
        showPrice(index, row);
    }
}

QPushButton *BuildPanel::priceButton(int row) const
{
    QWidget *w = m_gear->cellWidget(row, ActionCol);
    return w ? w->findChild<QPushButton *>(QStringLiteral("buildPrice")) : nullptr;
}

QPushButton *BuildPanel::tradeButton(int row) const
{
    QWidget *w = m_gear->cellWidget(row, ActionCol);
    return w ? w->findChild<QPushButton *>(QStringLiteral("buildTrade")) : nullptr;
}

void BuildPanel::showPrice(int set, int item)
{
    if (set != currentSet() || item < 0 || item >= m_gear->rowCount())
        return;
    const BuildController::ItemPrice p = m_controller->price(set, item);
    QString tip;
    const QString text = priceCell(p, &tip);
    QTableWidgetItem *cell = m_gear->item(item, PriceCol);
    cell->setText(text);
    cell->setToolTip(tip);
    const bool dark = ui::isDarkPalette(palette());
    cell->setForeground(p.phase == Phase::Failed ? QBrush(ui::toneColor(ui::Tone::Red, dark))
                        : (p.phase == Phase::Done && p.result.status == price::Status::Priced)
                            ? QBrush()
                            : QBrush(ui::toneColor(ui::Tone::Muted, dark)));
    cell->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
    const bool busy = p.phase == Phase::Queued || p.phase == Phase::Sending || p.phase == Phase::Pending;
    if (QPushButton *b = priceButton(item)) {
        b->setEnabled(!busy);
        b->setToolTip(p.phase == Phase::Done || p.phase == Phase::Failed ? QStringLiteral("Price this item again")
                                                                          : QStringLiteral("Price this item"));
    }
    if (QPushButton *t = tradeButton(item))
        t->setVisible(p.phase == Phase::Done && p.result.tradeUrl.isValid());
    m_priceAll->setEnabled(m_gear->rowCount() > 0);
}

// ---- Passive tree (WIP) ----

QString PassiveTreeWipPage::message()
{
    return QStringLiteral("A drawn passive tree with your path for each stage is coming in a later version. For now, "
                          "see the stages on the Build page, or open the build in Path of Building.");
}

PassiveTreeWipPage::PassiveTreeWipPage(QWidget *parent) : QWidget(parent)
{
    auto *card = new QFrame;
    card->setObjectName(QStringLiteral("treeWipCard"));
    card->setFrameShape(QFrame::StyledPanel);
    auto *title = plainLabel(QStringLiteral("Work in progress"));
    title->setObjectName(QStringLiteral("treeWipTitle"));
    QFont tf = title->font();
    tf.setPointSizeF(tf.pointSizeF() * 1.25);
    tf.setBold(true);
    title->setFont(tf);
    title->setAlignment(Qt::AlignCenter);
    auto *body = plainLabel(message());
    body->setObjectName(QStringLiteral("treeWipBody"));
    body->setWordWrap(true);
    body->setAlignment(Qt::AlignCenter);
    // A fixed width, so the wrapped text gets the height it needs.
    body->setFixedWidth(body->fontMetrics().averageCharWidth() * 56);
    body->setMinimumHeight(body->heightForWidth(body->width())); // the centred card uses size hints, not hfw
    m_go = new QPushButton(QStringLiteral("Go to the Build page"));
    m_go->setObjectName(QStringLiteral("treeWipGo"));
    connect(m_go, &QPushButton::clicked, this, &PassiveTreeWipPage::goToBuildRequested);
    auto *v = new QVBoxLayout(card);
    v->setContentsMargins(24, 20, 24, 20);
    v->setSpacing(10);
    v->addWidget(title);
    v->addWidget(body);
    v->addWidget(m_go, 0, Qt::AlignCenter);

    auto *outer = new QVBoxLayout(this);
    outer->addStretch(1);
    outer->addWidget(card, 0, Qt::AlignHCenter);
    outer->addStretch(2);
}

} // namespace qs
