//
// Created by sanek on 05/12/2026.
//

#include "WelcomePage.h"
#include "RecentProjectsModel.h"
#include <QCoreApplication>
#include <QQmlContext>
#include <QSortFilterProxyModel>

WelcomePage::WelcomePage(QWidget *parent)
    : QQuickWidget(parent),
      m_model(new RecentProjectsModel(this)),
      m_proxy(new QSortFilterProxyModel(this)) {
    m_proxy->setSourceModel(m_model);
    m_proxy->setFilterRole(RecentProjectsModel::PathRole);
    m_proxy->setFilterCaseSensitivity(Qt::CaseInsensitive);

    rootContext()->setContextProperty("welcome", this);
    rootContext()->setContextProperty("recentProjects", m_proxy);
    rootContext()->setContextProperty("appTitle",
        QCoreApplication::applicationName() + " " + QCoreApplication::applicationVersion());

    setResizeMode(QQuickWidget::SizeRootObjectToView);
    setSource(QUrl("qrc:/qt/qml/IDE/src/qml/WelcomePage.qml"));
}

void WelcomePage::setRecentProjects(const QStringList &paths) {
    m_model->setPaths(paths);
}