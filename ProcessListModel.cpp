#include "ProcessListModel.h"

#include <QVariant>

ProcessListModel::ProcessListModel(QObject *parent) : QAbstractListModel(parent) {}

int ProcessListModel::rowCount(const QModelIndex &parent) const
{
    return parent.isValid() ? 0 : m_rows.size();
}

QVariant ProcessListModel::data(const QModelIndex &index, int role) const
{
    if (!index.isValid() || index.row() < 0 || index.row() >= m_rows.size())
        return {};

    const ProcessRow &row = m_rows.at(index.row());
    switch (role) {
    case NameRole:
        return row.name;
    case CpuRole:
        return row.cpu;
    case MemoryRole:
        return row.memory;
    default:
        return {};
    }
}

QHash<int, QByteArray> ProcessListModel::roleNames() const
{
    return {
        {NameRole, "name"},
        {CpuRole, "cpu"},
        {MemoryRole, "memory"},
    };
}

void ProcessListModel::setRows(const QVector<ProcessRow> &rows)
{
    const int oldCount = m_rows.size();
    const int newCount = rows.size();
    const int common = qMin(oldCount, newCount);

    // Find the changed range inside the rows that exist in both versions and
    // update it in place, so the delegates for those rows are reused.
    int firstChanged = common;
    for (int i = 0; i < common; ++i) {
        if (m_rows.at(i) != rows.at(i)) {
            firstChanged = i;
            break;
        }
    }

    if (firstChanged < common) {
        int lastChanged = firstChanged;
        for (int i = common - 1; i > firstChanged; --i) {
            if (m_rows.at(i) != rows.at(i)) {
                lastChanged = i;
                break;
            }
        }
        for (int i = firstChanged; i <= lastChanged; ++i)
            m_rows[i] = rows.at(i);
        emit dataChanged(index(firstChanged), index(lastChanged), {NameRole, CpuRole, MemoryRole});
    }

    if (newCount < oldCount) {
        beginRemoveRows(QModelIndex(), newCount, oldCount - 1);
        m_rows.resize(newCount);
        endRemoveRows();
    } else if (newCount > oldCount) {
        beginInsertRows(QModelIndex(), oldCount, newCount - 1);
        for (int i = oldCount; i < newCount; ++i)
            m_rows.append(rows.at(i));
        endInsertRows();
    }
}
