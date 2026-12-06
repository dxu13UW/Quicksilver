#pragma once
// The command center's "Price checks" tab (F5): this session's checks, newest
// first, from PriceHistoryModel. Read-only; "Clear" empties the list.

#include <QWidget>

class QLabel;
class QPushButton;
class QStackedWidget;
class QTableView;

namespace qs {

class CurrencyIcons;
class PriceHistoryModel;

class PriceHistoryPanel : public QWidget {
    Q_OBJECT
public:
    explicit PriceHistoryPanel(PriceHistoryModel *model, QWidget *parent = nullptr);

    // Currency icons for amounts and currency item names (optional).
    void setCurrencyIcons(CurrencyIcons *icons);

    QTableView *table() const { return m_table; }
    bool showingEmptyMessage() const;
    QString summaryText() const;
    QString emptyText() const;
    // Named in the "no checks yet" message.
    void setHotkeyName(const QString &name);

private:
    void refresh();

    PriceHistoryModel *m_model;
    QLabel *m_summary = nullptr;
    QPushButton *m_clear = nullptr;
    QStackedWidget *m_pages = nullptr;
    QTableView *m_table = nullptr;
    QLabel *m_empty = nullptr;
};

} // namespace qs
