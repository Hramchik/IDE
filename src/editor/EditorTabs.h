#pragma once

#include "../languages/Theme.h"

#include <QTabWidget>
#include <QHash>

class EditorWidget;

class EditorTabs : public QTabWidget {
    Q_OBJECT
public:
    explicit EditorTabs(QWidget *parent = nullptr);

    void newFile();
    void openFile(const QString &path);
    void saveCurrent();
    void saveCurrentAs();
    bool closeAll();
    void removeAll();
    EditorWidget *currentEditor() const;
    void setTheme(const Theme &theme);
    void onPathRenamed(const QString &oldPath, const QString &newPath);
    void onPathRemoved(const QString &path);

    signals:
        void cursorPositionChanged();

private:
    void addEditor(EditorWidget *editor);
    void setupHighlighter(EditorWidget *editor);
    void updateTabTitle(EditorWidget *editor);
    bool saveEditor(EditorWidget *editor);
    bool saveEditorAs(EditorWidget *editor);
    void closeTab(int index);
    bool confirmClose(EditorWidget *editor);
    QList<EditorWidget *> editorsUnder(const QString &path) const;

    QHash<QString, QWidget*> m_openFiles;
    Theme m_theme;
    int m_untitledCount = 0;
};