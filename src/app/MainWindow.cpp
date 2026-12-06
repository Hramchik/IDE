//
// Created by sanek on 05/12/2026.
//

#include "MainWindow.h"
#include "WelcomePage.h"

#include "../editor/EditorTabs.h"
#include "../editor/EditorWidget.h"
#include "../editor/FindBar.h"
#include "../project/ProjectView.h"
#include "../plugins/LuaEngine.h"
#include "../languages/Theme.h"
#include "../languages/ThemeImport.h"

#include <QMenuBar>
#include <QJsonDocument>
#include <QMessageBox>
#include <QSaveFile>
#include <QFileInfo>
#include <QMenu>
#include <QAction>
#include <QFileDialog>
#include <QCloseEvent>
#include <QSettings>
#include <QLabel>
#include <QStatusBar>
#include <QDir>
#include <QTextCursor>
#include <QStackedWidget>
#include <QVBoxLayout>
#include <QCoreApplication>
#include <QEvent>
#include <QTimer>


MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("IDE");
    resize(1200, 800);

    QMenu *fileMenu = menuBar()->addMenu("&File");

    QAction *newFileAction = fileMenu->addAction("New File");
    newFileAction->setShortcut(QKeySequence::New);
    connect(newFileAction, &QAction::triggered, this, [this] {
        m_stack->setCurrentWidget(m_editorArea);
        m_tabs->newFile();
    });

    QAction *openFolderAction = fileMenu->addAction("Open Folder...");
    openFolderAction->setShortcut(QKeySequence("Ctrl+K, Ctrl+O"));
    connect(openFolderAction, &QAction::triggered, this, &MainWindow::chooseFolder);

    QAction *saveAction = fileMenu->addAction("&Save");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, [this] {
        m_tabs->saveCurrent();
    });
    QAction *saveAsAction = fileMenu->addAction("Save As...");
    saveAsAction->setShortcut(QKeySequence("Ctrl+Shift+S"));
    connect(saveAsAction, &QAction::triggered, this, [this] {
        m_tabs->saveCurrentAs();
    });

    QAction *closeProjectAction = fileMenu->addAction("Close Project");
    connect(closeProjectAction, &QAction::triggered, this, &MainWindow::closeProject);
    QAction *importThemeAction = fileMenu->addAction("Import Theme...");
    connect(importThemeAction, &QAction::triggered, this, &MainWindow::importTheme);
    QMenu *themeMenu = fileMenu->addMenu("Theme");
    connect(themeMenu, &QMenu::aboutToShow, this, [this, themeMenu] {
        themeMenu->clear();
        const QString current = QSettings().value("editor/theme", "dark").toString();
        for (const QString &name : Theme::available()) {
            QAction *action = themeMenu->addAction(name);
            action->setCheckable(true);
            action->setChecked(name == current);
            connect(action, &QAction::triggered, this, [this, name] { applyTheme(name); });
        }
    });
    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction("Exit");
    connect(quit, &QAction::triggered, this, &QWidget::close);

    m_project = new ProjectView(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_project);

    m_tabs = new EditorTabs;

    const QString themeName = QSettings().value("editor/theme", "dark").toString();
    m_tabs->setTheme(Theme::load(Theme::findFile(themeName)));
    m_findBar = new FindBar(m_tabs);
    m_editorArea = new QWidget;
    auto *editorLayout = new QVBoxLayout(m_editorArea);
    editorLayout->setContentsMargins(0, 0, 0, 0);
    editorLayout->setSpacing(0);
    editorLayout->addWidget(m_tabs);
    editorLayout->addWidget(m_findBar);

    QMenu *editMenu = menuBar()->addMenu("&Edit");
    QAction *findAction = editMenu->addAction("Find...");
    findAction->setShortcut(QKeySequence::Find);
    connect(findAction, &QAction::triggered, m_findBar, &FindBar::activate);

    m_welcome = new WelcomePage;
    m_stack = new QStackedWidget;
    m_stack->addWidget(m_welcome);
    m_stack->addWidget(m_editorArea);
    setCentralWidget(m_stack);

    connect(m_welcome, &WelcomePage::openFolderRequested, this, &MainWindow::chooseFolder);
    connect(m_welcome, &WelcomePage::projectSelected, this, &MainWindow::openFolder);

    connect(m_project, &ProjectView::fileActivated, m_tabs, &EditorTabs::openFile);
    connect(m_project, &ProjectView::pathRenamed, m_tabs, &EditorTabs::onPathRenamed);
    connect(m_project, &ProjectView::pathRemoved, m_tabs, &EditorTabs::onPathRemoved);

    m_cursorPos = new QLabel;
    statusBar()->addPermanentWidget(m_cursorPos);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updateCursorPos);
    connect(m_tabs, &EditorTabs::cursorPositionChanged, this, &MainWindow::updateCursorPos);

    m_lua = new LuaEngine(this);
    connect(m_lua, &LuaEngine::message, this, [this](const QString &text, int timeout) {
        statusBar()->showMessage(text, timeout);
    });
    m_lua->setEditorTabs(m_tabs);
    connect(m_tabs, &EditorTabs::bufferOpened, this, [this] {
        m_stack->setCurrentWidget(m_editorArea);
    });
    connect(m_project, &ProjectView::pathCreated, m_lua, &LuaEngine::pathCreated);
    connect(m_project, &ProjectView::pathRenamed, m_lua, &LuaEngine::pathRenamed);
    connect(m_project, &ProjectView::pathRemoved, m_lua, &LuaEngine::pathRemoved);

    QMenu *pluginsMenu = menuBar()->addMenu("&Plugins");
    connect(pluginsMenu, &QMenu::aboutToShow, this, [this, pluginsMenu] {
        fillPluginsMenu(pluginsMenu);
    });

    m_lua->loadAll();

    QSettings settings;
    restoreGeometry(settings.value("window/geometry").toByteArray());
    restoreState(settings.value("window/state").toByteArray());
    QString last = settings.value("project/lastFolder").toString();
    if (!last.isEmpty() && QDir(last).exists())
        openFolder(last);
    else
        showWelcome();

    QTimer::singleShot(0, m_lua, &LuaEngine::ideReady);
}

void MainWindow::openFolder(const QString &path) {
    if (!m_tabs->closeAll())
        return;
    m_tabs->removeAll();
    m_project->openFolder(path);
    setWindowTitle("IDE — " + path);
    QSettings settings;
    settings.setValue("project/lastFolder", path);
    QStringList recent = settings.value("project/recent").toStringList();
    recent.removeAll(path);
    recent.prepend(path);
    while (recent.size() > 10)
        recent.removeLast();
    settings.setValue("project/recent", recent);

    m_stack->setCurrentWidget(m_editorArea);
    m_project->show();
    m_lua->setProject(path);
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (!m_tabs->closeAll()) {
        event->ignore();
        return;
    }
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState());
    m_lua->ideShutdown();
    m_lua->unloadAll();
    event->accept();
}

void MainWindow::changeEvent(QEvent *event) {
    QMainWindow::changeEvent(event);
    if (event->type() == QEvent::ActivationChange && m_lua)
        m_lua->windowFocusChanged(isActiveWindow());
}

void MainWindow::updateCursorPos() {
    EditorWidget *editor = m_tabs->currentEditor();
    if (!editor) {
        m_cursorPos->clear();
        return;
    }
    QTextCursor c = editor->textCursor();
    m_cursorPos->setText(QString("Ln %1, Col %2   %3")
        .arg(c.blockNumber() + 1)
        .arg(c.positionInBlock() + 1)
        .arg(editor->isCrlf() ? "CRLF" : "LF"));
}

void MainWindow::chooseFolder() {
    QString dir = QFileDialog::getExistingDirectory(this, "Open Folder");
    if (!dir.isEmpty())
        openFolder(dir);
}

void MainWindow::showWelcome() {
    m_welcome->setRecentProjects(QSettings().value("project/recent").toStringList());
    m_stack->setCurrentWidget(m_welcome);
    m_findBar->hide();
    m_project->hide();
    setWindowTitle("IDE");
}

void MainWindow::closeProject() {
    if (!m_tabs->closeAll())
        return;
    m_tabs->removeAll();
    QSettings().remove("project/lastFolder");
    showWelcome();
    m_lua->setProject({});
}

void MainWindow::fillPluginsMenu(QMenu *menu) {
    qDeleteAll(menu->findChildren<QMenu *>(Qt::FindDirectChildrenOnly));
    menu->clear();

    const QList<PluginMenuEntry> entries = m_lua->menuEntries();
    for (const PluginMenuEntry &entry : entries) {
        QMenu *pluginMenu = menu->addMenu(entry.name);
        if (entry.commands.isEmpty())
            pluginMenu->addAction("Нет команд")->setEnabled(false);
        for (const PluginCommandEntry &command : entry.commands) {
            QAction *action = pluginMenu->addAction(command.title);
            action->setEnabled(command.enabled);
            const QString id = command.id;
            connect(action, &QAction::triggered, this, [this, id] { m_lua->executeFromMenu(id); });
        }
    }

    if (!entries.isEmpty())
        menu->addSeparator();
    QAction *reloadAll = menu->addAction("Перезагрузить все");
    connect(reloadAll, &QAction::triggered, m_lua, &LuaEngine::reloadAll);
}

void MainWindow::importTheme() {
    const QString path = QFileDialog::getOpenFileName(this, "Import Theme", {}, "VS Code theme (*.json)");
    if (path.isEmpty())
        return;

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        QMessageBox::warning(this, "Import Theme", "Cannot open " + path);
        return;
    }

    QString error;
    const std::optional<QJsonObject> converted = ThemeImport::convert(file.readAll(), error);
    if (!converted) {
        QMessageBox::warning(this, "Import Theme", "Cannot import theme: " + error);
        return;
    }

    const QString name = QFileInfo(path).completeBaseName();
    QDir().mkpath(Theme::userThemesDir());
    QSaveFile out(Theme::userThemesDir() + "/" + name + ".json");
    if (!out.open(QIODevice::WriteOnly) || out.write(QJsonDocument(*converted).toJson()) < 0 || !out.commit()) {
        QMessageBox::warning(this, "Import Theme", "Cannot save theme");
        return;
    }

    applyTheme(name);
    statusBar()->showMessage("Theme imported: " + name, 5000);
}

void MainWindow::applyTheme(const QString &name) {
    const QString previous = QSettings().value("editor/theme", "dark").toString();
    QSettings().setValue("editor/theme", name);
    m_tabs->setTheme(Theme::load(Theme::findFile(name)));
    if (name != previous)
        m_lua->themeChanged(name);
}
