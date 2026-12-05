#include "EditorTabs.h"

#include "EditorWidget.h"
#include "TreeSitterHighlighter.h"
#include "../languages/LanguageRegistry.h"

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

    auto *editor = new EditorWidget;
    if (!editor->load(path)) {
        QMessageBox::warning(this, "Error", "Cannot open " + path);
        delete editor;
        return;
    }

    if (const Language *language = LanguageRegistry::instance().forFile(path))
        new TreeSitterHighlighter(editor->document(), *language, m_theme);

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

    if (editor)
        m_openFiles.remove(editor->filePath());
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

void EditorTabs::removeAll()
{
    while (count() > 0) {
        QWidget *w = widget(0);
        removeTab(0);
        w->deleteLater();
    }
    m_openFiles.clear();
}

void EditorTabs::setTheme(const Theme &theme) {
    m_theme = theme;
    for (int i = 0; i < count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(widget(i));
        if (!editor)
            continue;
        if (auto *highlighter = editor->document()->findChild<TreeSitterHighlighter *>())
            highlighter->setTheme(m_theme);
    }
}