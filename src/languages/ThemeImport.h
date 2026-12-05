//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QByteArray>
#include <QJsonObject>
#include <QString>
#include <optional>

namespace ThemeImport {

    std::optional<QJsonObject> convert(const QByteArray &data, QString &error);

}