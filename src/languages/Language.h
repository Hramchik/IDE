//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QString>
#include <QStringList>

struct TSLanguage;
struct TSQuery;

struct Language {
    QString id;
    QString name;
    QStringList extensions;
    QString grammarName;
    QString inherits;
    QString dir;
    const TSLanguage *grammar = nullptr;
    TSQuery *highlights = nullptr;
    bool loaded = false;
};