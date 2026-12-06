#include "core/price_history_model.h"

#include "core/currency_icons.h"
#include "core/dashboard_format.h"

#include <QColor>

namespace qs {

PriceHistoryModel::PriceHistoryModel(QObject *parent) : QAbstractTableModel(parent) {}

int PriceHistoryModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : int(m_rows.size());
}

int PriceHistoryModel::columnCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : ColumnCount;
}

QString PriceHistoryModel::itemText(const price::Result &r)
{
    if (r.status == price::Status::NotAnItem || !r.item)
        return QStringLiteral("(not an item)");
    const QString title = price::itemTitle(*r.item);
    const QString details = price::itemDetails(*r.item);
    QString s = details.isEmpty() ? title : title + QStringLiteral(" (") + details + QLatin1Char(')');
    if (r.strongBase)
        s += QStringLiteral(" · Strong base");
    return s;
}

QString PriceHistoryModel::estimateText(const price::Result &r)
{
    if (r.status != price::Status::Priced || !r.median)
        return QStringLiteral("–");
    QString s = price::estimateText(r); // display currency; "≥ 40 c" for a floor
    const QString range = price::rangeValuesText(r); // "a – b <unit>"
    if (!range.isEmpty())
        s += QStringLiteral("  (") + range + QLatin1Char(')');
    return s;
}

QVariant PriceHistoryModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() >= m_rows.size())
        return {};
    const Entry &e = m_rows.at(index.row());
    const price::Result &r = e.result;
    if (role == Qt::DisplayRole) {
        switch (index.column()) {
        case TimeCol: return e.at.toString(QStringLiteral("HH:mm:ss"));
        case ItemCol: return itemText(r);
        case EstimateCol: return estimateText(r);
        case SourceCol: {
            QString s = price::sourceText(r.source);
            if (r.stale && !s.isEmpty())
                s += QStringLiteral(" (stale)");
            return s.isEmpty() ? QStringLiteral("–") : s;
        }
        case StatusCol: {
            QString s = price::isFloor(r) ? QStringLiteral("Floor price") : price::statusLabel(r.status);
            const QString conf = price::confidenceText(r.confidence);
            if (r.status == price::Status::Priced && !conf.isEmpty())
                s += QStringLiteral(", ") + conf.toLower();
            return s;
        }
        default: return {};
        }
    }
    if (role == kCurrencyKeysRole && index.column() == ItemCol && r.item && r.status != price::Status::NotAnItem) {
        QStringList keys;
        for (const QString &k : {r.item->name, r.item->baseType})
            if (!k.isEmpty())
                keys << k;
        return keys;
    }
    if (role == Qt::ToolTipRole) {
        if (index.column() == TimeCol)
            return e.at.toString(Qt::ISODate);
        if (index.column() == EstimateCol && price::isFloor(r))
            return price::floorNoteText(r);
        if (index.column() == ItemCol) {
            const QString strong = price::strongBaseText(r);
            if (!strong.isEmpty())
                return strong;
        }
        if (!r.league.isEmpty())
            return QStringLiteral("League: ") + r.league;
        return {};
    }
    if (role == Qt::TextAlignmentRole && index.column() == EstimateCol)
        return QVariant(Qt::AlignRight | Qt::AlignVCenter);
    if (role == Qt::ForegroundRole && r.status != price::Status::Priced && index.column() != TimeCol)
        return QColor(0x6b, 0x72, 0x80);
    return {};
}

QVariant PriceHistoryModel::headerData(int section, Qt::Orientation orientation, int role) const
{
    if (orientation != Qt::Horizontal || role != Qt::DisplayRole)
        return {};
    switch (section) {
    case TimeCol: return QStringLiteral("Time");
    case ItemCol: return QStringLiteral("Item");
    case EstimateCol: return QStringLiteral("Estimate (each)");
    case SourceCol: return QStringLiteral("Source");
    case StatusCol: return QStringLiteral("Result");
    default: return {};
    }
}

void PriceHistoryModel::add(const price::Result &result, const QDateTime &at)
{
    if (m_rows.size() >= kMaxRows) {
        beginRemoveRows({}, kMaxRows - 1, int(m_rows.size()) - 1);
        m_rows.resize(kMaxRows - 1);
        endRemoveRows();
    }
    beginInsertRows({}, 0, 0);
    m_rows.prepend(Entry{at, result});
    endInsertRows();
}

void PriceHistoryModel::clear()
{
    if (m_rows.isEmpty())
        return;
    beginResetModel();
    m_rows.clear();
    endResetModel();
}

} // namespace qs
