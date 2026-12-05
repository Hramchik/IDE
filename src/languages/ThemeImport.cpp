//
// Created by sanek on 05/12/2026.
//

#include "ThemeImport.h"

#include <QJsonArray>
#include <QJsonDocument>
#include <QList>
#include <QStringList>
#include <cctype>
#include <utility>

namespace {

QByteArray stripComments(const QByteArray &in) {
    QByteArray out;
    out.reserve(in.size());
    bool inString = false;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        const char next = i + 1 < in.size() ? in[i + 1] : '\0';
        if (inString) {
            out += c;
            if (c == '\\' && i + 1 < in.size())
                out += in[++i];
            else if (c == '"')
                inString = false;
        } else if (c == '"') {
            inString = true;
            out += c;
        } else if (c == '/' && next == '/') {
            while (i < in.size() && in[i] != '\n')
                ++i;
            out += '\n';
        } else if (c == '/' && next == '*') {
            i += 2;
            while (i + 1 < in.size() && !(in[i] == '*' && in[i + 1] == '/'))
                ++i;
            ++i;
        } else {
            out += c;
        }
    }
    return out;
}

QByteArray removeTrailingCommas(const QByteArray &in) {
    QByteArray out;
    out.reserve(in.size());
    bool inString = false;
    for (qsizetype i = 0; i < in.size(); ++i) {
        const char c = in[i];
        if (inString) {
            out += c;
            if (c == '\\' && i + 1 < in.size())
                out += in[++i];
            else if (c == '"')
                inString = false;
            continue;
        }
        if (c == '"')
            inString = true;
        if (c == ',') {
            qsizetype j = i + 1;
            while (j < in.size() && std::isspace(static_cast<unsigned char>(in[j])))
                ++j;
            if (j < in.size() && (in[j] == '}' || in[j] == ']'))
                continue;
        }
        out += c;
    }
    return out;
}

QString normalizeColor(QString color) {
    if (color.size() == 9 && color.startsWith('#'))
        color = '#' + color.mid(7, 2) + color.mid(1, 6);
    return color;
}

struct Rule {
    QString scope;
    QJsonObject settings;
};

QList<Rule> collectRules(const QJsonArray &tokenColors) {
    QList<Rule> rules;
    for (const QJsonValue &value : tokenColors) {
        const QJsonObject entry = value.toObject();
        QStringList scopes;
        const QJsonValue scope = entry["scope"];
        if (scope.isArray()) {
            for (const QJsonValue &s : scope.toArray())
                scopes += s.toString().split(',');
        } else {
            scopes = scope.toString().split(',');
        }
        for (QString s : scopes) {
            s = s.trimmed();
            if (!s.isEmpty() && !s.contains(' '))
                rules.append({s, entry["settings"].toObject()});
        }
    }
    return rules;
}

std::optional<QString> resolve(const QList<Rule> &rules, const QString &scope, const QString &key) {
    std::optional<QString> value;
    qsizetype bestLength = -1;
    for (const Rule &rule : rules) {
        if (!rule.settings.contains(key))
            continue;
        if (scope != rule.scope && !scope.startsWith(rule.scope + '.'))
            continue;
        if (rule.scope.size() >= bestLength) {
            bestLength = rule.scope.size();
            value = rule.settings[key].toString();
        }
    }
    return value;
}

const QList<std::pair<QString, QStringList>> captureScopes = {
    {"keyword", {"keyword.control", "keyword", "storage.modifier"}},
    {"operator", {"keyword.operator"}},
    {"type", {"entity.name.type", "support.type", "storage.type"}},
    {"type.builtin", {"storage.type.built-in", "storage.type", "support.type"}},
    {"namespace", {"entity.name.namespace", "entity.name.type"}},
    {"function", {"entity.name.function", "support.function"}},
    {"function.special", {"entity.name.function.preprocessor", "meta.preprocessor", "keyword.control.directive"}},
    {"variable.parameter", {"variable.parameter"}},
    {"variable.builtin", {"variable.language"}},
    {"property", {"variable.other.property", "variable.other.member", "variable.other.object.property"}},
    {"constant", {"variable.other.constant", "constant.other", "constant"}},
    {"constant.builtin", {"constant.language"}},
    {"number", {"constant.numeric"}},
    {"string", {"string.quoted.double", "string"}},
    {"string.escape", {"constant.character.escape"}},
    {"comment", {"comment.line", "comment"}},
    {"label", {"entity.name.label"}},
};

}

std::optional<QJsonObject> ThemeImport::convert(const QByteArray &data, QString &error) {
    QJsonParseError parseError;
    const QJsonObject json = QJsonDocument::fromJson(removeTrailingCommas(stripComments(data)), &parseError).object();
    if (parseError.error != QJsonParseError::NoError) {
        error = parseError.errorString();
        return std::nullopt;
    }
    if (!json["tokenColors"].isArray()) {
        error = json.contains("tokenColors")
            ? "tokenColors in a separate file is not supported"
            : "not a VS Code color theme";
        return std::nullopt;
    }

    const QList<Rule> rules = collectRules(json["tokenColors"].toArray());
    QJsonObject syntax;
    for (const auto &[capture, scopes] : captureScopes) {
        for (const QString &scope : scopes) {
            const std::optional<QString> color = resolve(rules, scope, "foreground");
            if (!color)
                continue;
            QJsonObject style{{"color", normalizeColor(*color)}};
            const QString fontStyle = resolve(rules, scope, "fontStyle").value_or(QString());
            if (fontStyle.contains("bold"))
                style["bold"] = true;
            if (fontStyle.contains("italic"))
                style["italic"] = true;
            if (fontStyle.contains("underline"))
                style["underline"] = true;
            syntax[capture] = style;
            break;
        }
    }

    QJsonObject result;
    result["name"] = json["name"].toString();
    result["syntax"] = syntax;
    return result;
}