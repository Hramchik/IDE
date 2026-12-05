//
// Created by sanek on 05/12/2026.
//

#include "LanguageRegistry.h"

#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QJsonArray>
#include <QJsonDocument>
#include <QJsonObject>
#include <tree_sitter/api.h>

extern "C" const TSLanguage *tree_sitter_c();
extern "C" const TSLanguage *tree_sitter_cpp();

namespace {

const QHash<QString, const TSLanguage *(*)()> builtinGrammars = {
    {"c", tree_sitter_c},
    {"cpp", tree_sitter_cpp},
};

}

LanguageRegistry &LanguageRegistry::instance() {
    static LanguageRegistry registry;
    return registry;
}

LanguageRegistry::~LanguageRegistry() {
    for (auto &[id, language] : m_languages) {
        if (language.highlights)
            ts_query_delete(language.highlights);
    }
}

void LanguageRegistry::loadFrom(const QString &dir) {
    const QDir root(dir);
    for (const QString &name : root.entryList(QDir::Dirs | QDir::NoDotAndDotDot)) {
        QFile file(root.filePath(name + "/language.json"));
        if (!file.open(QIODevice::ReadOnly))
            continue;

        QJsonParseError error;
        const QJsonObject json = QJsonDocument::fromJson(file.readAll(), &error).object();
        if (error.error != QJsonParseError::NoError) {
            qWarning() << file.fileName() << ":" << error.errorString();
            continue;
        }

        Language language;
        language.id = json["id"].toString(name);
        language.name = json["name"].toString(language.id);
        language.grammarName = json["grammar"].toString(language.id);
        language.inherits = json["inherits"].toString();
        language.dir = root.filePath(name);
        for (const QJsonValue &ext : json["extensions"].toArray())
            language.extensions << ext.toString().toLower();

        for (const QString &ext : language.extensions)
            m_byExtension.insert(ext, language.id);
        const QString id = language.id;
        m_languages[id] = std::move(language);
    }
}

const Language *LanguageRegistry::forFile(const QString &path) {
    auto it = m_languages.find(m_byExtension.value(QFileInfo(path).suffix().toLower()));
    if (it == m_languages.end() || !ensureLoaded(it->second))
        return nullptr;
    return &it->second;
}

bool LanguageRegistry::ensureLoaded(Language &language) {
    if (language.loaded)
        return language.highlights != nullptr;
    language.loaded = true;

    auto grammar = builtinGrammars.value(language.grammarName);
    if (!grammar) {
        qWarning() << "language" << language.id << ": unknown grammar" << language.grammarName;
        return false;
    }
    language.grammar = grammar();

    const QByteArray source = highlightsSource(language);
    uint32_t errorOffset = 0;
    TSQueryError errorType = TSQueryErrorNone;
    language.highlights = ts_query_new(language.grammar, source.constData(), uint32_t(source.size()),
                                       &errorOffset, &errorType);
    if (!language.highlights)
        qWarning() << "language" << language.id << ": query error" << int(errorType) << "at offset" << errorOffset;
    return language.highlights != nullptr;
}

QByteArray LanguageRegistry::highlightsSource(const Language &language) const {
    QByteArray source;
    auto parent = m_languages.find(language.inherits);
    if (!language.inherits.isEmpty() && parent != m_languages.end())
        source = highlightsSource(parent->second);

    QFile file(language.dir + "/queries/highlights.scm");
    if (file.open(QIODevice::ReadOnly))
        source += file.readAll() + '\n';
    return source;
}