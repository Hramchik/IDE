//
// Created by sanek on 05/12/2026.
//

#include "MainWindow.h"

#include "../editor/EditorTabs.h"
#include "../editor/EditorWidget.h"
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

MainWindow::MainWindow(QWidget *parent) : QMainWindow(parent) {
    setWindowTitle("IDE");
    resize(1200, 800);

    QMenu *fileMenu = menuBar()->addMenu("&File");

    QAction *openFolderAction = fileMenu->addAction("Open Folder...");
    openFolderAction->setShortcut(QKeySequence("Ctrl+K, Ctrl+O"));
    connect(openFolderAction, &QAction::triggered, this, [this] {
        QString dir = QFileDialog::getExistingDirectory(this, "Open Folder");
        if (!dir.isEmpty())
            openFolder(dir);
    });

    QAction *saveAction = fileMenu->addAction("&Save");
    saveAction->setShortcut(QKeySequence::Save);
    connect(saveAction, &QAction::triggered, this, [this] {
        m_tabs->saveCurrent();
    });

    fileMenu->addSeparator();
    QAction *quit = fileMenu->addAction("Exit");
    connect(quit, &QAction::triggered, this, &QWidget::close);

    m_project = new ProjectView(this);
    addDockWidget(Qt::LeftDockWidgetArea, m_project);

    m_tabs = new EditorTabs;
    setCentralWidget(m_tabs);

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
}

void MainWindow::openFolder(const QString &path) {
    m_project->openFolder(path);
    setWindowTitle(path + " — IDE");
    QSettings().setValue("project/lastFolder", path);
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