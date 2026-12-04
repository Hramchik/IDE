//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QAbstractListModel>
#include <QStringList>

class RecentProjectsModel : public QAbstractListModel {
    Q_OBJECT
public:
    enum Role { NameRole = Qt::UserRole + 1, PathRole, DisplayPathRole };

    using QAbstractListModel::QAbstractListModel;
    void setPaths(const QStringList &paths);

    int rowCount(const QModelIndex &parent = {}) const override;
    QVariant data(const QModelIndex &index, int role) const override;
    QHash<int, QByteArray> roleNames() const override;

private:
    QStringList m_paths;
};
