//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QWidget>

class QLineEdit;
class EditorTabs;

class FindBar : public QWidget {
    Q_OBJECT
public:
    explicit FindBar(EditorTabs *tabs, QWidget *parent = nullptr);
    void activate();

protected:
    void keyPressEvent(QKeyEvent *event) override;

private:
    void find(bool backward);
    void replaceOne();
    void replaceAll();

    EditorTabs *m_tabs;
    QLineEdit *m_input;
    QLineEdit *m_replaceInput;
};
