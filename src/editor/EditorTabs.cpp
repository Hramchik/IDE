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
    connect(this, &QTabWidget::currentChanged, this, [this] {
        if (!m_quiet)
            notifyActivated();
    });
}

EditorWidget *EditorTabs::currentEditor() const {
    return qobject_cast<EditorWidget *>(currentWidget());
}

QList<EditorWidget *> EditorTabs::editors() const {
    QList<EditorWidget *> result;
    for (int i = 0; i < count(); ++i) {
        if (auto *editor = qobject_cast<EditorWidget *>(widget(i)))
            result << editor;
    }
    return result;
}

EditorWidget *EditorTabs::editorById(int id) const {
    for (int i = 0; i < count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(widget(i));
        if (editor && editor->id() == id)
            return editor;
    }
    return nullptr;
}

void EditorTabs::newFile() {
    auto *editor = new EditorWidget;
    editor->setUntitledName(QString("Untitled-%1").arg(++m_untitledCount));
    addEditor(editor);
}

void EditorTabs::openFile(const QString &path) {
    QString error;
    open(path, true, error);
}

EditorWidget *EditorTabs::openEditor(const QString &path, QString &error) {
    return open(path, false, error);
}

EditorWidget *EditorTabs::open(const QString &rawPath, bool interactive, QString &error) {
    const QString path = normalized(rawPath);
    if (QWidget *existing = m_openFiles.value(path)) {
        setCurrentWidget(existing);
        return qobject_cast<EditorWidget *>(existing);
    }

    constexpr qint64 kLargeFileBytes = 50LL * 1024 * 1024;
    const qint64 size = QFileInfo(path).size();
    if (size > kLargeFileBytes) {
        if (!interactive) {
            error = QString("файл больше %1 МБ").arg(kLargeFileBytes / (1024 * 1024));
            return nullptr;
        }
        const auto answer = QMessageBox::question(this, "Большой файл",
            QString("Файл весит %1 МБ, открытие может занять время. Открыть?")
                .arg(size / (1024 * 1024)));
        if (answer != QMessageBox::Yes)
            return nullptr;
    }
    auto *editor = new EditorWidget;
    if (!editor->load(path)) {
        error = "не удалось открыть " + path + ": файл недоступен или не в UTF-8";
        if (interactive)
            QMessageBox::warning(this, "Ошибка", "Не удалось открыть " + path + "\nФайл недоступен или не в UTF-8.");
        delete editor;
        return nullptr;
    }
    m_openFiles.insert(path, editor);
    addEditor(editor);
    return editor;
}

void EditorTabs::saveCurrent() {
    if (auto *editor = currentEditor())
        saveEditor(editor);
}

void EditorTabs::saveCurrentAs() {
    if (auto *editor = currentEditor())
        saveEditorAs(editor);
}

bool EditorTabs::saveBuffer(EditorWidget *editor, QString &error) {
    if (editor->filePath().isEmpty()) {
        error = "у вкладки нет пути";
        return false;
    }
    if (writeEditor(editor))
        return true;
    error = "не удалось сохранить " + editor->filePath();
    return false;
}

void EditorTabs::addEditor(EditorWidget *editor) {
    setupHighlighter(editor);
    const bool quiet = m_quiet;
    m_quiet = true;
    addTab(editor, editor->displayName());
    m_quiet = quiet;
    updateTabTitle(editor);

    connect(editor, &QPlainTextEdit::cursorPositionChanged, this, &EditorTabs::cursorPositionChanged);
    connect(editor->document(), &QTextDocument::modificationChanged, editor, [this, editor](bool changed) {
        updateTabTitle(editor);
        emit bufferDirtyChanged(editor, changed);
    });

    QPointer<EditorWidget> guard(editor);
    emit bufferOpened(editor);
    if (!guard)
        return;
    setCurrentWidget(editor);
    if (!m_quiet)
        notifyActivated();
}

void EditorTabs::notifyActivated() {
    EditorWidget *current = currentEditor();
    if (current == m_active)
        return;
    EditorWidget *previous = m_active;
    m_active = current;
    if (current)
        emit bufferActivated(current, previous);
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

bool EditorTabs::writeEditor(EditorWidget *editor) {
    QPointer<EditorWidget> guard(editor);
    emit bufferBeforeSave(editor);
    if (!guard || !editor->save())
        return false;
    emit bufferSaved(editor);
    return true;
}

bool EditorTabs::saveEditor(EditorWidget *editor) {
    if (editor->filePath().isEmpty())
        return saveEditorAs(editor);
    if (writeEditor(editor))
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

    QPointer<EditorWidget> guard(editor);
    emit bufferBeforeSave(editor);
    if (!guard)
        return false;

    const QString oldPath = editor->filePath();
    if (!editor->saveAs(path)) {
        QMessageBox::warning(this, "Ошибка", "Не удалось сохранить " + path);
        return false;
    }
    m_openFiles.remove(oldPath);
    m_openFiles.insert(path, editor);
    setupHighlighter(editor);
    updateTabTitle(editor);
    if (oldPath != path)
        emit bufferPathChanged(editor, oldPath, path);
    if (guard)
        emit bufferSaved(editor);
    return true;
}

void EditorTabs::closeTab(int index) {
    QWidget *w = widget(index);
    auto *editor = qobject_cast<EditorWidget *>(w);
    if (editor && !confirmClose(editor))
        return;

    if (editor) {
        detachEditor(editor);
        return;
    }
    removeTab(indexOf(w));
    w->deleteLater();
}

void EditorTabs::detachEditor(EditorWidget *editor) {
    const int id = editor->id();
    const QString path = editor->filePath();
    m_openFiles.remove(path);
    if (m_active == editor)
        m_active = nullptr;
    removeTab(indexOf(editor));
    editor->deleteLater();
    emit bufferClosed(id, path);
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
    QList<QWidget *> widgets;
    for (int i = 0; i < count(); ++i)
        widgets << widget(i);

    m_quiet = true;
    m_active = nullptr;
    for (QWidget *w : widgets) {
        if (auto *editor = qobject_cast<EditorWidget *>(w)) {
            detachEditor(editor);
            continue;
        }
        removeTab(indexOf(w));
        w->deleteLater();
    }
    m_quiet = false;
    notifyActivated();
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
        const QString oldFile = editor->filePath();
        const QString filePath = normalized(newPath) + oldFile.mid(normalized(oldPath).size());
        m_openFiles.remove(oldFile);
        editor->setFilePath(filePath);
        m_openFiles.insert(filePath, editor);
        setupHighlighter(editor);
        updateTabTitle(editor);
        emit bufferPathChanged(editor, oldFile, filePath);
    }
}

void EditorTabs::onPathRemoved(const QString &path) {
    for (EditorWidget *editor : editorsUnder(path)) {
        if (editor->document()->isModified()) {
            const QString oldFile = editor->filePath();
            m_openFiles.remove(oldFile);
            editor->setUntitledName(editor->displayName());
            editor->setFilePath({});
            updateTabTitle(editor);
            emit bufferPathChanged(editor, oldFile, {});
        } else {
            detachEditor(editor);
        }
    }
}
