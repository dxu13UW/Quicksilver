#include "ui/rates_panel.h"
#include "ui/text_tone.h"

#include "core/currency_icons.h"
#include "core/dashboard_format.h"
#include "core/rates_feed.h"
#include "ui/currency_text.h"

#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QPushButton>
#include <QLineEdit>
#include <QShortcut>
#include <QStackedWidget>
#include <QTableView>
#include <QTimer>
#include <QVBoxLayout>

namespace qs {

namespace {
QLabel *chip(const QString &text, const char *bg, const QString &tip)
{
    auto *l = new QLabel(text);
    l->setStyleSheet(QStringLiteral("QLabel { background: %1; color: white; border-radius: 4px;"
                                    " padding: 1px 7px; font-weight: 600; }")
                         .arg(QLatin1String(bg)));
    l->setToolTip(tip);
    l->hide();
    return l;
}
} // namespace

RatesPanel::RatesPanel(RatesFeed *feed, QWidget *parent) : QWidget(parent), m_feed(feed)
{
    m_heading = new QLabel;
    m_heading->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    QFont hf = m_heading->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    m_heading->setFont(hf);
    m_meta = new QLabel;
    m_meta->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    m_staleChip = chip(QStringLiteral("STALE"), "#c27c0e",
                       QStringLiteral("poe.ninja couldn't be reached on the last refresh. "
                                      "These are the last rates it returned."));
    m_offlineChip = chip(QStringLiteral("OFFLINE"), "#6b7280",
                         QStringLiteral("Not connected to the backend. These are the last rates received."));
    m_filter = new QLineEdit;
    m_filter->setObjectName(QStringLiteral("ratesFilter"));
    m_filter->setPlaceholderText(QStringLiteral("Filter (Ctrl+F)"));
    m_filter->setToolTip(QStringLiteral("Show only currencies whose name contains this text. Ctrl+F jumps here; "
                                        "Esc clears it."));
    // Esc in the box clears it (only while the box has focus).
    auto *clearKey = new QShortcut(QKeySequence(Qt::Key_Escape), m_filter, nullptr, nullptr, Qt::WidgetShortcut);
    connect(clearKey, &QShortcut::activated, m_filter, &QLineEdit::clear);
    m_filter->setClearButtonEnabled(true);
    // Wide enough for the whole placeholder at the current font size (it was
    // clipped at a fixed 220 px with the bigger text), plus the clear button.
    m_filter->setMaximumWidth(m_filter->fontMetrics().horizontalAdvance(m_filter->placeholderText())
                              + 3 * m_filter->fontMetrics().height());
    m_filter->setMinimumWidth(m_filter->maximumWidth());
    m_filter->setAccessibleName(QStringLiteral("Filter currencies by name"));

    auto *titleRow = new QHBoxLayout;
    titleRow->addWidget(m_heading);
    titleRow->addWidget(m_staleChip);
    titleRow->addWidget(m_offlineChip);
    titleRow->addStretch(1);
    titleRow->addWidget(m_filter);

    // Table page.
    m_proxy = new RatesSortProxy(this);
    m_proxy->setSourceModel(feed->model());
    m_table = new QTableView;
    m_table->setObjectName(QStringLiteral("ratesTable"));
    m_table->setModel(m_proxy);
    m_table->setSortingEnabled(true);
    m_table->sortByColumn(RatesModel::Chaos, Qt::DescendingOrder);
    m_table->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_table->setSelectionMode(QAbstractItemView::SingleSelection);
    m_table->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_table->setAlternatingRowColors(true);
    m_table->setTabKeyNavigation(false); // Tab leaves the table instead of walking its cells
    m_table->setAccessibleName(QStringLiteral("Currency rates"));
    m_table->setShowGrid(false);
    m_table->setWordWrap(false);
    m_table->verticalHeader()->hide();
    m_table->verticalHeader()->setDefaultSectionSize(m_table->fontMetrics().height() + 8);
    m_table->horizontalHeader()->setSectionResizeMode(QHeaderView::Interactive);
    m_table->horizontalHeader()->setSectionResizeMode(RatesModel::Name, QHeaderView::Stretch);
    m_table->horizontalHeader()->setHighlightSections(false);
    for (int c = RatesModel::Chaos; c < RatesModel::ColumnCount; ++c)
        m_table->setColumnWidth(c, 110);

    // Message page.
    m_messageTitle = new QLabel;
    m_messageTitle->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    QFont mf = m_messageTitle->font();
    mf.setPointSizeF(mf.pointSizeF() * 1.15);
    mf.setBold(true);
    m_messageTitle->setFont(mf);
    m_messageTitle->setAlignment(Qt::AlignCenter);
    m_messageTitle->setWordWrap(true);
    m_messageBody = new QLabel;
    m_messageBody->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_messageBody->setAlignment(Qt::AlignCenter);
    m_messageBody->setWordWrap(true);
    m_messageBody->setStyleSheet(ui::toneStyle(ui::Tone::Muted));
    m_restart = new QPushButton(QStringLiteral("Restart backend"));
    m_restart->setObjectName(QStringLiteral("ratesRestartBackend"));
    m_openLog = new QPushButton(QStringLiteral("Open log folder"));
    m_openLog->setObjectName(QStringLiteral("ratesOpenLogFolder"));
    connect(m_restart, &QPushButton::clicked, this, &RatesPanel::restartRequested);
    connect(m_openLog, &QPushButton::clicked, this, &RatesPanel::openLogFolderRequested);
    m_messageActions = new QWidget;
    auto *actions = new QHBoxLayout(m_messageActions);
    actions->setContentsMargins(0, 8, 0, 0);
    actions->addStretch(1);
    actions->addWidget(m_restart);
    actions->addWidget(m_openLog);
    actions->addStretch(1);
    m_messageActions->hide();
    auto *msgPage = new QWidget;
    auto *msgLayout = new QVBoxLayout(msgPage);
    msgLayout->addStretch(1);
    msgLayout->addWidget(m_messageTitle);
    msgLayout->addWidget(m_messageBody);
    msgLayout->addWidget(m_messageActions);
    msgLayout->addStretch(2);

    m_stack = new QStackedWidget;
    m_stack->addWidget(m_table);
    m_stack->addWidget(msgPage);

    auto *layout = new QVBoxLayout(this);
    layout->setContentsMargins(0, 0, 0, 0);
    layout->addLayout(titleRow);
    layout->addWidget(m_meta);
    layout->addWidget(m_stack, 1);

    connect(m_filter, &QLineEdit::textChanged, this, [this](const QString &text) {
        m_proxy->setFilterFixedString(text);
        refresh(); // "No currency matches …"
    });
    connect(feed, &RatesFeed::changed, this, &RatesPanel::refresh);
    // Re-render "updated N min ago" as time passes (display only).
    m_tick = new QTimer(this);
    m_tick->setInterval(15'000);
    connect(m_tick, &QTimer::timeout, this, &RatesPanel::refresh);
    m_tick->start();
    refresh();
}

void RatesPanel::setCurrencyIcons(CurrencyIcons *icons)
{
    if (m_icons)
        disconnect(m_icons, nullptr, this, nullptr);
    m_icons = icons;
    ui::attachCurrencyIcons(m_table, icons);
    if (icons)
        connect(icons, &CurrencyIcons::changed, this, &RatesPanel::refresh);
    refresh();
}

void RatesPanel::focusFilter()
{
    if (!m_filter->isEnabled())
        return;
    m_filter->setFocus(Qt::ShortcutFocusReason);
    m_filter->selectAll();
}

bool RatesPanel::showingTable() const { return m_stack->currentWidget() == m_table; }
QString RatesPanel::headingText() const { return m_heading->text(); }
QString RatesPanel::metaText() const { return ui::plainText(m_meta); }
QString RatesPanel::messageText() const { return m_messageTitle->text() + QLatin1Char('\n') + m_messageBody->text(); }
bool RatesPanel::staleMarkerVisible() const { return !m_staleChip->isHidden(); }
bool RatesPanel::backendFailedShown() const { return !m_messageActions->isHidden() && m_stack->currentIndex() == 1; }

void RatesPanel::setBackendFailed(bool failed)
{
    if (m_backendFailed == failed)
        return;
    m_backendFailed = failed;
    refresh();
}

void RatesPanel::refresh()
{
    const RatesFeed *f = m_feed;
    const QString league = f->league();
    m_heading->setText(league.isEmpty() ? QStringLiteral("Currency rates")
                                        : QStringLiteral("Currency rates · %1").arg(league));

    auto showMessage = [this](const QString &title, const QString &body, bool actions = false) {
        m_messageTitle->setText(title);
        m_messageBody->setText(body);
        m_messageActions->setVisible(actions);
        m_stack->setCurrentIndex(1);
    };

    m_staleChip->setVisible(f->state() == RatesFeed::State::Ready && f->stale());
    m_offlineChip->setVisible(f->state() == RatesFeed::State::Ready && !f->live());
    m_filter->setEnabled(f->state() == RatesFeed::State::Ready);

    switch (f->state()) {
    case RatesFeed::State::Waiting:
        ui::setCurrencyText(m_meta, QString(), nullptr);
        if (m_backendFailed)
            showMessage(QStringLiteral("The backend didn't start"),
                        QStringLiteral("Quicksilver needs its backend for prices and rates. Press Restart backend to "
                                       "try again. If it keeps failing, the log folder shows why; reinstalling "
                                       "Quicksilver usually fixes a damaged install."),
                        true);
        else
            showMessage(QStringLiteral("Waiting for the backend"),
                        QStringLiteral("Rates appear here once Quicksilver is connected."));
        return;
    case RatesFeed::State::Loading:
        ui::setCurrencyText(m_meta, QString(), nullptr);
        showMessage(league.isEmpty() ? QStringLiteral("Loading rates…")
                                     : QStringLiteral("Loading rates for %1…").arg(league),
                    QStringLiteral("Prices come from poe.ninja through the backend."));
        return;
    case RatesFeed::State::Error:
        ui::setCurrencyText(m_meta, QString(), nullptr);
        showMessage(league.isEmpty() ? QStringLiteral("No rates available")
                                     : QStringLiteral("No rates for %1").arg(league),
                    f->message() + QStringLiteral("\nIf rates become available, the table fills in by itself."));
        return;
    case RatesFeed::State::Ready:
        break;
    }

    QStringList meta;
    if (!f->source().isEmpty())
        meta << (f->source() == QLatin1String("poe_ninja") ? QStringLiteral("poe.ninja") : f->source());
    if (f->fetchedAt().isValid()) {
        const qint64 age = f->fetchedAt().secsTo(QDateTime::currentDateTimeUtc());
        meta << QStringLiteral("updated %1").arg(fmt::ago(age));
    }
    if (f->divineChaos())
        meta << QStringLiteral("1 divine = %1 chaos").arg(fmt::chaos(f->divineChaos()));
    if (f->stale())
        meta << QStringLiteral("the last refresh failed, so this is cached data");
    if (!f->live())
        meta << QStringLiteral("not connected");
    ui::setCurrencyText(m_meta, meta.join(QStringLiteral(" · ")), m_icons);
    m_meta->setToolTip(f->fetchedAt().isValid()
                           ? QStringLiteral("Fetched %1").arg(
                                 f->fetchedAt().toLocalTime().toString(QStringLiteral("yyyy-MM-dd HH:mm:ss")))
                           : QString());

    if (m_feed->model()->rowCount() == 0)
        showMessage(QStringLiteral("No rates in this update"),
                    QStringLiteral("poe.ninja returned an empty list for %1.").arg(league));
    else if (m_proxy->rowCount() == 0 && !m_filter->text().isEmpty())
        showMessage(QStringLiteral("No currency matches “%1”").arg(m_filter->text()),
                    QStringLiteral("Esc in the filter box clears it."));
    else
        m_stack->setCurrentIndex(0);
}

} // namespace qs
