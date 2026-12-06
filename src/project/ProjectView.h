#pragma once
#include <QDockWidget>

class QFileSystemModel;
class QTreeView;

class ProjectView : public QDockWidget {
    Q_OBJECT
public:
    explicit ProjectView(QWidget *parent = nullptr);
    void openFolder(const QString &path);

    signals:
        void fileActivated(const QString &path);
    void pathCreated(const QString &path, bool isDir);
    void pathRenamed(const QString &oldPath, const QString &newPath, bool isDir);
    void pathRemoved(const QString &path, bool isDir);

private:
    void showContextMenu(const QPoint &pos);
    void createFile(const QString &dir);
    void createFolder(const QString &dir);
    void renamePath(const QString &path);
    void removePath(const QString &path);
    QString askName(const QString &title, const QString &initial = {});

    QFileSystemModel *m_fsModel = nullptr;
    QTreeView *m_tree = nullptr;
};
