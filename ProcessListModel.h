#pragma once

#include <QAbstractListModel>
#include <QByteArray>
#include <QHash>
#include <QString>
#include <QVector>
#include <QtQmlIntegration/qqmlintegration.h>

//! One visible row of the process list (already formatted for display).
struct ProcessRow {
    QString name;
    QString cpu;
    QString memory;

    bool operator==(const ProcessRow &other) const
    {
        return name == other.name && cpu == other.cpu && memory == other.memory;
    }
    bool operator!=(const ProcessRow &other) const { return !(*this == other); }
};

/*!
 * \brief List model behind the process rows in the widget.
 *
 * The list is refreshed every two seconds. A QVariantList bound to a Repeater
 * made QML destroy and recreate every delegate on each tick (the values change
 * almost every sample), so a persistent model is used instead: rows are updated
 * in place via dataChanged() and only added/removed when the list length
 * changes (processCount or fewer/more processes found).
 */
class ProcessListModel : public QAbstractListModel
{
    Q_OBJECT
    QML_ELEMENT
    QML_UNCREATABLE("Provided by SystemMonitor.processModel")

public:
    enum Roles {
        NameRole = Qt::UserRole + 1,
        CpuRole,
        MemoryRole,
    };
    Q_ENUM(Roles)

    explicit ProcessListModel(QObject *parent = nullptr);

    int rowCount(const QModelIndex &parent = QModelIndex()) const override;
    QVariant data(const QModelIndex &index, int role = Qt::DisplayRole) const override;
    QHash<int, QByteArray> roleNames() const override;

    //! Replaces the contents, emitting only the signals needed for the change.
    void setRows(const QVector<ProcessRow> &rows);

private:
    QVector<ProcessRow> m_rows;
};
