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

struct PluginCommand {
    QString id;
    QString title;
    int runRef = 0;
    int enabledRef = 0;
    bool menu = true;
    int handle = 0;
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

    QList<PluginCommand> commands;
    int nextHandle = 1;
};

struct PluginCommandEntry {
    QString id;
    QString title;
    bool enabled = true;
};

struct PluginMenuEntry {
    QString id;
    QString name;
    QList<PluginCommandEntry> commands;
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
    void reloadAll();

    QList<PluginMenuEntry> menuEntries();
    void executeFromMenu(const QString &id);

signals:
    void message(const QString &text, int timeout = 5000);

private:
    struct RestartState {
        int attempts = 0;
        qint64 lastFailure = 0;
    };

    enum class ExecResult { Ok, Missing, Disabled, Failed };

    bool load(const QString &dir);
    void unload(Plugin &p);
    bool unloadInstance(const Plugin *target);
    bool call(Plugin &p, int nargs, int nresults, QString &error);
    void reportError(const QString &id, const QString &name, const QString &text);
    void pluginError(Plugin &p, const QString &text);
    void scheduleRestart(const QString &id, const QString &name, const QString &dir);

    bool findCommand(const QString &id, Plugin *&plugin, qsizetype &index);
    bool commandEnabled(Plugin &p, int enabledRef, const QString &id);
    bool runCommand(Plugin &p, int runRef, lua_State *from, int first, int nargs, QString &error);
    ExecResult executeCommand(const QString &id, lua_State *from, int first, int nargs);

    static bool readManifest(const QString &dir, PluginManifest &m, QString &error);
    static void openSandbox(lua_State *L);
    static void registerApi(lua_State *L);
    static int luaRequire(lua_State *L);
    static int luaUiMessage(lua_State *L);
    static int luaLog(lua_State *L);
    static int luaPrint(lua_State *L);
    static int luaCommandsRegister(lua_State *L);
    static int luaCommandsExecute(lua_State *L);
    static int luaRegistrationDispose(lua_State *L);

    std::vector<std::unique_ptr<Plugin>> m_plugins;
    QHash<QString, RestartState> m_restart;
    Plugin *m_loading = nullptr;
    int m_executeDepth = 0;
    int m_generation = 0;
    bool m_shuttingDown = false;
};
