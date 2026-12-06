//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QDeadlineTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QString>
#include <cstddef>
#include <memory>
#include <vector>

struct lua_State;
class LuaEngine;

struct PluginManifest {
    QString id;
    QString name;
    QString version;
    QString api;
    QString author;
    QString minIde;
    QString description;
    QString main = "init.lua";
};

struct Plugin {
    PluginManifest manifest;
    QString path;
    QString dataPath;
    lua_State *L = nullptr;
    int moduleRef = 0;
    LuaEngine *engine = nullptr;

    std::size_t memLimit = 256u * 1024 * 1024;
    int callTimeoutMs = 2000;

    std::size_t memUsed = 0;
    bool inCall = false;
    QDeadlineTimer deadline;

    QList<qint64> errorTimes;
    bool failed = false;
};

class LuaEngine : public QObject {
    Q_OBJECT
public:
    explicit LuaEngine(QObject *parent = nullptr);
    ~LuaEngine() override;

    static QString pluginsDir();
    static QString pluginDataDir();
    static QString logsDir();
    static void log(const QString &source, const char *level, const QString &text);

    void loadAll();
    void unloadAll();

signals:
    void message(const QString &text);

private:
    struct RestartState {
        int attempts = 0;
        qint64 lastFailure = 0;
    };

    bool load(const QString &dir);
    void unload(Plugin &p);
    void unloadById(const QString &id);
    bool call(Plugin &p, int nargs, int nresults, QString &error);
    void reportError(const QString &id, const QString &name, const QString &text);
    void pluginError(Plugin &p, const QString &text);
    void scheduleRestart(const QString &id, const QString &name, const QString &dir);

    static bool readManifest(const QString &dir, PluginManifest &m, QString &error);
    static void openSandbox(lua_State *L);
    static void registerApi(lua_State *L);
    static int luaRequire(lua_State *L);
    static int luaUiMessage(lua_State *L);
    static int luaLog(lua_State *L);
    static int luaPrint(lua_State *L);

    std::vector<std::unique_ptr<Plugin>> m_plugins;
    QHash<QString, RestartState> m_restart;
    bool m_shuttingDown = false;
};