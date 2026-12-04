#include "EditorTabs.h"

#include "EditorWidget.h"

#include <QFile>
#include <QFileInfo>
#include <QMessageBox>

EditorTabs::EditorTabs(QWidget *parent) : QTabWidget(parent) {
    setTabsClosable(true);
    setMovable(true);
    setDocumentMode(true);

    connect(this, &QTabWidget::tabCloseRequested, this, &EditorTabs::closeTab);
}

EditorWidget *EditorTabs::currentEditor() const {
    return qobject_cast<EditorWidget *>(currentWidget());
}

void EditorTabs::saveCurrent() {
    if (auto *editor = currentEditor())
        editor->save();
}

void EditorTabs::openFile(const QString &path) {
    if (QWidget *existing = m_openFiles.value(path)) {
        setCurrentWidget(existing);
        return;
    }

    QFile file(path);
    if (!file.open(QIODevice::ReadOnly | QIODevice::Text)) {
        QMessageBox::warning(this, "Error", "Cannot open " + path);
        return;
    }

    auto *editor = new EditorWidget;
    if (!editor->load(path)) {
        delete editor;
        return;
    }
    editor->setProperty("filePath", path);

    int index = addTab(editor, QFileInfo(path).fileName());
    setTabToolTip(index, path);
    setCurrentIndex(index);
    m_openFiles.insert(path, editor);

    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, &EditorTabs::cursorPositionChanged);
    connect(editor->document(), &QTextDocument::modificationChanged, editor, [this, editor](bool modified) {
        int i = indexOf(editor);
        if (i < 0)
            return;
        QString name = QFileInfo(editor->filePath()).fileName();
        setTabText(i, modified ? name + " *" : name);
    });
}

void EditorTabs::closeTab(int index) {
    QWidget *w = widget(index);
    auto *editor = qobject_cast<EditorWidget *>(w);
    if (editor && !confirmClose(editor))
        return;

    m_openFiles.remove(w->property("filePath").toString());
    removeTab(index);
    w->deleteLater();
}

bool EditorTabs::confirmClose(EditorWidget *editor) {
    if (!editor->document()->isModified())
        return true;

    setCurrentWidget(editor);
    auto answer = QMessageBox::question(this, "Несохранённые изменения",
        QString("Сохранить изменения в %1?").arg(QFileInfo(editor->filePath()).fileName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);

    if (answer == QMessageBox::Save) {
        if (editor->save())
            return true;
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить " + editor->filePath());
        return false;
    }
    return answer == QMessageBox::Discard;
}

bool EditorTabs::closeAll() {
    for (int i = 0; i < count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(widget(i));
        if (editor && !confirmClose(editor))
            return false;
    }
    return true;
}