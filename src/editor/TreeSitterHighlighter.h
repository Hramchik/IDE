//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QHash>
#include <QList>
#include <QSyntaxHighlighter>
#include <QTextCharFormat>
#include <cstdint>

struct TSParser;
struct TSTree;
struct TSQuery;
struct Language;
class Theme;

class TreeSitterHighlighter : public QSyntaxHighlighter {
    Q_OBJECT
public:
    TreeSitterHighlighter(QTextDocument *document, const Language &language, const Theme &theme);
    ~TreeSitterHighlighter() override;
    void setTheme(const Theme &theme);

protected:
    void highlightBlock(const QString &text) override;

private:
    struct Span {
        int start;
        int length;
        QTextCharFormat format;
    };

    void reparse();

    QTextDocument *m_document;
    TSParser *m_parser = nullptr;
    TSTree *m_tree = nullptr;
    const TSQuery *m_query = nullptr;
    QHash<uint32_t, QTextCharFormat> m_captureFormats;
    QHash<int, QList<Span>> m_blockSpans;
    int m_revision = -1;
};