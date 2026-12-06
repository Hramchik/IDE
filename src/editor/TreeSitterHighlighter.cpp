//
// Created by sanek on 05/12/2026.
//

#include "TreeSitterHighlighter.h"
#include "../languages/Theme.h"
#include "../languages/Language.h"

#include <QRegularExpression>
#include <QTextBlock>
#include <QTextDocument>
#include <tree_sitter/api.h>

#include <algorithm>
#include <cstdlib>

namespace {

struct BlockData : QTextBlockUserData {
    struct Span {
        int start;
        int length;
        uint32_t capture;
    };
    QList<Span> spans;
};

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

TSPoint advance(TSPoint point, const QString &text, int from, int count) {
    for (int i = from; i < from + count; ++i) {
        if (text[i] == QLatin1Char('\n')) {
            ++point.row;
            point.column = 0;
        } else {
            point.column += 2;
        }
    }
    return point;
}

}

TreeSitterHighlighter::TreeSitterHighlighter(QTextDocument *document, const Language &language, const Theme &theme)
    : QSyntaxHighlighter(static_cast<QObject *>(document)), m_document(document), m_query(language.highlights) {
    m_parser = ts_parser_new();
    ts_parser_set_language(m_parser, language.grammar);
    setTheme(theme);

    m_text = document->toPlainText();
    m_revision = document->revision();
    m_tree = parse(nullptr);
    requery(0, int(m_text.size()));

    connect(document, &QTextDocument::contentsChange, this, &TreeSitterHighlighter::onContentsChange);
    setDocument(document);
}

TreeSitterHighlighter::~TreeSitterHighlighter() {
    disconnect(m_document, nullptr, this, nullptr);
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
    rehighlight();
}

TSTree *TreeSitterHighlighter::parse(TSTree *oldTree) const {
    return ts_parser_parse_string_encoding(m_parser, oldTree, reinterpret_cast<const char *>(m_text.utf16()),
                                           uint32_t(m_text.size() * 2), TSInputEncodingUTF16LE);
}

void TreeSitterHighlighter::onContentsChange(int position, int removed, int added) {
    if (!m_query || m_document->revision() == m_revision)
        return;
    m_revision = m_document->revision();

    const QString text = m_document->toPlainText();
    removed = qBound(0, removed, int(m_text.size()) - position);
    added = qBound(0, added, int(text.size()) - position);
    int from = position;
    int to = position + added;

    if (!m_tree || position > m_text.size()) {
        m_text = text;
        if (m_tree)
            ts_tree_delete(m_tree);
        m_tree = parse(nullptr);
        from = 0;
        to = int(m_text.size());
    } else {
        const QTextBlock block = m_document->findBlock(position);
        const TSPoint start = {uint32_t(block.blockNumber()), uint32_t(position - block.position()) * 2};
        TSInputEdit edit;
        edit.start_byte = uint32_t(position) * 2;
        edit.old_end_byte = uint32_t(position + removed) * 2;
        edit.new_end_byte = uint32_t(position + added) * 2;
        edit.start_point = start;
        edit.old_end_point = advance(start, m_text, position, removed);
        edit.new_end_point = advance(start, text, position, added);
        ts_tree_edit(m_tree, &edit);

        m_text = text;
        TSTree *tree = parse(m_tree);
        if (!tree)
            return;
        uint32_t count = 0;
        TSRange *ranges = ts_tree_get_changed_ranges(m_tree, tree, &count);
        for (uint32_t i = 0; i < count; ++i) {
            from = qMin(from, int(ranges[i].start_byte / 2));
            to = qMax(to, int(ranges[i].end_byte / 2));
        }
        free(ranges);
        ts_tree_delete(m_tree);
        m_tree = tree;
    }

    requery(from, to);
    for (QTextBlock b = m_document->findBlock(from); b.isValid() && b.position() <= to; b = b.next())
        rehighlightBlock(b);
}

void TreeSitterHighlighter::requery(int from, int to) {
    if (!m_query || !m_tree)
        return;

    QTextBlock first = m_document->findBlock(from);
    QTextBlock last = m_document->findBlock(to);
    if (!first.isValid())
        first = m_document->firstBlock();
    if (!last.isValid())
        last = m_document->lastBlock();
    const int start = first.position();
    const int end = last.position() + last.length();

    for (QTextBlock b = first; b.isValid() && b.position() < end; b = b.next())
        b.setUserData(new BlockData);

    struct Capture {
        uint32_t pattern;
        uint32_t capture;
        int start;
        int end;
    };
    QList<Capture> captures;

    TSQueryCursor *cursor = ts_query_cursor_new();
    ts_query_cursor_set_byte_range(cursor, uint32_t(start) * 2, uint32_t(qMin(end, int(m_text.size()))) * 2);
    ts_query_cursor_exec(cursor, m_query, ts_tree_root_node(m_tree));
    TSQueryMatch match;
    uint32_t captureIndex = 0;
    while (ts_query_cursor_next_capture(cursor, &match, &captureIndex)) {
        const TSQueryCapture &capture = match.captures[captureIndex];
        if (!predicatesMatch(m_query, match, m_text))
            continue;
        captures.append({match.pattern_index, capture.index,
                         int(ts_node_start_byte(capture.node) / 2),
                         int(ts_node_end_byte(capture.node) / 2)});
    }
    ts_query_cursor_delete(cursor);

    std::stable_sort(captures.begin(), captures.end(),
                     [](const Capture &a, const Capture &b) { return a.pattern < b.pattern; });

    for (const Capture &c : captures) {
        QTextBlock block = m_document->findBlock(qMax(c.start, start));
        while (block.isValid() && block.position() < c.end && block.position() < end) {
            const int spanStart = qMax(c.start, block.position());
            const int spanEnd = qMin(c.end, block.position() + block.length());
            static_cast<BlockData *>(block.userData())->spans.append(
                {spanStart - block.position(), spanEnd - spanStart, c.capture});
            block = block.next();
        }
    }
}

void TreeSitterHighlighter::highlightBlock(const QString &) {
    size_t hash = 0;
    if (auto *data = static_cast<BlockData *>(currentBlockUserData())) {
        for (const BlockData::Span &s : data->spans) {
            auto it = m_captureFormats.find(s.capture);
            if (it == m_captureFormats.end())
                continue;
            setFormat(s.start, s.length, *it);
            hash = qHashMulti(hash, s.start, s.length, s.capture);
        }
    }
    setCurrentBlockState(int(hash & 0x7fffffff));
}