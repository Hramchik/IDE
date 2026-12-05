//
// Created by sanek on 05/12/2026.
//

#include "TreeSitterHighlighter.h"
#include "../languages/Theme.h"
#include "../languages/Language.h"

#include <QDebug>
#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <tree_sitter/api.h>

#include <algorithm>

namespace {

QString nodeText(const QString &text, TSNode node) {
    int start = int(ts_node_start_byte(node) / 2);
    int end = int(ts_node_end_byte(node) / 2);
    return text.mid(start, end - start);
}

bool predicatesMatch(const TSQuery *query, const TSQueryMatch &match, const QString &text) {
    static QHash<QString, QRegularExpression> cache;
    uint32_t count = 0;
    const TSQueryPredicateStep *steps = ts_query_predicates_for_pattern(query, match.pattern_index, &count);
    uint32_t i = 0;
    while (i < count) {
        uint32_t len = 0;
        QString name = QString::fromUtf8(ts_query_string_value_for_id(query, steps[i].value_id, &len), len);
        if (name == "match?" && i + 2 < count && steps[i + 1].type == TSQueryPredicateStepTypeCapture) {
            QString pattern = QString::fromUtf8(ts_query_string_value_for_id(query, steps[i + 2].value_id, &len), len);
            auto re = cache.find(pattern);
            if (re == cache.end())
                re = cache.insert(pattern, QRegularExpression(pattern));
            for (uint16_t c = 0; c < match.capture_count; ++c) {
                if (match.captures[c].index == steps[i + 1].value_id
                    && !re->match(nodeText(text, match.captures[c].node)).hasMatch())
                    return false;
            }
        }
        while (i < count && steps[i].type != TSQueryPredicateStepTypeDone)
            ++i;
        ++i;
    }
    return true;
}

}

TreeSitterHighlighter::TreeSitterHighlighter(QTextDocument *document, const Language &language, const Theme &theme)
    : QSyntaxHighlighter(static_cast<QObject *>(document)), m_document(document), m_query(language.highlights) {
    m_parser = ts_parser_new();
    ts_parser_set_language(m_parser, language.grammar);
    setTheme(theme);

    connect(document, &QTextDocument::contentsChange, this, &TreeSitterHighlighter::reparse);
    setDocument(document);
}


TreeSitterHighlighter::~TreeSitterHighlighter() {
    if (m_tree)
        ts_tree_delete(m_tree);
    ts_parser_delete(m_parser);
}

void TreeSitterHighlighter::setTheme(const Theme &theme) {
    m_captureFormats.clear();
    for (uint32_t i = 0; i < ts_query_capture_count(m_query); ++i) {
        uint32_t len = 0;
        const char *name = ts_query_capture_name_for_id(m_query, i, &len);
        if (auto format = theme.format(QString::fromUtf8(name, len)))
            m_captureFormats.insert(i, *format);
    }
    m_revision = -1;
    reparse();
    rehighlight();
}

void TreeSitterHighlighter::reparse() {
    if (!m_query || m_document->revision() == m_revision)
        return;
    m_revision = m_document->revision();

    const QString text = m_document->toPlainText();
    if (m_tree)
        ts_tree_delete(m_tree);
    m_tree = ts_parser_parse_string_encoding(m_parser, nullptr,
        reinterpret_cast<const char *>(text.utf16()), uint32_t(text.size() * 2), TSInputEncodingUTF16LE);

    struct Capture {
        uint32_t pattern;
        int start;
        int end;
        QTextCharFormat format;
    };
    QList<Capture> captures;

    TSQueryCursor *cursor = ts_query_cursor_new();
    ts_query_cursor_exec(cursor, m_query, ts_tree_root_node(m_tree));
    TSQueryMatch match;
    uint32_t captureIndex = 0;
    while (ts_query_cursor_next_capture(cursor, &match, &captureIndex)) {
        const TSQueryCapture &capture = match.captures[captureIndex];
        auto it = m_captureFormats.find(capture.index);
        if (it == m_captureFormats.end() || !predicatesMatch(m_query, match, text))
            continue;
        captures.append({match.pattern_index,
                         int(ts_node_start_byte(capture.node) / 2),
                         int(ts_node_end_byte(capture.node) / 2),
                         *it});
    }
    ts_query_cursor_delete(cursor);

    std::stable_sort(captures.begin(), captures.end(),
                     [](const Capture &a, const Capture &b) { return a.pattern < b.pattern; });

    m_blockSpans.clear();
    for (const Capture &c : captures) {
        QTextBlock block = m_document->findBlock(c.start);
        while (block.isValid() && block.position() < c.end) {
            int from = qMax(c.start, block.position());
            int to = qMin(c.end, block.position() + block.length());
            m_blockSpans[block.blockNumber()].append({from - block.position(), to - from, c.format});
            block = block.next();
        }
    }
}

void TreeSitterHighlighter::highlightBlock(const QString &) {
    const QList<Span> spans = m_blockSpans.value(currentBlock().blockNumber());
    size_t hash = 0;
    for (const Span &s : spans) {
        setFormat(s.start, s.length, s.format);
        hash = qHashMulti(hash, s.start, s.length, s.format.foreground().color().rgb());
    }
    setCurrentBlockState(int(hash & 0x7fffffff));
    if (currentBlock().text().contains("QCoreApplication"))
        for (const Span &s : spans)
            qDebug() << "block" << currentBlock().blockNumber() << s.start << s.length << s.format.foreground().color().name() << currentBlock().text().mid(s.start, s.length);
}