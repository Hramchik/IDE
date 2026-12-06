//
// Created by sanek on 05/12/2026.
//

#include "LuaEngine.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <lua.hpp>

namespace {

constexpr int kMaxErrorsPerMinute = 10;
constexpr int kRestartDelaysMs[] = {1000, 5000, 30000};
constexpr qint64 kResetAfterMs = 10 * 60 * 1000;
constexpr qint64 kLogMaxSize = 1024 * 1024;
constexpr int kMaxExecuteDepth = 16;
constexpr int kMaxCopyDepth = 32;
constexpr int kRegistrationCommand = 1;
constexpr const char *kRegistrationMeta = "ide.registration";

struct Registration {
    int kind;
    int handle;
};

struct ExecuteArgs {
    lua_State *from;
    int first;
    int nargs;
    int runRef;
};

Plugin *pluginOf(lua_State *L) {
    return *static_cast<Plugin **>(lua_getextraspace(L));
}

QString popError(lua_State *L) {
    const char *s = lua_tostring(L, -1);
    QString text = s ? QString::fromUtf8(s) : QStringLiteral("неизвестная ошибка");
    lua_pop(L, 1);
    return text;
}

bool loadFile(lua_State *L, const QString &path, const QString &chunkName, QString &error) {
    QFile file(path);
    if (!file.open(QIODevice::ReadOnly)) {
        error = "не удалось открыть " + chunkName;
        return false;
    }
    const QByteArray code = file.readAll();
    const QByteArray chunk = "@" + chunkName.toUtf8();
    if (luaL_loadbufferx(L, code.constData(), code.size(), chunk.constData(), "t") != LUA_OK) {
        error = popError(L);
        return false;
    }
    return true;
}

void setString(lua_State *L, const char *key, const QString &value) {
    lua_pushstring(L, value.toUtf8().constData());
    lua_setfield(L, -2, key);
}

void *pluginAlloc(void *ud, void *ptr, std::size_t osize, std::size_t nsize) {
    auto *p = static_cast<Plugin *>(ud);
    if (ptr == nullptr)
        osize = 0;
    if (nsize == 0) {
        std::free(ptr);
        p->memUsed -= osize;
        return nullptr;
    }
    if (nsize > osize && p->memUsed + (nsize - osize) > p->memLimit)
        return nullptr;
    void *block = std::realloc(ptr, nsize);
    if (block)
        p->memUsed = p->memUsed - osize + nsize;
    return block;
}

void timeLimitHook(lua_State *L, lua_Debug *) {
    Plugin *p = pluginOf(L);
    if (p->inCall && p->deadline.hasExpired())
        luaL_error(L, "превышен лимит времени вызова (%d мс)", p->callTimeoutMs);
}

int traceback(lua_State *L) {
    const char *msg = lua_tostring(L, 1);
    luaL_traceback(L, L, msg ? msg : "ошибка без текста", 1);
    return 1;
}

bool validCommandId(const char *id, std::size_t len) {
    if (len == 0)
        return false;
    for (std::size_t i = 0; i < len; ++i) {
        const char c = id[i];
        const bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z')
                        || (c >= '0' && c <= '9') || c == '_' || c == '-';
        if (!ok)
            return false;
    }
    return true;
}

const char *untransferable(lua_State *L, int idx, int depth) {
    switch (lua_type(L, idx)) {
    case LUA_TNIL:
    case LUA_TBOOLEAN:
    case LUA_TNUMBER:
    case LUA_TSTRING:
        return nullptr;
    case LUA_TTABLE:
        break;
    default:
        return luaL_typename(L, idx);
    }
    if (depth >= kMaxCopyDepth)
        return "таблицу с вложенностью больше 32 или с циклом";
    lua_pushnil(L);
    while (lua_next(L, idx) != 0) {
        const int top = lua_gettop(L);
        const char *bad = untransferable(L, top - 1, depth + 1);
        if (!bad)
            bad = untransferable(L, top, depth + 1);
        if (bad) {
            lua_pop(L, 2);
            return bad;
        }
        lua_pop(L, 1);
    }
    return nullptr;
}

void copyValue(lua_State *from, int idx, lua_State *to) {
    switch (lua_type(from, idx)) {
    case LUA_TBOOLEAN:
        lua_pushboolean(to, lua_toboolean(from, idx));
        break;
    case LUA_TNUMBER:
        if (lua_isinteger(from, idx))
            lua_pushinteger(to, lua_tointeger(from, idx));
        else
            lua_pushnumber(to, lua_tonumber(from, idx));
        break;
    case LUA_TSTRING: {
        std::size_t len = 0;
        const char *s = lua_tolstring(from, idx, &len);
        lua_pushlstring(to, s, len);
        break;
    }
    case LUA_TTABLE:
        luaL_checkstack(to, 4, "commands.execute");
        lua_newtable(to);
        lua_pushnil(from);
        while (lua_next(from, idx) != 0) {
            const int top = lua_gettop(from);
            copyValue(from, top - 1, to);
            copyValue(from, top, to);
            lua_rawset(to, -3);
            lua_pop(from, 1);
        }
        break;
    default:
        lua_pushnil(to);
        break;
    }
}

int executeTrampoline(lua_State *L) {
    const auto *args = static_cast<const ExecuteArgs *>(lua_touserdata(L, 1));
    lua_settop(L, 0);
    luaL_checkstack(L, args->nargs + 4, "commands.execute");
    lua_rawgeti(L, LUA_REGISTRYINDEX, args->runRef);
    for (int i = 0; i < args->nargs; ++i)
        copyValue(args->from, args->first + i, L);
    lua_call(L, args->nargs, 0);
    return 0;
}

}

LuaEngine::LuaEngine(QObject *parent) : QObject(parent) {}

LuaEngine::~LuaEngine() {
    for (auto &p : m_plugins)
        lua_close(p->L);
}

QString LuaEngine::pluginsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/plugins";
}

QString LuaEngine::pluginDataDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppDataLocation) + "/plugin-data";
}

QString LuaEngine::logsDir() {
    return QStandardPaths::writableLocation(QStandardPaths::AppLocalDataLocation) + "/logs";
}

void LuaEngine::log(const QString &source, const char *level, const QString &text) {
    const QString dir = logsDir();
    QDir().mkpath(dir);
    const QString path = dir + "/plugins.log";
    if (QFileInfo(path).size() > kLogMaxSize) {
        QFile::remove(dir + "/plugins.1.log");
        QFile::rename(path, dir + "/plugins.1.log");
    }
    const QString line = QString("%1 [%2] %3 %4")
        .arg(QDateTime::currentDateTime().toString("yyyy-MM-dd HH:mm:ss"),
             source, QString::fromLatin1(level), text);
    qDebug().noquote() << line;

    QFile file(path);
    if (file.open(QIODevice::Append | QIODevice::Text))
        file.write((line + "\n").toUtf8());
}

void LuaEngine::loadAll() {
    m_shuttingDown = false;
    QDir().mkpath(pluginsDir());
    const QDir root(pluginsDir());
    const QStringList dirs = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot, QDir::Name);
    for (const QString &name : dirs)
        load(root.filePath(name));
}

void LuaEngine::unloadAll() {
    m_shuttingDown = true;
    ++m_generation;
    for (auto &p : m_plugins)
        unload(*p);
    m_plugins.clear();
}

void LuaEngine::reloadAll() {
    unloadAll();
    m_restart.clear();
    loadAll();
}

bool LuaEngine::readManifest(const QString &dir, PluginManifest &m, QString &error) {
    lua_State *L = luaL_newstate();
    lua_sethook(L, [](lua_State *S, lua_Debug *) {
        luaL_error(S, "manifest.lua выполняется слишком долго");
    }, LUA_MASKCOUNT, 1'000'000);

    const QString chunkName = QFileInfo(dir).fileName() + "/manifest.lua";
    bool ok = loadFile(L, dir + "/manifest.lua", chunkName, error);
    if (ok && lua_pcall(L, 0, 1, 0) != LUA_OK) {
        error = popError(L);
        ok = false;
    }
    if (ok && !lua_istable(L, -1)) {
        error = "manifest.lua должен вернуть таблицу";
        ok = false;
    }

    auto readString = [&](const char *key, QString &dst, bool required) {
        if (!ok)
            return;
        lua_getfield(L, -1, key);
        if (lua_type(L, -1) == LUA_TSTRING) {
            dst = QString::fromUtf8(lua_tostring(L, -1));
        } else if (required || !lua_isnil(L, -1)) {
            error = QString("поле %1: нужна строка").arg(key);
            ok = false;
        }
        lua_pop(L, 1);
    };
    readString("id", m.id, true);
    readString("name", m.name, true);
    readString("version", m.version, true);
    readString("api", m.api, true);
    readString("author", m.author, true);
    readString("min_ide", m.minIde, true);
    readString("description", m.description, false);
    readString("main", m.main, false);

    if (ok) {
        lua_getfield(L, -1, "dependencies");
        if (!lua_istable(L, -1)) {
            error = "поле dependencies: нужна таблица, хотя бы {}";
            ok = false;
        }
        lua_pop(L, 1);
    }
    lua_close(L);
    if (!ok)
        return false;

    static const QRegularExpression idPattern("^[a-z0-9-]+\\.[a-z0-9-]+$");
    if (!idPattern.match(m.id).hasMatch()) {
        error = "id должен быть вида издатель.имя: строчные латинские буквы, цифры и -";
        return false;
    }
    if (QFileInfo(dir).fileName() != m.id) {
        error = QString("имя папки должно совпадать с id (%1)").arg(m.id);
        return false;
    }
    if (m.main.contains("..") || QDir::isAbsolutePath(m.main)) {
        error = "main должен быть файлом внутри папки плагина";
        return false;
    }
    return true;
}

void LuaEngine::openSandbox(lua_State *L) {
    const luaL_Reg libs[] = {
        {LUA_GNAME, luaopen_base},
        {LUA_STRLIBNAME, luaopen_string},
        {LUA_TABLIBNAME, luaopen_table},
        {LUA_MATHLIBNAME, luaopen_math},
        {LUA_UTF8LIBNAME, luaopen_utf8},
        {LUA_COLIBNAME, luaopen_coroutine},
        {LUA_OSLIBNAME, luaopen_os},
    };
    for (const luaL_Reg &lib : libs) {
        luaL_requiref(L, lib.name, lib.func, 1);
        lua_pop(L, 1);
    }

    lua_getglobal(L, "os");
    lua_newtable(L);
    for (const char *name : {"time", "clock", "date"}) {
        lua_getfield(L, -2, name);
        lua_setfield(L, -2, name);
    }
    lua_setglobal(L, "os");
    lua_pop(L, 1);

    lua_pushnil(L);
    lua_setglobal(L, "dofile");
    lua_pushnil(L);
    lua_setglobal(L, "loadfile");

    luaL_dostring(L,
        "local load, select = load, select\n"
        "_G.load = function(chunk, name, _, ...)\n"
        "  if select('#', ...) > 0 then return load(chunk, name, 't', ...) end\n"
        "  return load(chunk, name, 't')\n"
        "end\n");

    lua_newtable(L);
    lua_setfield(L, LUA_REGISTRYINDEX, "ide.loaded");
    lua_register(L, "require", &LuaEngine::luaRequire);
    lua_register(L, "print", &LuaEngine::luaPrint);
}

bool LuaEngine::load(const QString &dir) {
    if (m_shuttingDown)
        return false;

    auto p = std::make_unique<Plugin>();
    QString error;
    if (!readManifest(dir, p->manifest, error)) {
        const QString folder = QFileInfo(dir).fileName();
        reportError(folder, folder, "manifest.lua: " + error);
        return false;
    }
    const QString id = p->manifest.id;
    const QString name = p->manifest.name;
    if (std::any_of(m_plugins.begin(), m_plugins.end(),
                    [&](const auto &other) { return other->manifest.id == id; })) {
        log(id, "WARN", "уже загружен, повторная загрузка пропущена");
        return false;
    }
    p->path = dir;
    p->dataPath = pluginDataDir() + "/" + id;
    p->engine = this;
    QDir().mkpath(p->dataPath);

    lua_State *L = lua_newstate(&pluginAlloc, p.get());
    p->L = L;
    *static_cast<Plugin **>(lua_getextraspace(L)) = p.get();
    lua_sethook(L, &timeLimitHook, LUA_MASKCOUNT, 10'000);
    openSandbox(L);
    registerApi(L);

    m_loading = p.get();
    auto fail = [&](const QString &text) {
        m_loading = nullptr;
        reportError(id, name, text);
        lua_close(L);
        scheduleRestart(id, name, dir);
        return false;
    };

    if (!loadFile(L, dir + "/" + p->manifest.main, id + "/" + p->manifest.main, error))
        return fail(error);
    if (!call(*p, 0, 1, error))
        return fail(error);
    if (!lua_istable(L, -1))
        return fail(p->manifest.main + " должен вернуть таблицу");

    lua_getfield(L, -1, "activate");
    if (!lua_isfunction(L, -1))
        return fail("нет функции activate");
    lua_newtable(L);
    setString(L, "id", id);
    setString(L, "path", p->path);
    setString(L, "data_path", p->dataPath);
    if (!call(*p, 1, 0, error))
        return fail("activate: " + error);

    p->moduleRef = luaL_ref(L, LUA_REGISTRYINDEX);
    m_loading = nullptr;
    log(id, "INFO", "загружен, версия " + p->manifest.version);
    m_plugins.push_back(std::move(p));
    return true;
}

void LuaEngine::unload(Plugin &p) {
    lua_State *L = p.L;
    lua_rawgeti(L, LUA_REGISTRYINDEX, p.moduleRef);
    lua_getfield(L, -1, "deactivate");
    if (lua_isfunction(L, -1)) {
        QString error;
        if (!call(p, 0, 0, error))
            reportError(p.manifest.id, p.manifest.name, "deactivate: " + error);
    } else {
        lua_pop(L, 1);
    }
    lua_pop(L, 1);
    lua_close(L);
    p.L = nullptr;
    p.commands.clear();
    log(p.manifest.id, "INFO", "выгружен");
}

bool LuaEngine::unloadInstance(const Plugin *target) {
    auto it = std::find_if(m_plugins.begin(), m_plugins.end(),
                           [&](const auto &p) { return p.get() == target; });
    if (it == m_plugins.end())
        return false;
    unload(**it);
    m_plugins.erase(it);
    return true;
}

bool LuaEngine::call(Plugin &p, int nargs, int nresults, QString &error) {
    lua_State *L = p.L;
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, &traceback);
    lua_insert(L, base);
    const bool outer = !p.inCall;
    if (outer) {
        p.deadline.setRemainingTime(p.callTimeoutMs);
        p.inCall = true;
    }
    const int status = lua_pcall(L, nargs, nresults, base);
    if (outer)
        p.inCall = false;
    lua_remove(L, base);
    if (status == LUA_OK)
        return true;
    if (status == LUA_ERRMEM) {
        lua_pop(L, 1);
        error = QString("превышен лимит памяти (%1 МБ)").arg(p.memLimit / (1024 * 1024));
    } else {
        error = popError(L);
    }
    return false;
}

void LuaEngine::reportError(const QString &id, const QString &name, const QString &text) {
    log(id, "ERROR", text);
    emit message(QString("Плагин %1: ошибка — %2").arg(name, text.section('\n', 0, 0)));
}

void LuaEngine::pluginError(Plugin &p, const QString &text) {
    reportError(p.manifest.id, p.manifest.name, text);
    if (p.failed || &p == m_loading)
        return;

    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    p.errorTimes.append(now);
    while (!p.errorTimes.isEmpty() && now - p.errorTimes.first() > 60'000)
        p.errorTimes.removeFirst();
    if (p.errorTimes.size() <= kMaxErrorsPerMinute)
        return;

    p.failed = true;
    log(p.manifest.id, "ERROR", QString("больше %1 ошибок за минуту").arg(kMaxErrorsPerMinute));
    const QString id = p.manifest.id, name = p.manifest.name, dir = p.path;
    const Plugin *target = &p;
    const int generation = m_generation;
    QTimer::singleShot(0, this, [this, target, generation, id, name, dir] {
        if (generation != m_generation || !unloadInstance(target))
            return;
        scheduleRestart(id, name, dir);
    });
}

void LuaEngine::scheduleRestart(const QString &id, const QString &name, const QString &dir) {
    if (m_shuttingDown)
        return;
    RestartState &s = m_restart[id];
    const qint64 now = QDateTime::currentMSecsSinceEpoch();
    if (now - s.lastFailure > kResetAfterMs)
        s.attempts = 0;
    s.lastFailure = now;

    const int maxAttempts = int(std::size(kRestartDelaysMs));
    if (s.attempts >= maxAttempts) {
        log(id, "ERROR", "отключён: перезапуски не помогли");
        emit message(QString("Плагин %1 отключён, подробности в plugins.log").arg(name));
        return;
    }
    const int delay = kRestartDelaysMs[s.attempts++];
    log(id, "WARN", QString("перезапуск через %1 с, попытка %2 из %3")
                        .arg(delay / 1000).arg(s.attempts).arg(maxAttempts));
    const int generation = m_generation;
    QTimer::singleShot(delay, this, [this, generation, dir] {
        if (generation == m_generation)
            load(dir);
    });
}

bool LuaEngine::findCommand(const QString &id, Plugin *&plugin, qsizetype &index) {
    auto match = [&](Plugin *p) {
        if (!p || !p->L || p->failed)
            return false;
        const QString prefix = p->manifest.id + ".";
        if (!id.startsWith(prefix))
            return false;
        const QStringView name = QStringView(id).mid(prefix.size());
        for (qsizetype i = 0; i < p->commands.size(); ++i) {
            if (p->commands[i].id == name) {
                plugin = p;
                index = i;
                return true;
            }
        }
        return false;
    };
    for (auto &p : m_plugins) {
        if (match(p.get()))
            return true;
    }
    return match(m_loading);
}

bool LuaEngine::commandEnabled(Plugin &p, int enabledRef, const QString &id) {
    if (enabledRef == 0)
        return true;
    lua_State *L = p.L;
    QString error;
    if (!lua_checkstack(L, 4)) {
        pluginError(p, QString("команда %1: enabled: переполнен стек Lua").arg(id));
        return false;
    }
    lua_rawgeti(L, LUA_REGISTRYINDEX, enabledRef);
    if (!call(p, 0, 1, error)) {
        pluginError(p, QString("команда %1: enabled: %2").arg(id, error));
        return false;
    }
    const bool enabled = lua_toboolean(L, -1);
    lua_pop(L, 1);
    return enabled;
}

bool LuaEngine::runCommand(Plugin &p, int runRef, lua_State *from, int first, int nargs, QString &error) {
    lua_State *L = p.L;
    if (!lua_checkstack(L, nargs + 4)) {
        error = "переполнен стек Lua";
        return false;
    }
    if (from == L) {
        lua_rawgeti(L, LUA_REGISTRYINDEX, runRef);
        for (int i = 0; i < nargs; ++i)
            lua_pushvalue(L, first + i);
        return call(p, nargs, 0, error);
    }
    ExecuteArgs args{from, first, nargs, runRef};
    lua_pushcfunction(L, &executeTrampoline);
    lua_pushlightuserdata(L, &args);
    return call(p, 1, 0, error);
}

LuaEngine::ExecResult LuaEngine::executeCommand(const QString &id, lua_State *from, int first, int nargs) {
    Plugin *target = nullptr;
    qsizetype index = -1;
    if (!findCommand(id, target, index))
        return ExecResult::Missing;
    if (!commandEnabled(*target, target->commands[index].enabledRef, id))
        return ExecResult::Disabled;
    if (!findCommand(id, target, index))
        return ExecResult::Missing;

    const int runRef = target->commands[index].runRef;
    QString error;
    ++m_executeDepth;
    const bool ok = runCommand(*target, runRef, from, first, nargs, error);
    --m_executeDepth;
    if (ok)
        return ExecResult::Ok;
    pluginError(*target, QString("команда %1: %2").arg(id, error));
    return ExecResult::Failed;
}

QList<PluginMenuEntry> LuaEngine::menuEntries() {
    QList<PluginMenuEntry> result;
    for (std::size_t i = 0; i < m_plugins.size(); ++i) {
        Plugin &p = *m_plugins[i];
        if (!p.L || p.failed)
            continue;
        PluginMenuEntry entry{p.manifest.id, p.manifest.name, {}};
        const QList<PluginCommand> commands = p.commands;
        for (const PluginCommand &c : commands) {
            if (!c.menu)
                continue;
            const QString id = p.manifest.id + "." + c.id;
            entry.commands.append({id, c.title, commandEnabled(p, c.enabledRef, id)});
        }
        if (!p.failed)
            result.append(entry);
    }
    return result;
}

void LuaEngine::executeFromMenu(const QString &id) {
    const ExecResult result = executeCommand(id, nullptr, 0, 0);
    if (result == ExecResult::Missing)
        emit message(QString("Команда %1 не найдена").arg(id));
    else if (result == ExecResult::Disabled)
        emit message(QString("Команда %1 сейчас недоступна").arg(id));
}

void LuaEngine::registerApi(lua_State *L) {
    lua_newtable(L);

    lua_newtable(L);
    lua_pushcfunction(L, &LuaEngine::luaUiMessage);
    lua_setfield(L, -2, "message");
    lua_setfield(L, -2, "ui");

    lua_newtable(L);
    lua_pushcfunction(L, &LuaEngine::luaCommandsRegister);
    lua_setfield(L, -2, "register");
    lua_pushcfunction(L, &LuaEngine::luaCommandsExecute);
    lua_setfield(L, -2, "execute");
    lua_setfield(L, -2, "commands");

    lua_newtable(L);
    for (const char *level : {"info", "warn", "error", "debug"}) {
        const QByteArray upper = QByteArray(level).toUpper();
        lua_pushstring(L, upper.constData());
        lua_pushcclosure(L, &LuaEngine::luaLog, 1);
        lua_setfield(L, -2, level);
    }
    lua_setfield(L, -2, "log");

    lua_setglobal(L, "ide");

    luaL_newmetatable(L, kRegistrationMeta);
    lua_newtable(L);
    lua_pushcfunction(L, &LuaEngine::luaRegistrationDispose);
    lua_setfield(L, -2, "dispose");
    lua_setfield(L, -2, "__index");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);
}

int LuaEngine::luaRequire(lua_State *L) {
    const char *name = luaL_checkstring(L, 1);
    lua_getfield(L, LUA_REGISTRYINDEX, "ide.loaded");
    lua_getfield(L, -1, name);
    if (!lua_isnil(L, -1))
        return 1;
    lua_pop(L, 1);

    bool ok;
    {
        static const QRegularExpression namePattern("^[A-Za-z0-9_]+(\\.[A-Za-z0-9_]+)*$");
        const QString module = QString::fromUtf8(name);
        QString error;
        if (!namePattern.match(module).hasMatch()) {
            error = "недопустимое имя модуля";
            ok = false;
        } else {
            const Plugin *p = pluginOf(L);
            const QString rel = "lib/" + QString(module).replace('.', '/') + ".lua";
            ok = loadFile(L, p->path + "/" + rel, p->manifest.id + "/" + rel, error);
        }
        if (!ok) {
            const QByteArray msg = QString("require '%1': %2").arg(module, error).toUtf8();
            lua_pushlstring(L, msg.constData(), msg.size());
        }
    }
    if (!ok)
        return lua_error(L);

    lua_pushstring(L, name);
    lua_call(L, 1, 1);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        lua_pushboolean(L, 1);
    }
    lua_pushvalue(L, -1);
    lua_setfield(L, -3, name);
    return 1;
}

int LuaEngine::luaUiMessage(lua_State *L) {
    Plugin *p = pluginOf(L);
    std::size_t len = 0;
    const char *text = luaL_checklstring(L, 1, &len);
    lua_Integer timeout = 3000;
    if (!lua_isnoneornil(L, 2)) {
        luaL_checktype(L, 2, LUA_TTABLE);
        lua_getfield(L, 2, "level");
        if (!lua_isnil(L, -1)) {
            const char *level = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : "";
            if (std::strcmp(level, "info") != 0 && std::strcmp(level, "warning") != 0
                && std::strcmp(level, "error") != 0)
                return luaL_error(L, "ui.message: level должен быть \"info\", \"warning\" или \"error\"");
        }
        lua_pop(L, 1);
        lua_getfield(L, 2, "timeout");
        if (!lua_isnil(L, -1)) {
            if (!lua_isinteger(L, -1) || lua_tointeger(L, -1) <= 0)
                return luaL_error(L, "ui.message: timeout должен быть целым числом мс больше 0");
            timeout = std::min<lua_Integer>(lua_tointeger(L, -1), 3'600'000);
        }
        lua_pop(L, 1);
    }
    emit p->engine->message(p->manifest.name + ": " + QString::fromUtf8(text, qsizetype(len)), int(timeout));
    return 0;
}

int LuaEngine::luaCommandsRegister(lua_State *L) {
    Plugin *p = pluginOf(L);
    luaL_checktype(L, 1, LUA_TTABLE);
    lua_settop(L, 1);

    lua_pushnil(L);
    while (lua_next(L, 1) != 0) {
        lua_pop(L, 1);
        const char *key = lua_type(L, -1) == LUA_TSTRING ? lua_tostring(L, -1) : nullptr;
        bool known = false;
        for (const char *field : {"id", "title", "run", "enabled", "menu"}) {
            if (key && std::strcmp(key, field) == 0)
                known = true;
        }
        if (!known)
            return luaL_error(L, "commands.register: неизвестное поле %s", key ? key : luaL_typename(L, -1));
    }

    lua_getfield(L, 1, "id");
    lua_getfield(L, 1, "title");
    lua_getfield(L, 1, "run");
    lua_getfield(L, 1, "enabled");
    lua_getfield(L, 1, "menu");

    if (lua_type(L, 2) != LUA_TSTRING)
        return luaL_error(L, "commands.register: поле id: нужна строка");
    std::size_t idLen = 0;
    const char *id = lua_tolstring(L, 2, &idLen);
    if (!validCommandId(id, idLen))
        return luaL_error(L, "commands.register: поле id: только латинские буквы, цифры, _ и -");
    if (lua_type(L, 3) != LUA_TSTRING || lua_rawlen(L, 3) == 0)
        return luaL_error(L, "commands.register: поле title: нужна непустая строка");
    if (!lua_isfunction(L, 4))
        return luaL_error(L, "commands.register: поле run: нужна функция");
    if (!lua_isnil(L, 5) && !lua_isfunction(L, 5))
        return luaL_error(L, "commands.register: поле enabled: нужна функция");
    if (!lua_isnil(L, 6) && !lua_isboolean(L, 6))
        return luaL_error(L, "commands.register: поле menu: нужно true или false");

    bool duplicate = false;
    {
        const QString commandId = QString::fromUtf8(id, qsizetype(idLen));
        duplicate = std::any_of(p->commands.cbegin(), p->commands.cend(),
                                [&](const PluginCommand &c) { return c.id == commandId; });
    }
    if (duplicate)
        return luaL_error(L, "commands.register: команда %s уже зарегистрирована", id);

    auto *reg = static_cast<Registration *>(lua_newuserdatauv(L, sizeof(Registration), 0));
    reg->kind = kRegistrationCommand;
    reg->handle = p->nextHandle++;
    luaL_setmetatable(L, kRegistrationMeta);

    lua_pushvalue(L, 4);
    const int runRef = luaL_ref(L, LUA_REGISTRYINDEX);
    int enabledRef = 0;
    if (!lua_isnil(L, 5)) {
        lua_pushvalue(L, 5);
        enabledRef = luaL_ref(L, LUA_REGISTRYINDEX);
    }

    {
        PluginCommand c;
        c.id = QString::fromUtf8(id, qsizetype(idLen));
        c.title = QString::fromUtf8(lua_tostring(L, 3));
        c.runRef = runRef;
        c.enabledRef = enabledRef;
        c.menu = lua_isnil(L, 6) || lua_toboolean(L, 6);
        c.handle = reg->handle;
        p->commands.append(c);
    }
    return 1;
}

int LuaEngine::luaCommandsExecute(lua_State *L) {
    Plugin *caller = pluginOf(L);
    LuaEngine *engine = caller->engine;
    std::size_t len = 0;
    const char *id = luaL_checklstring(L, 1, &len);
    const int nargs = lua_gettop(L) - 1;
    if (engine->m_executeDepth >= kMaxExecuteDepth)
        return luaL_error(L, "commands.execute: вложенность вызовов больше %d", kMaxExecuteDepth);
    luaL_checkstack(L, 2 * kMaxCopyDepth + 8, "commands.execute");
    for (int i = 0; i < nargs; ++i) {
        const char *bad = untransferable(L, 2 + i, 0);
        if (bad)
            return luaL_error(L, "commands.execute: аргумент %d: нельзя передать %s", 2 + i, bad);
    }

    ExecResult result;
    char reason[512] = {};
    {
        const QString fullId = QString::fromUtf8(id, qsizetype(len));
        result = engine->executeCommand(fullId, L, 2, nargs);
        QString text;
        if (result == ExecResult::Missing)
            text = QString("команда %1 не найдена").arg(fullId);
        else if (result == ExecResult::Disabled)
            text = QString("команда %1 сейчас недоступна").arg(fullId);
        else if (result == ExecResult::Failed)
            text = QString("команда %1 завершилась с ошибкой").arg(fullId);
        const QByteArray utf8 = text.toUtf8();
        std::snprintf(reason, sizeof reason, "%s", utf8.constData());
    }

    if (result == ExecResult::Ok) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushboolean(L, 0);
    lua_pushstring(L, reason);
    return 2;
}

int LuaEngine::luaRegistrationDispose(lua_State *L) {
    auto *reg = static_cast<Registration *>(luaL_checkudata(L, 1, kRegistrationMeta));
    Plugin *p = pluginOf(L);
    if (reg->kind == kRegistrationCommand) {
        for (qsizetype i = 0; i < p->commands.size(); ++i) {
            if (p->commands[i].handle != reg->handle)
                continue;
            luaL_unref(L, LUA_REGISTRYINDEX, p->commands[i].runRef);
            if (p->commands[i].enabledRef != 0)
                luaL_unref(L, LUA_REGISTRYINDEX, p->commands[i].enabledRef);
            p->commands.removeAt(i);
            break;
        }
    }
    reg->handle = 0;
    return 0;
}

int LuaEngine::luaLog(lua_State *L) {
    const char *level = lua_tostring(L, lua_upvalueindex(1));
    const char *text = luaL_checkstring(L, 1);
    if (std::strcmp(level, "DEBUG") == 0
        && !QSettings().value("plugins/debugLog", false).toBool())
        return 0;
    log(pluginOf(L)->manifest.id, level, QString::fromUtf8(text));
    return 0;
}

int LuaEngine::luaPrint(lua_State *L) {
    const int n = lua_gettop(L);
    luaL_Buffer b;
    luaL_buffinit(L, &b);
    for (int i = 1; i <= n; ++i) {
        if (i > 1)
            luaL_addchar(&b, '\t');
        luaL_tolstring(L, i, nullptr);
        luaL_addvalue(&b);
    }
    luaL_pushresult(&b);
    log(pluginOf(L)->manifest.id, "INFO", QString::fromUtf8(lua_tostring(L, -1)));
    return 0;
}
