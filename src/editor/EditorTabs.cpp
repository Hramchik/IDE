#include "EditorTabs.h"

#include "EditorWidget.h"
#include "TreeSitterHighlighter.h"
#include "../languages/LanguageRegistry.h"

#include <QFileDialog>
#include <QFileInfo>
#include <QMessageBox>

namespace {
    QString normalized(const QString &path) {
        return QFileInfo(path).absoluteFilePath();
    }
}

EditorTabs::EditorTabs(QWidget *parent) : QTabWidget(parent) {
    setTabsClosable(true);
    setMovable(true);
    setDocumentMode(true);

    connect(this, &QTabWidget::tabCloseRequested, this, &EditorTabs::closeTab);
}

EditorWidget *EditorTabs::currentEditor() const {
    return qobject_cast<EditorWidget *>(currentWidget());
}

void EditorTabs::newFile() {
    auto *editor = new EditorWidget;
    editor->setUntitledName(QString("Untitled-%1").arg(++m_untitledCount));
    addEditor(editor);
}

void EditorTabs::openFile(const QString &rawPath) {
    const QString path = normalized(rawPath);
    if (QWidget *existing = m_openFiles.value(path)) {
        setCurrentWidget(existing);
        return;
    }

    constexpr qint64 kLargeFileBytes = 50LL * 1024 * 1024;
    const qint64 size = QFileInfo(path).size();
    if (size > kLargeFileBytes) {
        const auto answer = QMessageBox::question(this, "Большой файл",
            QString("Файл весит %1 МБ, открытие может занять время. Открыть?")
                .arg(size / (1024 * 1024)));
        if (answer != QMessageBox::Yes)
            return;
    }
    auto *editor = new EditorWidget;
    if (!editor->load(path)) {
        QMessageBox::warning(this, "Ошибка", "Не удалось открыть " + path + "\nФайл недоступен или не в UTF-8.");
        delete editor;
        return;
    }
    m_openFiles.insert(path, editor);
    addEditor(editor);
}

void EditorTabs::saveCurrent() {
    if (auto *editor = currentEditor())
        saveEditor(editor);
}

void EditorTabs::saveCurrentAs() {
    if (auto *editor = currentEditor())
        saveEditorAs(editor);
}

void EditorTabs::addEditor(EditorWidget *editor) {
    setupHighlighter(editor);
    setCurrentIndex(addTab(editor, editor->displayName()));
    updateTabTitle(editor);

    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, &EditorTabs::cursorPositionChanged);
    connect(editor->document(), &QTextDocument::modificationChanged, editor, [this, editor] {
        updateTabTitle(editor);
    });
}

void EditorTabs::setupHighlighter(EditorWidget *editor) {
    delete editor->document()->findChild<TreeSitterHighlighter *>();
    if (editor->filePath().isEmpty())
        return;

    constexpr int kMaxHighlightChars = 2'000'000;
    if (editor->document()->characterCount() > kMaxHighlightChars)
        return;

    if (const Language *language = LanguageRegistry::instance().forFile(editor->filePath()))
        new TreeSitterHighlighter(editor->document(), *language, m_theme);
}

void EditorTabs::updateTabTitle(EditorWidget *editor) {
    int i = indexOf(editor);
    if (i < 0)
        return;
    QString name = editor->displayName();
    setTabText(i, editor->document()->isModified() ? name + " *" : name);
    setTabToolTip(i, editor->filePath());
}

bool EditorTabs::saveEditor(EditorWidget *editor) {
    if (editor->filePath().isEmpty())
        return saveEditorAs(editor);
    if (editor->save())
        return true;
    QMessageBox::warning(this, "Ошибка", "Не удалось сохранить " + editor->filePath());
    return false;
}

bool EditorTabs::saveEditorAs(EditorWidget *editor) {
    const QString suggested = editor->filePath().isEmpty() ? editor->displayName() : editor->filePath();
    const QString chosen = QFileDialog::getSaveFileName(this, "Save As", suggested);
    if (chosen.isEmpty())
        return false;
    const QString path = normalized(chosen);

    QWidget *other = m_openFiles.value(path);
    if (other && other != editor) {
        QMessageBox::warning(this, "Save As", path + " уже открыт в другой вкладке");
        return false;
    }

    const QString oldPath = editor->filePath();
    if (!editor->saveAs(path)) {
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить " + path);
        return false;
    }
    m_openFiles.remove(oldPath);
    m_openFiles.insert(path, editor);
    setupHighlighter(editor);
    updateTabTitle(editor);
    return true;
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
        QString("Сохранить изменения в %1?").arg(editor->displayName()),
        QMessageBox::Save | QMessageBox::Discard | QMessageBox::Cancel,
        QMessageBox::Save);

    if (answer == QMessageBox::Save)
        return saveEditor(editor);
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

QList<EditorWidget *> EditorTabs::editorsUnder(const QString &path) const {
    const QString base = normalized(path);
    QList<EditorWidget *> result;
    for (auto it = m_openFiles.begin(); it != m_openFiles.end(); ++it) {
        if (it.key() != base && !it.key().startsWith(base + '/'))
            continue;
        if (auto *editor = qobject_cast<EditorWidget *>(it.value()))
            result << editor;
    }
    return result;
}

void EditorTabs::onPathRenamed(const QString &oldPath, const QString &newPath) {
    for (EditorWidget *editor : editorsUnder(oldPath)) {
        const QString filePath = normalized(newPath) + editor->filePath().mid(normalized(oldPath).size());        m_openFiles.remove(editor->filePath());
        editor->setFilePath(filePath);
        m_openFiles.insert(filePath, editor);
        setupHighlighter(editor);
        updateTabTitle(editor);
    }
}

void EditorTabs::onPathRemoved(const QString &path) {
    for (EditorWidget *editor : editorsUnder(path)) {
        m_openFiles.remove(editor->filePath());
        if (editor->document()->isModified()) {
            editor->setUntitledName(editor->displayName());
            editor->setFilePath({});
            updateTabTitle(editor);
        } else {
            removeTab(indexOf(editor));
            editor->deleteLater();
        }
    }
}