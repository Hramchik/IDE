//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QMainWindow>

class ProjectView;
class EditorTabs;
class QCloseEvent;
class QEvent;
class QLabel;
class QMenu;
class QStackedWidget;

class WelcomePage;
class FindBar;
class LuaEngine;

class MainWindow : public QMainWindow {
    Q_OBJECT
public:
    explicit MainWindow(QWidget *parent = nullptr);
protected:
    void closeEvent(QCloseEvent *event) override;
    void changeEvent(QEvent *event) override;
private:
    void openFolder(const QString &path);

    void updateCursorPos();
    QLabel *m_cursorPos = nullptr;

    ProjectView *m_project = nullptr;
    EditorTabs *m_tabs = nullptr;

    void chooseFolder();
    void showWelcome();
    void closeProject();
    WelcomePage *m_welcome = nullptr;
    QStackedWidget *m_stack = nullptr;

    FindBar *m_findBar = nullptr;
    QWidget *m_editorArea = nullptr;
    LuaEngine *m_lua = nullptr;

    void fillPluginsMenu(QMenu *menu);

    void importTheme();
    void applyTheme(const QString &name);
};
