#pragma once
// This session's price checks for the command center (F5; PROTOCOL "History":
// the client keeps it, from price.result messages). In memory only, newest
// first, capped at kMaxRows.

#include "core/price_result.h"

#include <QAbstractTableModel>
#include <QDateTime>
#include <QVector>

namespace qs {

class PriceHistoryModel : public QAbstractTableModel {
    Q_OBJECT
public:
    enum Column { TimeCol, ItemCol, EstimateCol, SourceCol, StatusCol, ColumnCount };
    static constexpr int kMaxRows = 500;

    struct Entry {
        QDateTime at;
        price::Result result;
    };

    explicit PriceHistoryModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = {}) const override;
    int columnCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QVariant headerData(int section, Qt::Orientation orientation, int role = Qt::DisplayRole) const override;

    const Entry &entry(int row) const { return m_rows.at(row); }

    // Cell text, shared by data() and the tests.
    static QString itemText(const price::Result &r);
    static QString estimateText(const price::Result &r);

public slots:
    void add(const qs::price::Result &result, const QDateTime &at);
    void clear();

private:
    QVector<Entry> m_rows; // newest first
};

} // namespace qs
