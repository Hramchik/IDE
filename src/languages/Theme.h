//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QHash>
#include <QString>
#include <QTextCharFormat>
#include <optional>
#include <QStringList>

class Theme {
public:
    static Theme load(const QString &path);

    QString name() const { return m_name; }
    std::optional<QTextCharFormat> format(QString capture) const;

    static QString userThemesDir();
    static QString findFile(const QString &name);

    static QStringList available();

private:
    QString m_name;
    QHash<QString, QTextCharFormat> m_styles;
};