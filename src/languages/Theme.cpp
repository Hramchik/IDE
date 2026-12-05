//
// Created by sanek on 05/12/2026.
//

#include "Theme.h"

#include <QColor>
#include <QDebug>
#include <QFile>
#include <QFileInfo>
#include <QJsonDocument>
#include <QJsonObject>
#include <QCoreApplication>
#include <QStandardPaths>
#include <QDir>

namespace {

    QColor parseColor(const QJsonValue &value, const QString &key) {
        QColor color(value.toString());
        if (!color.isValid())
            qWarning() << "theme: invalid color" << value.toString() << "for" << key;
        return color;
    }

    QTextCharFormat parseStyle(const QString &key, const QJsonValue &value) {
        const QJsonObject style = value.isString() ? QJsonObject{{"color", value}} : value.toObject();
        QTextCharFormat format;
        if (style.contains("color"))
            format.setForeground(parseColor(style["color"], key));
        if (style.contains("background"))
            format.setBackground(parseColor(style["background"], key));
        if (style["bold"].toBool())
            format.setFontWeight(QFont::Bold);
        if (style["italic"].toBool())
            format.setFontItalic(true);
        if (style["underline"].toBool())
            format.setFontUnderline(true);
        return format;
    }

}

Theme Theme::load(const QString &path) {
    Theme theme;
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        qWarning() << "theme not found:" << path;
        return theme;
    }

    QJsonParseError error;
    const QJsonObject json = QJsonDocument::fromJson(file.readAll(), &error).object();
    if (error.error != QJsonParseError::NoError) {
        qWarning() << path << ":" << error.errorString();
        return theme;
    }

    theme.m_name = json["name"].toString(QFileInfo(path).baseName());
    const QJsonObject syntax = json["syntax"].toObject();
    for (auto it = syntax.begin(); it != syntax.end(); ++it)
        theme.m_styles.insert(it.key(), parseStyle(it.key(), it.value()));
    return theme;
}

std::optional<QTextCharFormat> Theme::format(QString capture) const {
    while (true) {
        auto it = m_styles.find(capture);
        if (it != m_styles.end())
            return *it;
        int dot = capture.lastIndexOf('.');
        if (dot < 0)
            return std::nullopt;
        capture.truncate(dot);
    }
}

QString Theme::userThemesDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/themes";
}

QString Theme::findFile(const QString &name) {
    for (const QString &dir : {userThemesDir(), QCoreApplication::applicationDirPath() + "/themes"}) {
        const QString path = dir + "/" + name + ".json";
        if (QFile::exists(path))
            return path;
    }
    return {};
}

QStringList Theme::available() {
    QStringList names;
    for (const QString &dir : {userThemesDir(), QCoreApplication::applicationDirPath() + "/themes"}) {
        for (const QFileInfo &info : QDir(dir).entryInfoList({"*.json"}, QDir::Files)) {
            if (!names.contains(info.completeBaseName()))
                names << info.completeBaseName();
        }
    }
    return names;
}