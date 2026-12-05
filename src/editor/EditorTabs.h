#pragma once

#include "../languages/Theme.h"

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
    void removeAll();
    EditorWidget *currentEditor() const;
    void setTheme(const Theme &theme);

signals:
    void cursorPositionChanged();

private:
    void closeTab(int index);
    bool confirmClose(EditorWidget *editor);

    QHash<QString, QWidget*> m_openFiles;
    Theme m_theme;
};