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
#include <QTextDocument>

FindBar::FindBar(EditorTabs *tabs, QWidget *parent)
    : QWidget(parent), m_tabs(tabs), m_input(new QLineEdit) {
    m_input->setPlaceholderText("Find");
    auto *prev = new QPushButton("↑");
    auto *next = new QPushButton("↓");
    auto *close = new QPushButton("✕");

    auto *layout = new QHBoxLayout(this);
    layout->setContentsMargins(6, 4, 6, 4);
    layout->addWidget(m_input);
    layout->addWidget(prev);
    layout->addWidget(next);
    layout->addWidget(close);

    connect(m_input, &QLineEdit::returnPressed, this, [this] { find(false); });
    connect(next, &QPushButton::clicked, this, [this] { find(false); });
    connect(prev, &QPushButton::clicked, this, [this] { find(true); });
    connect(close, &QPushButton::clicked, this, &QWidget::hide);

    hide();
}

void FindBar::activate() {
    if (EditorWidget *editor = m_tabs->currentEditor()) {
        QString selected = editor->textCursor().selectedText();
        if (!selected.isEmpty())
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