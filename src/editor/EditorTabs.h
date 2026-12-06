#pragma once

#include "../languages/Theme.h"

#include <QTabWidget>
#include <QHash>
#include <QPointer>

class EditorWidget;

class EditorTabs : public QTabWidget {
    Q_OBJECT
public:
    explicit EditorTabs(QWidget *parent = nullptr);

    void newFile();
    void openFile(const QString &path);
    EditorWidget *openEditor(const QString &path, QString &error);
    void saveCurrent();
    void saveCurrentAs();
    bool saveBuffer(EditorWidget *editor, QString &error);
    bool closeAll();
    void removeAll();
    EditorWidget *currentEditor() const;
    QList<EditorWidget *> editors() const;
    EditorWidget *editorById(int id) const;
    void setTheme(const Theme &theme);
    void onPathRenamed(const QString &oldPath, const QString &newPath);
    void onPathRemoved(const QString &path);

    signals:
        void cursorPositionChanged();
    void bufferOpened(EditorWidget *editor);
    void bufferClosed(int id, const QString &path);
    void bufferActivated(EditorWidget *editor, EditorWidget *previous);
    void bufferDirtyChanged(EditorWidget *editor, bool dirty);
    void bufferBeforeSave(EditorWidget *editor);
    void bufferSaved(EditorWidget *editor);
    void bufferPathChanged(EditorWidget *editor, const QString &oldPath, const QString &newPath);

private:
    EditorWidget *open(const QString &rawPath, bool interactive, QString &error);
    void addEditor(EditorWidget *editor);
    void setupHighlighter(EditorWidget *editor);
    void updateTabTitle(EditorWidget *editor);
    bool saveEditor(EditorWidget *editor);
    bool saveEditorAs(EditorWidget *editor);
    bool writeEditor(EditorWidget *editor);
    void closeTab(int index);
    void detachEditor(EditorWidget *editor);
    bool confirmClose(EditorWidget *editor);
    void notifyActivated();
    QList<EditorWidget *> editorsUnder(const QString &path) const;

    QHash<QString, QWidget*> m_openFiles;
    Theme m_theme;
    int m_untitledCount = 0;
    QPointer<EditorWidget> m_active;
    bool m_quiet = false;
};
