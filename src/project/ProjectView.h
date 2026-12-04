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

private:
    QFileSystemModel *m_fsModel = nullptr;
    QTreeView *m_tree = nullptr;
};