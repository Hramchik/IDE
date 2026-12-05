//
// Created by sanek on 05/12/2026.
//

#pragma once
#include "Language.h"

#include <QHash>
#include <QString>
#include <map>

class LanguageRegistry {
public:
    static LanguageRegistry &instance();
    ~LanguageRegistry();

    void loadFrom(const QString &dir);
    const Language *forFile(const QString &path);

private:
    LanguageRegistry() = default;

    bool ensureLoaded(Language &language);
    QByteArray highlightsSource(const Language &language) const;

    std::map<QString, Language> m_languages;
    QHash<QString, QString> m_byExtension;
};