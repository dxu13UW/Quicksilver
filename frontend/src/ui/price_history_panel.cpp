#include "ui/price_history_panel.h"
#include "ui/text_tone.h"

#include "core/price_history_model.h"
#include "core/currency_icons.h"
#include "ui/currency_text.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QStackedWidget>
#include <QTableView>
#include <QVBoxLayout>

namespace qs {

PriceHistoryPanel::PriceHistoryPanel(PriceHistoryModel *model, QWidget *parent) : QWidget(parent), m_model(model)
{
    auto *heading = new QLabel(QStringLiteral("Price checks this session"));
    QFont hf = heading->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    heading->setFont(hf);
    m_summary = new QLabel;
    m_summary->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_summary->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    m_clear = new QPushButton(QStringLiteral("Clear list"));
    m_clear->setToolTip(QStringLiteral("Empty this list (it isn't saved anywhere)"));
    connect(m_clear, &QPushButton::clicked, m_model, &PriceHistoryModel::clear);

    auto *titleRow = new QHBoxLayout;
    titleRow->addWidget(heading);
    titleRow->addSpacing(8);
    titleRow->addWidget(m_summary, 0, Qt::AlignBottom);
    titleRow->addStretch(1);
    titleRow->addWidget(m_clear);

    m_table = new QTableView;
    m_table->setObjectName(QStringLiteral("priceHistoryTable"));
    m_table->setModel(m_model);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setTabKeyNavigation(false);
    m_table->setAccessibleName(QStringLiteral("Price check history"));
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 8);
    m_table->horizontalHeader()->setHighlightSections(false);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setSectionResizeMode(PriceHistoryModel::ItemCol, QHeaderView::Stretch);
    m_table->setColumnWidth(PriceHistoryModel::TimeCol, 80);
    m_table->setColumnWidth(PriceHistoryModel::EstimateCol, 210);
    m_table->setColumnWidth(PriceHistoryModel::SourceCol, 140);
    m_table->setColumnWidth(PriceHistoryModel::StatusCol, 170);

    m_empty = new QLabel;

    m_empty->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    setHotkeyName(QStringLiteral("Ctrl+D"));
    m_empty->setWordWrap(true);
    m_empty->setAlignment(Qt::AlignCenter);
    m_empty->setStyleSheet(ui::toneStyle(ui::Tone::Muted, QStringLiteral("padding: 24px;")));

    m_pages = new QStackedWidget;
    m_pages->addWidget(m_empty);
    m_pages->addWidget(m_table);

    auto *layout = new QVBoxLayout(this);
    layout->addLayout(titleRow);
    layout->addWidget(m_pages, 1);

    connect(m_model, &QAbstractItemModel::rowsInserted, this, &PriceHistoryPanel::refresh);
    connect(m_model, &QAbstractItemModel::rowsRemoved, this, &PriceHistoryPanel::refresh);
    connect(m_model, &QAbstractItemModel::modelReset, this, &PriceHistoryPanel::refresh);
    refresh();
}

void PriceHistoryPanel::setCurrencyIcons(CurrencyIcons *icons)
{
    ui::attachCurrencyIcons(m_table, icons);
    if (icons)
        connect(icons, &CurrencyIcons::changed, this, &PriceHistoryPanel::refresh);
    refresh();
}

void PriceHistoryPanel::refresh()
{
    const int n = m_model->rowCount();
    m_pages->setCurrentWidget(n == 0 ? static_cast<QWidget *>(m_empty) : m_table);
    m_summary->setText(n == 0 ? QString() : (n == 1 ? QStringLiteral("1 check") : QStringLiteral("%1 checks").arg(n)));
    m_clear->setEnabled(n > 0);
    // The estimate column grows (never shrinks) to fit its longest text, so a
    // range with icons or a bigger font isn't cut off.
    if (n > 0) {
        // Every row, not just the visible ones (the tab may be hidden).
        QStyleOptionViewItem opt;
        opt.initFrom(m_table);
        opt.font = m_table->font();
        opt.fontMetrics = m_table->fontMetrics();
        int need = 0;
        for (int r = 0; r < n; ++r) {
            const QModelIndex idx = m_model->index(r, PriceHistoryModel::EstimateCol);
            need = qMax(need, m_table->itemDelegateForIndex(idx)->sizeHint(opt, idx).width() + 2);
        }
        if (need > m_table->columnWidth(PriceHistoryModel::EstimateCol))
            m_table->setColumnWidth(PriceHistoryModel::EstimateCol, need);
    }
}

bool PriceHistoryPanel::showingEmptyMessage() const { return m_pages->currentWidget() == m_empty; }
QString PriceHistoryPanel::summaryText() const { return m_summary->text(); }
QString PriceHistoryPanel::emptyText() const { return m_empty->text(); }

void PriceHistoryPanel::setHotkeyName(const QString &name)
{
    m_empty->setText(QStringLiteral("No price checks yet. In the game, hover over an item and press %1. "
                                    "Results are listed here until you close Quicksilver.")
                         .arg(name));
}

} // namespace qs
