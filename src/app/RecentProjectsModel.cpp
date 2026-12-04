//
// Created by sanek on 05/12/2026.
//

#include "RecentProjectsModel.h"
#include <QDir>
#include <QFileInfo>

void RecentProjectsModel::setPaths(const QStringList &paths) {
    beginResetModel();
    m_paths = paths;
    endResetModel();
}

int RecentProjectsModel::rowCount(const QModelIndex &parent) const {
    return parent.isValid() ? 0 : m_paths.size();
}

QVariant RecentProjectsModel::data(const QModelIndex &index, int role) const {
    if (!index.isValid() || index.row() >= m_paths.size())
        return {};
    const QString &path = m_paths.at(index.row());
    switch (role) {
    case NameRole:
        return QFileInfo(path).fileName();
    case PathRole:
        return path;
    case DisplayPathRole: {
        QString shown = path;
        const QString home = QDir::homePath();
        if (shown.startsWith(home))
            shown = "~" + shown.mid(home.size());
        return QDir::toNativeSeparators(shown);
    }
    }
    return {};
}

QHash<int, QByteArray> RecentProjectsModel::roleNames() const {
    return {{NameRole, "name"}, {PathRole, "path"}, {DisplayPathRole, "displayPath"}};
}