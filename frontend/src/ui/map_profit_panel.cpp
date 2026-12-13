#include "ui/map_profit_panel.h"
#include "ui/text_tone.h"

#include "core/currency_icons.h"
#include "core/dashboard_format.h"
#include "core/league_controller.h"
#include "core/map_profit_store.h"
#include "core/rates_feed.h"
#include "ui/currency_text.h"

#include <QFrame>
#include <QGridLayout>
#include <QHBoxLayout>
#include <QHeaderView>
#include <QLabel>
#include <QLineEdit>
#include <QLocale>
#include <QMessageBox>
#include <QPushButton>
#include <QSignalBlocker>
#include <QSpinBox>
#include <QTableWidget>
#include <QVBoxLayout>

namespace qs {

using mapprofit::Session;
using mapprofit::Step;
using mapprofit::Summary;

namespace {
QString mutedStyle() { return ui::toneStyle(ui::Tone::Muted); }

constexpr Step kSteps[] = {Step::Start, Step::Bought, Step::End};

QString optChaos(const std::optional<double> &v, bool sign)
{
    if (!v)
        return QStringLiteral("–");
    return sign ? mapprofit::signedChaos(*v) : mapprofit::chaosAmount(*v);
}

QSpinBox *amountBox(int max, const QString &suffix, const QString &name)
{
    auto *box = new QSpinBox;
    box->setRange(0, max);
    box->setSuffix(suffix);
    box->setGroupSeparatorShown(true);
    box->setAccessibleName(name);
    box->setMinimumWidth(100);
    return box;
}

// A caption above a big number (one results figure).
QLabel *figure(QGridLayout *grid, int column, const QString &caption, const QString &objectName)
{
    auto *cap = new QLabel(caption);
    cap->setStyleSheet(mutedStyle());
    auto *value = new QLabel(QStringLiteral("–"));
    value->setObjectName(objectName);
    QFont f = value->font();
    f.setPointSizeF(f.pointSizeF() * 1.35);
    f.setBold(true);
    value->setFont(f);
    value->setTextInteractionFlags(Qt::TextSelectableByMouse);
    grid->addWidget(cap, 0, column);
    grid->addWidget(value, 1, column);
    return value;
}

QString toneStyle(const std::optional<double> &v)
{
    if (!v || *v == 0)
        return QString();
    return ui::toneStyle(*v > 0 ? ui::Tone::Green : ui::Tone::Red);
}
} // namespace

MapProfitPanel::MapProfitPanel(MapProfitStore *store, LeagueController *leagues, RatesFeed *rates, QWidget *parent)
    : QWidget(parent), m_store(store), m_leagues(leagues), m_rates(rates),
      m_clock([] { return QDateTime::currentDateTimeUtc(); }),
      m_confirm([this](const QString &question) {
          return QMessageBox::question(this, QStringLiteral("Map profit"), question) == QMessageBox::Yes;
      })
{
    m_heading = new QLabel;
    m_heading->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    QFont hf = m_heading->font();
    hf.setPointSizeF(hf.pointSizeF() * 1.25);
    hf.setBold(true);
    m_heading->setFont(hf);

    auto *intro = new QLabel(
        QStringLiteral("Type the chaos and divines you hold at each step and press Record. Quicksilver works out what "
                       "the maps cost and what they earned. Nothing is read from the game."));
    intro->setWordWrap(true);
    intro->setStyleSheet(mutedStyle());

    // --- Divine rate ---
    m_rate = new QLabel;
    m_rate->setObjectName(QStringLiteral("mapProfitRate"));
    m_rate->setWordWrap(true);
    m_rateEdit = new QLineEdit;
    m_rateEdit->setObjectName(QStringLiteral("mapProfitRateEdit"));
    m_rateEdit->setAccessibleName(QStringLiteral("Your divine rate, chaos per divine"));
    m_rateEdit->setPlaceholderText(QStringLiteral("e.g. 150"));
    m_rateEdit->setMaximumWidth(110);
    m_rateRow = new QWidget;
    auto *rateRow = new QHBoxLayout(m_rateRow);
    rateRow->setContentsMargins(0, 0, 0, 0);
    rateRow->addWidget(new QLabel(QStringLiteral("Your rate:")));
    rateRow->addWidget(m_rateEdit);
    m_rateUnit = new QLabel(QStringLiteral("c per divine"));
    m_rateUnit->setStyleSheet(mutedStyle());
    rateRow->addWidget(m_rateUnit);
    rateRow->addStretch(1);
    connect(m_rateEdit, &QLineEdit::textChanged, this, &MapProfitPanel::refreshRate);

    // --- Checkpoints ---
    auto *grid = new QGridLayout;
    grid->setHorizontalSpacing(10);
    m_chaosHead = new QLabel(QStringLiteral("Chaos held"));
    m_divHead = new QLabel(QStringLiteral("Divines held"));
    m_chaosHead->setObjectName(QStringLiteral("mapProfitChaosHead"));
    m_divHead->setObjectName(QStringLiteral("mapProfitDivinesHead"));
    m_chaosHead->setStyleSheet(mutedStyle());
    m_divHead->setStyleSheet(mutedStyle());
    grid->addWidget(m_chaosHead, 0, 1);
    grid->addWidget(m_divHead, 0, 2);
    int r = 1;
    for (Step step : kSteps) {
        Row &row = m_rows[size_t(step)];
        auto *title = new QLabel(QStringLiteral("<b>%1</b><br><span style=\"color:%3\">%2</span>")
                                     .arg(mapprofit::stepTitle(step).toHtmlEscaped(),
                                          mapprofit::stepHint(step).toHtmlEscaped(), ui::toneHex(ui::Tone::Muted)));
        row.chaos = amountBox(2000000000, QStringLiteral(" c"), mapprofit::stepTitle(step) + QStringLiteral(" chaos"));
        row.divines = amountBox(10000000, QStringLiteral(" div"), mapprofit::stepTitle(step) + QStringLiteral(" divines"));
        row.record = new QPushButton(QStringLiteral("Record"));
        row.record->setToolTip(QStringLiteral("Save these amounts with the current time"));
        row.recorded = new QLabel;
        row.recorded->setStyleSheet(mutedStyle());
        row.recorded->setWordWrap(true);
        grid->addWidget(title, r, 0);
        grid->addWidget(row.chaos, r, 1);
        grid->addWidget(row.divines, r, 2);
        grid->addWidget(row.record, r, 3);
        grid->addWidget(row.recorded, r, 4);
        connect(row.record, &QPushButton::clicked, this, [this, step] { onRecord(step); });
        ++r;
    }
    m_maps = new QSpinBox;
    m_maps->setRange(0, 9999);
    m_maps->setSpecialValueText(QStringLiteral("not set"));
    m_maps->setKeyboardTracking(false);
    m_maps->setAccessibleName(QStringLiteral("Number of maps run"));
    grid->addWidget(new QLabel(QStringLiteral("<b>Maps run</b>")), r, 0);
    grid->addWidget(m_maps, r, 1);
    grid->setColumnStretch(4, 1);
    connect(m_maps, qOverload<int>(&QSpinBox::valueChanged), this, &MapProfitPanel::onMaps);

    // --- Results ---
    auto *results = new QFrame;
    results->setObjectName(QStringLiteral("mapProfitResults"));
    results->setFrameShape(QFrame::StyledPanel);
    auto *resultsLayout = new QVBoxLayout(results);
    auto *figures = new QGridLayout;
    figures->setHorizontalSpacing(24);
    m_investment = figure(figures, 0, QStringLiteral("Spent on the run"), QStringLiteral("investment"));
    m_profit = figure(figures, 1, QStringLiteral("Net profit"), QStringLiteral("profit"));
    m_perMap = figure(figures, 2, QStringLiteral("Per map"), QStringLiteral("perMap"));
    m_perHour = figure(figures, 3, QStringLiteral("Per hour"), QStringLiteral("perHour"));
    figures->setColumnStretch(4, 1);
    m_status = new QLabel;
    m_status->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    m_status->setObjectName(QStringLiteral("mapProfitStatus"));
    m_status->setWordWrap(true);
    m_status->setStyleSheet(mutedStyle());
    resultsLayout->addLayout(figures);
    resultsLayout->addWidget(m_status);

    m_finish = new QPushButton(QStringLiteral("Save to history"));
    m_finish->setToolTip(QStringLiteral("Keep this finished session in the list below and start a new one"));
    m_discard = new QPushButton(QStringLiteral("Discard session"));
    auto *actions = new QHBoxLayout;
    actions->addWidget(m_finish);
    actions->addWidget(m_discard);
    actions->addStretch(1);
    connect(m_finish, &QPushButton::clicked, this, &MapProfitPanel::onFinish);
    connect(m_discard, &QPushButton::clicked, this, &MapProfitPanel::onDiscard);

    m_message = new QLabel;
    m_message->setWordWrap(true);
    m_message->setTextInteractionFlags(Qt::TextSelectableByMouse);
    m_message->hide();

    // --- History ---
    m_historyHeading = new QLabel;
    m_historyHeading->setTextFormat(Qt::PlainText); // shows server / user strings (SECURITY_REVIEW #5)
    QFont sf = m_historyHeading->font();
    sf.setBold(true);
    m_historyHeading->setFont(sf);
    m_remove = new QPushButton(QStringLiteral("Remove"));
    m_remove->setToolTip(QStringLiteral("Delete the selected saved session"));
    auto *historyTitle = new QHBoxLayout;
    historyTitle->addWidget(m_historyHeading);
    historyTitle->addStretch(1);
    historyTitle->addWidget(m_remove);
    connect(m_remove, &QPushButton::clicked, this, &MapProfitPanel::onRemove);

    m_history = new QTableWidget(0, 8);
    m_history->setObjectName(QStringLiteral("mapProfitHistory"));
    m_history->setHorizontalHeaderLabels({QStringLiteral("Finished"), QStringLiteral("Maps"),
                                          QStringLiteral("Spent"), QStringLiteral("Profit"),
                                          QStringLiteral("Per map"), QStringLiteral("Per hour"),
                                          QStringLiteral("Time"), QStringLiteral("Divine rate")});
    m_history->setSelectionBehavior(QAbstractItemView::SelectRows);
    m_history->setSelectionMode(QAbstractItemView::SingleSelection);
    m_history->setEditTriggers(QAbstractItemView::NoEditTriggers);
    m_history->setTabKeyNavigation(false);
    m_history->setAlternatingRowColors(true);
    m_history->setShowGrid(false);
    m_history->setWordWrap(false);
    m_history->setAccessibleName(QStringLiteral("Saved map sessions"));
    m_history->verticalHeader()->hide();
    m_history->horizontalHeader()->setHighlightSections(false);
    m_history->horizontalHeader()->setSectionResizeMode(QHeaderView::ResizeToContents);
    m_history->horizontalHeader()->setStretchLastSection(true);
    m_history->setMinimumHeight(90);
    connect(m_history, &QTableWidget::itemSelectionChanged, this,
            [this] { m_remove->setEnabled(!m_history->selectionModel()->selectedRows().isEmpty()); });

    auto *layout = new QVBoxLayout(this);
    layout->addWidget(m_heading);
    layout->addWidget(intro);
    layout->addSpacing(4);
    layout->addWidget(m_rate);
    layout->addWidget(m_rateRow);
    layout->addSpacing(4);
    layout->addLayout(grid);
    layout->addSpacing(4);
    layout->addWidget(results);
    layout->addLayout(actions);
    layout->addWidget(m_message);
    layout->addSpacing(6);
    layout->addLayout(historyTitle);
    layout->addWidget(m_history, 1);

    connect(m_store, &MapProfitStore::changed, this, &MapProfitPanel::refresh);
    if (m_leagues)
        connect(m_leagues, &LeagueController::currentChanged, this, &MapProfitPanel::followLeague);
    if (m_rates)
        connect(m_rates, &RatesFeed::changed, this, &MapProfitPanel::refreshRate);

    // Before the backend names a league, show the one used last time.
    if (m_store->league().isEmpty())
        m_store->setLeague(m_leagues && !m_leagues->current().isEmpty() ? m_leagues->current()
                                                                         : m_store->lastLeague());
    refresh();
}

void MapProfitPanel::setCurrencyIcons(CurrencyIcons *icons)
{
    if (m_icons)
        disconnect(m_icons, nullptr, this, nullptr);
    m_icons = icons;
    ui::attachCurrencyIcons(m_history, icons);
    if (icons)
        connect(icons, &CurrencyIcons::changed, this, &MapProfitPanel::refresh);
    refresh();
}

void MapProfitPanel::followLeague()
{
    if (!m_leagues || m_leagues->current().isEmpty() || m_leagues->current() == m_store->league())
        return;
    m_resetInputs = true;
    m_store->setLeague(m_leagues->current());
    showMessage(QString(), false);
}

std::optional<double> MapProfitPanel::offeredRate(bool *typed) const
{
    if (typed)
        *typed = false;
    if (!m_rateEdit->text().trimmed().isEmpty()) {
        if (typed)
            *typed = true;
        return mapprofit::parseRate(m_rateEdit->text());
    }
    if (m_rates && m_rates->state() == RatesFeed::State::Ready && m_rates->league() == m_store->league()) {
        const auto rate = m_rates->divineChaos();
        if (rate && mapprofit::isValidRate(*rate))
            return rate;
    }
    return std::nullopt;
}

void MapProfitPanel::refreshRate()
{
    const Session &s = m_store->current();
    if (s.divineRate) {
        ui::setCurrencyText(m_rate, QStringLiteral("Divine rate for this session: %1 (%2). Later rate changes don't affect it.")
                            .arg(mapprofit::rateText(*s.divineRate),
                                 s.rateTyped ? QStringLiteral("typed by you") : QStringLiteral("from poe.ninja")), m_icons);
        m_rate->setStyleSheet(QString());
        m_rateRow->hide();
        return;
    }
    m_rateRow->show();
    bool typed = false;
    const auto rate = offeredRate(&typed);
    if (typed && !rate) {
        ui::setCurrencyText(m_rate, QStringLiteral("The rate must be a number above zero, for example 150."), m_icons);
        m_rate->setStyleSheet(ui::toneStyle(ui::Tone::Red));
    } else if (typed) {
        ui::setCurrencyText(m_rate, QStringLiteral("Using your rate: %1. It is kept with the session from the first step you "
                                       "record.")
                            .arg(mapprofit::rateText(*rate)), m_icons);
        m_rate->setStyleSheet(QString());
    } else if (rate) {
        ui::setCurrencyText(m_rate, QStringLiteral("Current divine rate from poe.ninja: %1. It is kept with the session from the "
                                       "first step you record.")
                            .arg(mapprofit::rateText(*rate)), m_icons);
        m_rate->setStyleSheet(QString());
    } else {
        ui::setCurrencyText(m_rate, QStringLiteral("No divine rate from poe.ninja yet. To count divines, type the chaos value of "
                                       "one divine below."), m_icons);
        m_rate->setStyleSheet(ui::toneStyle(ui::Tone::Amber));
    }
}

QString MapProfitPanel::timeText(const QDateTime &utc) const
{
    const QDateTime local = utc.toLocalTime();
    const QLocale en(QLocale::English, QLocale::UnitedStates);
    if (local.date() == m_clock().toLocalTime().date())
        return en.toString(local, QStringLiteral("HH:mm"));
    return en.toString(local, QStringLiteral("d MMM HH:mm"));
}

void MapProfitPanel::refresh()
{
    const QString league = m_store->league();
    const bool haveLeague = !league.isEmpty();
    m_heading->setText(haveLeague ? QStringLiteral("Map profit · %1").arg(m_leagues ? m_leagues->textFor(league) : league)
                                  : QStringLiteral("Map profit"));
    const Session &s = m_store->current();
    const Summary sum = mapprofit::summarize(s);
    ui::setCurrencyText(m_chaosHead, QStringLiteral("Chaos held"), m_icons, currency::chaosKeys());
    ui::setCurrencyText(m_divHead, QStringLiteral("Divines held"), m_icons, currency::divineKeys());
    ui::setCurrencyText(m_rateUnit, QStringLiteral("c per divine"), m_icons);

    for (Step step : kSteps) {
        const Row &row = m_rows[size_t(step)];
        const mapprofit::Checkpoint &p = s.point(step);
        const bool can = haveLeague && mapprofit::canRecord(s, step);
        if (p.recorded) {
            const QSignalBlocker b1(row.chaos), b2(row.divines);
            row.chaos->setValue(int(qBound(0.0, p.chaos, double(row.chaos->maximum()))));
            row.divines->setValue(int(qBound(0.0, p.divines, double(row.divines->maximum()))));
            ui::setCurrencyText(row.recorded, QStringLiteral("Recorded %1 · %2").arg(timeText(p.at), mapprofit::holdingText(p)), m_icons);
        } else {
            if (m_resetInputs) {
                row.chaos->setValue(0);
                row.divines->setValue(0);
            }
            ui::setCurrencyText(row.recorded, can ? QString() : QStringLiteral("Not yet"), m_icons);
        }
        row.chaos->setEnabled(can);
        row.divines->setEnabled(can);
        row.record->setEnabled(can);
        row.record->setText(p.recorded ? QStringLiteral("Record again") : QStringLiteral("Record"));
    }
    {
        const QSignalBlocker b(m_maps);
        m_maps->setValue(s.maps);
    }
    m_maps->setEnabled(haveLeague);

    ui::setCurrencyText(m_investment, optChaos(sum.investment, false), m_icons);
    ui::setCurrencyText(m_profit, optChaos(sum.profit, true), m_icons);
    m_profit->setStyleSheet(toneStyle(sum.profit));
    ui::setCurrencyText(m_perMap, optChaos(sum.perMap, true), m_icons);
    m_perMap->setStyleSheet(toneStyle(sum.perMap));
    ui::setCurrencyText(m_perHour, optChaos(sum.perHour, true), m_icons);
    m_perHour->setStyleSheet(toneStyle(sum.perHour));
    m_status->setText(haveLeague ? mapprofit::statusLine(s, sum)
                                 : QStringLiteral("No league yet. Sessions are saved per league, so wait for the "
                                                  "backend to connect."));
    m_finish->setEnabled(s.isComplete());
    m_discard->setEnabled(!s.isEmpty());

    // History, newest first.
    const auto &list = m_store->history();
    m_historyHeading->setText(list.isEmpty() ? QStringLiteral("Saved sessions: none yet")
                                             : QStringLiteral("Saved sessions (%1)").arg(list.size()));
    {
        const QSignalBlocker b(m_history);
        m_history->clearSelection();
        m_history->setRowCount(int(list.size()));
        for (int i = 0; i < list.size(); ++i) {
            const Session &h = list.at(i);
            const Summary hs = mapprofit::summarize(h);
            const QLocale en(QLocale::English, QLocale::UnitedStates);
            const QStringList cells = {
                en.toString(h.point(Step::End).at.toLocalTime(), QStringLiteral("yyyy-MM-dd HH:mm")),
                h.maps > 0 ? QString::number(h.maps) : QStringLiteral("–"),
                optChaos(hs.investment, false),
                optChaos(hs.profit, true),
                optChaos(hs.perMap, true),
                optChaos(hs.perHour, true),
                hs.seconds ? fmt::duration(*hs.seconds) : QStringLiteral("–"),
                h.divineRate ? mapprofit::rateText(*h.divineRate) + (h.rateTyped ? QStringLiteral(" (typed)") : QString())
                             : QStringLiteral("–"),
            };
            for (int c = 0; c < cells.size(); ++c) {
                auto *item = new QTableWidgetItem(cells.at(c));
                if (c > 0 && c < 6)
                    item->setTextAlignment(Qt::AlignRight | Qt::AlignVCenter);
                m_history->setItem(i, c, item);
            }
        }
    }
    m_remove->setEnabled(false);
    m_resetInputs = false;
    refreshRate();
}

void MapProfitPanel::onRecord(Step step)
{
    const Row &row = m_rows[size_t(step)];
    bool typed = false;
    const auto rate = offeredRate(&typed);
    if (typed && !rate && !m_store->current().divineRate)
        return showMessage(QStringLiteral("The rate must be a number above zero, for example 150."), true);
    const QDateTime now = m_clock();
    const QString error = m_store->record(step, row.chaos->value(), row.divines->value(), rate, typed, now);
    if (!error.isEmpty())
        return showMessage(error, true);
    showMessage(QStringLiteral("Recorded %1 at %2: %3.")
                    .arg(mapprofit::stepTitle(step).mid(3).toLower(), timeText(now),
                         mapprofit::holdingText(m_store->current().point(step))),
                false);
}

void MapProfitPanel::onMaps(int maps)
{
    const QString error = m_store->setMaps(maps);
    if (!error.isEmpty()) {
        showMessage(error, true);
        const QSignalBlocker b(m_maps);
        m_maps->setValue(m_store->current().maps);
    }
}

void MapProfitPanel::onFinish()
{
    m_resetInputs = true;
    const QString error = m_store->finish();
    m_resetInputs = false;
    if (!error.isEmpty())
        return showMessage(error, true);
    showMessage(QStringLiteral("Saved. Record a new start for the next session."), false);
}

void MapProfitPanel::onDiscard()
{
    if (m_store->current().isEmpty())
        return;
    if (!m_confirm(QStringLiteral("Discard the session in progress? Its recorded steps are deleted.")))
        return;
    m_resetInputs = true;
    const QString error = m_store->discard();
    m_resetInputs = false;
    if (!error.isEmpty())
        return showMessage(error, true);
    showMessage(QStringLiteral("Session discarded."), false);
}

void MapProfitPanel::onRemove()
{
    const auto rows = m_history->selectionModel()->selectedRows();
    if (rows.isEmpty())
        return;
    if (!m_confirm(QStringLiteral("Delete the selected saved session?")))
        return;
    const QString error = m_store->removeHistory(rows.first().row());
    if (!error.isEmpty())
        return showMessage(error, true);
    showMessage(QStringLiteral("Saved session deleted."), false);
}

void MapProfitPanel::showMessage(const QString &text, bool error)
{
    m_messageIsError = error;
    ui::setCurrencyText(m_message, text, m_icons);
    m_message->setStyleSheet(ui::toneStyle(error ? ui::Tone::Red : ui::Tone::Green));
    m_message->setVisible(!text.isEmpty());
}

QString MapProfitPanel::recordedText(Step s) const { return ui::plainText(m_rows[size_t(s)].recorded); }
QString MapProfitPanel::headingText() const { return m_heading->text(); }
QString MapProfitPanel::rateText() const { return ui::plainText(m_rate); }
QString MapProfitPanel::investmentText() const { return ui::plainText(m_investment); }
QString MapProfitPanel::profitText() const { return ui::plainText(m_profit); }
QString MapProfitPanel::perMapText() const { return ui::plainText(m_perMap); }
QString MapProfitPanel::perHourText() const { return ui::plainText(m_perHour); }
QString MapProfitPanel::statusText() const { return m_status->text(); }
QString MapProfitPanel::messageText() const { return m_message->isVisibleTo(this) ? ui::plainText(m_message) : QString(); }

} // namespace qs
