#include "ProjectView.h"

#include <QFileSystemModel>
#include <QTreeView>

ProjectView::ProjectView(QWidget *parent) : QDockWidget("Project", parent) {
    setObjectName("ProjectDock");

    m_fsModel = new QFileSystemModel(this);

    m_tree = new QTreeView;
    m_tree->setModel(m_fsModel);
    m_tree->setHeaderHidden(true);
    for (int col = 1; col < m_fsModel->columnCount(); ++col)
        m_tree->hideColumn(col);

    setWidget(m_tree);

    connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &idx) {
        if (!m_fsModel->isDir(idx))
            emit fileActivated(m_fsModel->filePath(idx));
    });
}

void ProjectView::openFolder(const QString &path) {
    m_fsModel->setRootPath(path);
    m_tree->setRootIndex(m_fsModel->index(path));
}