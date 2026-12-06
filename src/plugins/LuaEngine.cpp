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
#include <cstdlib>
#include <cstring>
#include <iterator>
#include <lua.hpp>

namespace {

constexpr int kMaxErrorsPerMinute = 10;
constexpr int kRestartDelaysMs[] = {1000, 5000, 30000};
constexpr qint64 kResetAfterMs = 10 * 60 * 1000;
constexpr qint64 kLogMaxSize = 1024 * 1024;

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
    for (auto &p : m_plugins)
        unload(*p);
    m_plugins.clear();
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
    p->path = dir;
    p->dataPath = pluginDataDir() + "/" + p->manifest.id;
    p->engine = this;
    QDir().mkpath(p->dataPath);

    const QString id = p->manifest.id;
    const QString name = p->manifest.name;

    lua_State *L = lua_newstate(&pluginAlloc, p.get());
    p->L = L;
    *static_cast<Plugin **>(lua_getextraspace(L)) = p.get();
    lua_sethook(L, &timeLimitHook, LUA_MASKCOUNT, 10'000);
    openSandbox(L);
    registerApi(L);

    auto fail = [&](const QString &text) {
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
    log(p.manifest.id, "INFO", "выгружен");
}

void LuaEngine::unloadById(const QString &id) {
    auto it = std::find_if(m_plugins.begin(), m_plugins.end(),
                           [&](const auto &p) { return p->manifest.id == id; });
    if (it == m_plugins.end())
        return;
    unload(**it);
    m_plugins.erase(it);
}

bool LuaEngine::call(Plugin &p, int nargs, int nresults, QString &error) {
    lua_State *L = p.L;
    const int base = lua_gettop(L) - nargs;
    lua_pushcfunction(L, &traceback);
    lua_insert(L, base);
    p.deadline.setRemainingTime(p.callTimeoutMs);
    p.inCall = true;
    const int status = lua_pcall(L, nargs, nresults, base);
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
    if (p.failed)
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
    QTimer::singleShot(0, this, [this, id, name, dir] {
        unloadById(id);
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
    QTimer::singleShot(delay, this, [this, dir] { load(dir); });
}

void LuaEngine::registerApi(lua_State *L) {
    lua_newtable(L);

    lua_newtable(L);
    lua_pushcfunction(L, &LuaEngine::luaUiMessage);
    lua_setfield(L, -2, "message");
    lua_setfield(L, -2, "ui");

    lua_newtable(L);
    for (const char *level : {"info", "warn", "error", "debug"}) {
        const QByteArray upper = QByteArray(level).toUpper();
        lua_pushstring(L, upper.constData());
        lua_pushcclosure(L, &LuaEngine::luaLog, 1);
        lua_setfield(L, -2, level);
    }
    lua_setfield(L, -2, "log");

    lua_setglobal(L, "ide");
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
    const QString text = QString::fromUtf8(luaL_checkstring(L, 1));
    emit p->engine->message(p->manifest.name + ": " + text);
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