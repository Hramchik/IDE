//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QByteArray>
#include <QDeadlineTimer>
#include <QHash>
#include <QList>
#include <QObject>
#include <QPointer>
#include <QString>
#include <cstddef>
#include <memory>
#include <vector>

struct lua_State;
class LuaEngine;
class EditorTabs;
class EditorWidget;

struct PluginManifest {
    QString id;
    QString name;
    QString version;
    QString api;
    QString author;
    QString minIde;
    QString description;
    QString mainFile = "init.lua";
};

struct PluginCommand {
    QString id;
    QString title;
    int runRef = 0;
    int enabledRef = 0;
    bool menu = true;
    int handle = 0;
};

struct PluginSubscription {
    int event = 0;
    int ref = 0;
    int handle = 0;
};

struct PluginEventField {
    enum Type { String, Bool, Int, Buffer };
    const char *key = nullptr;
    Type type = String;
    QByteArray text;
    qint64 number = 0;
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
    QList<PluginSubscription> subscriptions;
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

    void setEditorTabs(EditorTabs *tabs);
    void ideReady();
    void ideShutdown();
    void windowFocusChanged(bool active);
    void themeChanged(const QString &name);
    void setProject(const QString &root);
    void pathCreated(const QString &path, bool isDir);
    void pathRenamed(const QString &oldPath, const QString &newPath, bool isDir);
    void pathRemoved(const QString &path, bool isDir);

signals:
    void message(const QString &text, int timeout = 5000);

private:
    struct RestartState {
        int attempts = 0;
        qint64 lastFailure = 0;
    };

    enum class ExecResult { Ok, Missing, Disabled, Failed };

    bool load(const QString &dir);
    void unload(Plugin &p, const char *reason);
    void unloadPlugins(const char *reason);
    bool unloadInstance(const Plugin *target, const char *reason);
    void deferUnload(const Plugin *target, const QString &id, const QString &name, const QString &dir, int generation);
    bool call(Plugin &p, int nargs, int nresults, QString &error);
    void reportError(const QString &id, const QString &name, const QString &text);
    void pluginError(Plugin &p, const QString &text);
    void scheduleRestart(const QString &id, const QString &name, const QString &dir);

    bool findCommand(const QString &id, Plugin *&plugin, qsizetype &index);
    bool commandEnabled(Plugin &p, int enabledRef, const QString &id);
    bool runCommand(Plugin &p, int runRef, lua_State *from, int first, int nargs, QString &error);
    ExecResult executeCommand(const QString &id, lua_State *from, int first, int nargs);

    void dispatch(const char *event, const QList<PluginEventField> &fields, const Plugin *skip = nullptr);
    bool hasSubscribers(const char *event) const;
    EditorWidget *editorById(int id) const;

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
    static int luaEventsOn(lua_State *L);

    static EditorWidget *checkBuffer(lua_State *L, int idx);
    static int luaEditorActive(lua_State *L);
    static int luaEditorList(lua_State *L);
    static int luaEditorGet(lua_State *L);
    static int luaEditorOpen(lua_State *L);
    static int luaBufferIndex(lua_State *L);
    static int luaBufferText(lua_State *L);
    static int luaBufferLine(lua_State *L);
    static int luaBufferLineCount(lua_State *L);
    static int luaBufferSetText(lua_State *L);
    static int luaBufferInsert(lua_State *L);
    static int luaBufferReplace(lua_State *L);
    static int luaBufferDelete(lua_State *L);
    static int luaBufferEdit(lua_State *L);
    static int luaBufferCursor(lua_State *L);
    static int luaBufferSetCursor(lua_State *L);
    static int luaBufferSelection(lua_State *L);
    static int luaBufferSelectedText(lua_State *L);
    static int luaBufferSelect(lua_State *L);
    static int luaBufferSave(lua_State *L);
    static int luaBufferActivate(lua_State *L);
    static int luaBufferIsValid(lua_State *L);
    static int replaceRange(lua_State *L, EditorWidget *editor, int first, bool hasEnd, int textIndex, const char *name);

    std::vector<std::unique_ptr<Plugin>> m_plugins;
    QHash<QString, RestartState> m_restart;
    QPointer<EditorTabs> m_tabs;
    QString m_projectRoot;
    Plugin *m_loading = nullptr;
    int m_executeDepth = 0;
    int m_dispatchDepth = 0;
    int m_generation = 0;
    bool m_shuttingDown = false;
};
