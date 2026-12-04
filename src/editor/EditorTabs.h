#pragma once
#include <QTabWidget>
#include <QHash>

class EditorWidget;

class EditorTabs : public QTabWidget {
    Q_OBJECT
public:
    explicit EditorTabs(QWidget *parent = nullptr);

    void openFile(const QString &path);
    void saveCurrent();
    bool closeAll();
    EditorWidget *currentEditor() const;

signals:
    void cursorPositionChanged();

private:
    void closeTab(int index);
    bool confirmClose(EditorWidget *editor);

    QHash<QString, QWidget*> m_openFiles;
};