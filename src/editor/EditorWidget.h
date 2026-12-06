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

    bool saveAs(const QString &path);
    QString displayName() const;
    void setUntitledName(const QString &name) { m_untitledName = name; }
    void setFilePath(const QString &path) { m_filePath = path; }

    QString filePath() const { return m_filePath; }

    bool isCrlf() const { return m_crlf; }
    bool hasBom() const { return m_bom; }
    int id() const { return m_id; }
    QString plainText() const;

protected:
    void resizeEvent(QResizeEvent *event) override;

private:
    void updateLineNumberAreaWidth();
    void updateLineNumberArea(const QRect &rect, int dy);
    void highlightCurrentLine();

    QWidget *m_lineNumberArea;

    QString m_filePath;
    QString m_untitledName;
    bool m_crlf = false;
    bool m_bom = false;
    int m_id;
};
