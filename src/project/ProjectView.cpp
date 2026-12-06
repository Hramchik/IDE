#include "ProjectView.h"

#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QFileSystemModel>
#include <QInputDialog>
#include <QLineEdit>
#include <QMenu>
#include <QMessageBox>
#include <QTreeView>

ProjectView::ProjectView(QWidget *parent) : QDockWidget("Project", parent) {
    setObjectName("ProjectDock");

    m_fsModel = new QFileSystemModel(this);

    m_tree = new QTreeView;
    m_tree->setModel(m_fsModel);
    m_tree->setHeaderHidden(true);
    for (int col = 1; col < m_fsModel->columnCount(); ++col)
        m_tree->hideColumn(col);
    m_tree->setContextMenuPolicy(Qt::CustomContextMenu);

    setWidget(m_tree);

    connect(m_tree, &QTreeView::doubleClicked, this, [this](const QModelIndex &idx) {
        if (!m_fsModel->isDir(idx))
            emit fileActivated(m_fsModel->filePath(idx));
    });
    connect(m_tree, &QTreeView::customContextMenuRequested, this, &ProjectView::showContextMenu);
}

void ProjectView::openFolder(const QString &path) {
    m_fsModel->setRootPath(path);
    m_tree->setRootIndex(m_fsModel->index(path));
}

void ProjectView::showContextMenu(const QPoint &pos) {
    const QModelIndex index = m_tree->indexAt(pos);
    const QString path = index.isValid() ? m_fsModel->filePath(index) : m_fsModel->rootPath();
    const QString dir = index.isValid() && !m_fsModel->isDir(index) ? QFileInfo(path).absolutePath() : path;

    QMenu menu;
    menu.addAction("New File...", this, [this, dir] { createFile(dir); });
    menu.addAction("New Folder...", this, [this, dir] { createFolder(dir); });
    if (index.isValid()) {
        menu.addSeparator();
        menu.addAction("Rename...", this, [this, path] { renamePath(path); });
        menu.addAction("Delete", this, [this, path] { removePath(path); });
    }
    menu.exec(m_tree->viewport()->mapToGlobal(pos));
}

QString ProjectView::askName(const QString &title, const QString &initial) {
    bool ok = false;
    const QString name = QInputDialog::getText(this, title, "Name:", QLineEdit::Normal, initial, &ok).trimmed();
    if (!ok || name.isEmpty())
        return {};
    if (name == "." || name == ".." || name.contains('/') || name.contains('\\')) {
        QMessageBox::warning(this, title, "Недопустимое имя");
        return {};
    }
    return name;
}

void ProjectView::createFile(const QString &dir) {
    const QString name = askName("New File");
    if (name.isEmpty())
        return;
    const QString path = QDir(dir).filePath(name);
    QFile file(path);
    if (file.exists() || !file.open(QIODevice::WriteOnly)) {
        QMessageBox::warning(this, "New File", "Не удалось создать " + path);
        return;
    }
    file.close();
    emit pathCreated(path, false);
    emit fileActivated(path);
}

void ProjectView::createFolder(const QString &dir) {
    const QString name = askName("New Folder");
    if (name.isEmpty())
        return;
    if (!QDir(dir).mkdir(name)) {
        QMessageBox::warning(this, "New Folder", "Не удалось создать " + QDir(dir).filePath(name));
        return;
    }
    emit pathCreated(QDir(dir).filePath(name), true);
}

void ProjectView::renamePath(const QString &path) {
    const QFileInfo info(path);
    const bool isDir = info.isDir();
    const QString name = askName("Rename", info.fileName());
    if (name.isEmpty() || name == info.fileName())
        return;
    const QString newPath = info.dir().filePath(name);
    const bool caseOnly = name.compare(info.fileName(), Qt::CaseInsensitive) == 0;
    if (!caseOnly && QFileInfo::exists(newPath)) {
        QMessageBox::warning(this, "Rename", "Не удалось переименовать " + info.fileName());
        return;
    }

    bool ok = false;
    if (caseOnly) {
        QString tmp = newPath + ".tmp";
        int n = 0;
        while (QFileInfo::exists(tmp))
            tmp = newPath + ".tmp" + QString::number(++n);
        ok = QDir().rename(path, tmp) && QDir().rename(tmp, newPath);
        if (!ok && QFileInfo::exists(tmp))
            QDir().rename(tmp, path);
    } else {
        ok = QDir().rename(path, newPath);
    }
    if (!ok) {
        QMessageBox::warning(this, "Rename", "Не удалось переименовать " + info.fileName());
        return;
    }
    emit pathRenamed(path, newPath, isDir);
}

void ProjectView::removePath(const QString &path) {
    const auto answer = QMessageBox::question(this, "Delete",
        QString("Переместить %1 в корзину?").arg(QFileInfo(path).fileName()));
    if (answer != QMessageBox::Yes)
        return;
    const bool isDir = QFileInfo(path).isDir();
    if (!QFile::moveToTrash(path)) {
        QMessageBox::warning(this, "Delete", "Не удалось удалить " + path);
        return;
    }
    emit pathRemoved(path, isDir);
}
