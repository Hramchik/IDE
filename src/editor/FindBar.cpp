//
// Created by sanek on 05/12/2026.
//

#include "FindBar.h"

#include "EditorTabs.h"
#include "EditorWidget.h"

#include <QHBoxLayout>
#include <QKeyEvent>
#include <QLineEdit>
#include <QPushButton>
#include <QScrollBar>
#include <QTextDocument>

FindBar::FindBar(EditorTabs *tabs, QWidget *parent)
    : QWidget(parent), m_tabs(tabs), m_input(new QLineEdit), m_replaceInput(new QLineEdit) {
    m_input->setPlaceholderText("Find");
    m_replaceInput->setPlaceholderText("Replace");
    auto *replace = new QPushButton("Replace");
    auto *replaceAllButton = new QPushButton("All");
    auto *prev = new QPushButton("↑");
    auto *next = new QPushButton("↓");
    auto *close = new QPushButton("✕");

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addWidget(m_input);
    layout->addWidget(prev);
    layout->addWidget(next);
    layout->addWidget(m_replaceInput);
    layout->addWidget(replace);
    layout->addWidget(replaceAllButton);
    layout->addWidget(close);

    connect(m_input, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(next, &QPushButton::clicked, this, [this] { find(false); });
    connect(prev, &QPushButton::clicked, this, [this] { find(true); });
    connect(close, &QPushButton::clicked, this, &QWidget::hide);
    connect(replace, &QPushButton::clicked, this, &FindBar::replaceOne);
    connect(replaceAllButton, &QPushButton::clicked, this, &FindBar::replaceAll);

    hide();
}

void FindBar::activate() {
    if (EditorWidget *editor = m_tabs->currentEditor()) {
        QString selected = editor->textCursor().selectedText();
        if (!selected.isEmpty() && !selected.contains(QChar::ParagraphSeparator))
            m_input->setText(selected);
    }
    show();
    m_input->setFocus();
    m_input->selectAll();
}

void FindBar::find(bool backward) {
    EditorWidget *editor = m_tabs->currentEditor();
    QString text = m_input->text();
    if (!editor || text.isEmpty())
        return;

    QTextDocument::FindFlags flags;
    if (backward)
        flags |= QTextDocument::FindBackward;

    if (!editor->find(text, flags)) {
        QTextCursor c = editor->textCursor();
        c.movePosition(backward ? QTextCursor::End : QTextCursor::Start);
        editor->setTextCursor(c);
        editor->find(text, flags);
    }
}

void FindBar::keyPressEvent(QKeyEvent *event) {
    if (event->key() == Qt::Key_Escape) {
        hide();
        if (EditorWidget *editor = m_tabs->currentEditor())
            editor->setFocus();
        return;
    }
    QWidget::keyPressEvent(event);
}

void FindBar::replaceOne() {
    EditorWidget *editor = m_tabs->currentEditor();
    QString text = m_input->text();
    if (!editor || text.isEmpty())
        return;

    QTextCursor c = editor->textCursor();
    if (c.selectedText().compare(text, Qt::CaseInsensitive) == 0)
        c.insertText(m_replaceInput->text());
    find(false);
}

void FindBar::replaceAll() {
    EditorWidget *editor = m_tabs->currentEditor();
    const QString text = m_input->text();
    if (!editor || text.isEmpty())
        return;

    QTextDocument *doc = editor->document();
    const QString replacement = m_replaceInput->text();
    const QString source = doc->toPlainText();

    QString result;
    int last = 0;
    QTextCursor found = doc->find(text, 0);
    if (found.isNull())
        return;
    while (!found.isNull()) {
        result += source.mid(last, found.selectionStart() - last);
        result += replacement;
        last = found.selectionEnd();
        found = doc->find(text, found);
    }
    result += source.mid(last);

    const int cursorPos = editor->textCursor().position();
    const int vScroll = editor->verticalScrollBar()->value();
    const int hScroll = editor->horizontalScrollBar()->value();

    QTextCursor edit(doc);
    edit.beginEditBlock();
    edit.select(QTextCursor::Document);
    edit.insertText(result);
    edit.endEditBlock();

    QTextCursor c = editor->textCursor();
    c.setPosition(qMin(cursorPos, int(result.size())));
    editor->setTextCursor(c);

    editor->verticalScrollBar()->setValue(vScroll);
    editor->horizontalScrollBar()->setValue(hScroll);
}