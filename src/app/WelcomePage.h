//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QQuickWidget>

class RecentProjectsModel;
class QSortFilterProxyModel;

class WelcomePage : public QQuickWidget {
    Q_OBJECT
public:
    explicit WelcomePage(QWidget *parent = nullptr);
    void setRecentProjects(const QStringList &paths);

    signals:
        void openFolderRequested();
    void projectSelected(const QString &path);

private:
    RecentProjectsModel *m_model;
    QSortFilterProxyModel *m_proxy;
};