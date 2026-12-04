//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QPlainTextEdit>

class EditorWidget : public QPlainTextEdit {
    Q_OBJECT
public:
    explicit EditorWidget(QWidget *parent = nullptr);
    int lineNumberAreaWidth() const;
    void paintLineNumbers(QPaintEvent *event);

    bool load(const QString &path);
    bool save();
    QString filePath() const { return m_filePath; }

    bool isCrlf() const { return m_crlf; }

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);
    void highlightCurrentLine();

    QWidget *m_lineNumberArea;

    QString m_filePath;
    bool m_crlf = false;
};