//
// Created by sanek on 05/12/2026.
//

#include "MainWindow.h"
#include "WelcomePage.h"

#include "../editor/EditorTabs.h"
#include "../editor/EditorWidget.h"
#include "../editor/FindBar.h"
#include "../project/ProjectView.h"

#include <QMenuBar>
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

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("IDE");
    resize(1200, 800);

    QMenu *fileMenu = menuBar()->addMenu("&File");

    QAction *openFolderAction = fileMenu->addAction("Open Folder...");
    openFolderAction->setShortcut(QKeySequence("Ctrl+K, Ctrl+O"));
    connect(openFolderAction, &QAction::triggered, this, &MainWindow::chooseFolder);

    QAction *saveAction = fileMenu->addAction("&Save");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, [this] {
        m_tabs->saveCurrent();
    });

    QAction *closeProjectAction = fileMenu->addAction("Close Project");
    connect(closeProjectAction, &QAction::triggered, this, &MainWindow::closeProject);
    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction("Exit");
    connect(quit, &QAction::triggered, this, &QWidget::close);

    m_project = new ProjectView(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_project);

    m_tabs = new EditorTabs;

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

    m_cursorPos = new QLabel;
    statusBar()->addPermanentWidget(m_cursorPos);
    connect(m_tabs, &QTabWidget::currentChanged, this, &MainWindow::updateCursorPos);
    connect(m_tabs, &EditorTabs::cursorPositionChanged, this, &MainWindow::updateCursorPos);

    QSettings settings;
    restoreGeometry(settings.value("window/geometry").toByteArray());
    restoreState(settings.value("window/state").toByteArray());
    QString last = settings.value("project/lastFolder").toString();
    if (!last.isEmpty() && QDir(last).exists())
        openFolder(last);
    else
        showWelcome();
}

void MainWindow::openFolder(const QString &path) {
    m_project->openFolder(path);
    setWindowTitle(path + " — IDE");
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
}

void MainWindow::closeEvent(QCloseEvent *event) {
    if (!m_tabs->closeAll()) {
        event->ignore();
        return;
    }
    QSettings settings;
    settings.setValue("window/geometry", saveGeometry());
    settings.setValue("window/state", saveState());
    event->accept();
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
}