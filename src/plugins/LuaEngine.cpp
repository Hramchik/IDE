//
// Created by sanek on 05/12/2026.
//

#include "LuaEngine.h"

#include "../editor/EditorTabs.h"
#include "../editor/EditorWidget.h"

#include <QDateTime>
#include <QDebug>
#include <QDir>
#include <QFile>
#include <QFileInfo>
#include <QRegularExpression>
#include <QSettings>
#include <QStandardPaths>
#include <QTextBlock>
#include <QTextCursor>
#include <QTextDocument>
#include <QTimer>
#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <climits>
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
constexpr int kMaxDispatchDepth = 8;
constexpr int kRegistrationCommand = 1;
constexpr int kRegistrationEvent = 2;
constexpr const char *kRegistrationMeta = "ide.registration";
constexpr const char *kBufferMeta = "ide.buffer";
constexpr const char *kBufferCache = "ide.buffers";

constexpr const char *kEventNames[] = {
    "ready", "shutdown", "window.focus_gained", "window.focus_lost", "settings.changed",
    "theme.changed", "plugin.activated", "plugin.deactivated", "project.opened", "project.closed",
    "buffer.opened", "buffer.closed", "buffer.activated", "buffer.dirty_changed",
    "buffer.before_save", "buffer.saved", "buffer.path_changed",
    "path.created", "path.renamed", "path.removed",
};

#ifdef Q_OS_WIN
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseInsensitive;
#else
constexpr Qt::CaseSensitivity kPathCase = Qt::CaseSensitive;
#endif

struct BufferRef {
    int id;
};

struct EventArgs {
    int ref;
    const QList<PluginEventField> *fields;
};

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
    if (msg && std::strstr(msg, "\nstack traceback:")) {
        lua_settop(L, 1);
        return 1;
    }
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

int eventIndex(const char *name) {
    for (int i = 0; i < int(std::size(kEventNames)); ++i) {
        if (std::strcmp(kEventNames[i], name) == 0)
            return i;
    }
    return -1;
}

void pushBuffer(lua_State *L, int id) {
    lua_getfield(L, LUA_REGISTRYINDEX, kBufferCache);
    lua_rawgeti(L, -1, id);
    if (lua_isnil(L, -1)) {
        lua_pop(L, 1);
        auto *ref = static_cast<BufferRef *>(lua_newuserdatauv(L, sizeof(BufferRef), 0));
        ref->id = id;
        luaL_setmetatable(L, kBufferMeta);
        lua_pushvalue(L, -1);
        lua_rawseti(L, -3, id);
    }
    lua_remove(L, -2);
}

int pushBytesThunk(lua_State *L) {
    const auto *bytes = static_cast<const QByteArray *>(lua_touserdata(L, 1));
    lua_pushlstring(L, bytes->constData(), std::size_t(bytes->size()));
    return 1;
}

int pushBytes(lua_State *L, const QByteArray &bytes) {
    lua_pushcfunction(L, &pushBytesThunk);
    lua_pushlightuserdata(L, const_cast<QByteArray *>(&bytes));
    return lua_pcall(L, 1, 1, 0);
}

int bufferToString(lua_State *L) {
    const auto *ref = static_cast<const BufferRef *>(luaL_checkudata(L, 1, kBufferMeta));
    lua_pushfstring(L, "buffer %d", ref->id);
    return 1;
}

int bufferNewIndex(lua_State *L) {
    return luaL_error(L, "поля вкладки только для чтения");
}

int eventTrampoline(lua_State *L) {
    const auto *args = static_cast<const EventArgs *>(lua_touserdata(L, 1));
    lua_settop(L, 0);
    luaL_checkstack(L, 8, "events");
    lua_rawgeti(L, LUA_REGISTRYINDEX, args->ref);
    lua_createtable(L, 0, int(args->fields->size()));
    for (const PluginEventField &f : *args->fields) {
        switch (f.type) {
        case PluginEventField::String:
            lua_pushlstring(L, f.text.constData(), std::size_t(f.text.size()));
            break;
        case PluginEventField::Bool:
            lua_pushboolean(L, f.number != 0);
            break;
        case PluginEventField::Int:
            lua_pushinteger(L, lua_Integer(f.number));
            break;
        case PluginEventField::Buffer:
            pushBuffer(L, int(f.number));
            break;
        }
        lua_setfield(L, -2, f.key);
    }
    lua_call(L, 1, 0);
    return 0;
}

PluginEventField textField(const char *key, const QString &value) {
    PluginEventField f;
    f.key = key;
    f.type = PluginEventField::String;
    f.text = value.toUtf8();
    return f;
}

PluginEventField numberField(const char *key, PluginEventField::Type type, qint64 value) {
    PluginEventField f;
    f.key = key;
    f.type = type;
    f.number = value;
    return f;
}

void addPath(QList<PluginEventField> &fields, const char *key, const QString &path) {
    if (!path.isEmpty())
        fields << textField(key, QDir::fromNativeSeparators(path));
}

bool insideRoot(const QString &path, const QString &root) {
    if (path.compare(root, kPathCase) == 0)
        return true;
    return path.startsWith(root.endsWith('/') ? root : root + '/', kPathCase);
}

int utf16Offset(const QString &s, lua_Integer col) {
    if (col < 1)
        return -1;
    qsizetype i = 0;
    for (lua_Integer c = 1; c < col; ++c) {
        if (i >= s.size())
            return -1;
        i += (s.at(i).isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate()) ? 2 : 1;
    }
    return int(i);
}

lua_Integer codePointColumn(const QString &s, int offset) {
    lua_Integer col = 1;
    qsizetype i = 0;
    while (i < offset && i < s.size()) {
        i += (s.at(i).isHighSurrogate() && i + 1 < s.size() && s.at(i + 1).isLowSurrogate()) ? 2 : 1;
        ++col;
    }
    return col;
}

bool resolvePosition(QTextDocument *doc, lua_Integer line, lua_Integer col, int &pos) {
    if (line < 1 || line > doc->blockCount())
        return false;
    const QTextBlock block = doc->findBlockByNumber(int(line - 1));
    const int offset = utf16Offset(block.text(), col);
    if (offset < 0)
        return false;
    pos = block.position() + offset;
    return true;
}

void positionOf(QTextDocument *doc, int pos, lua_Integer &line, lua_Integer &col) {
    const QTextBlock block = doc->findBlock(pos);
    line = block.blockNumber() + 1;
    col = codePointColumn(block.text(), pos - block.position());
}

QString normalizeText(const char *s, std::size_t len) {
    QString text = QString::fromUtf8(s, qsizetype(len));
    text.replace(QLatin1String("\r\n"), QLatin1String("\n"));
    text.replace(QLatin1Char('\r'), QLatin1Char('\n'));
    return text;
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
    unloadPlugins("shutdown");
}

void LuaEngine::unloadPlugins(const char *reason) {
    m_shuttingDown = true;
    ++m_generation;
    for (auto &p : m_plugins)
        unload(*p, reason);
    m_plugins.clear();
}

void LuaEngine::reloadAll() {
    unloadPlugins("reload");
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
    readString("main", m.mainFile, false);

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
    if (m.mainFile.contains("..") || QDir::isAbsolutePath(m.mainFile)) {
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

    if (!loadFile(L, dir + "/" + p->manifest.mainFile, id + "/" + p->manifest.mainFile, error))
        return fail(error);
    if (!call(*p, 0, 1, error))
        return fail(error);
    if (!lua_istable(L, -1))
        return fail(p->manifest.mainFile + " должен вернуть таблицу");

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
    const Plugin *loaded = p.get();
    const QString version = p->manifest.version;
    m_plugins.push_back(std::move(p));
    dispatch("plugin.activated", {textField("id", id), textField("version", version)}, loaded);
    return true;
}

void LuaEngine::unload(Plugin &p, const char *reason) {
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
    p.subscriptions.clear();
    log(p.manifest.id, "INFO", "выгружен");
    dispatch("plugin.deactivated", {textField("id", p.manifest.id), textField("version", p.manifest.version),
                                    textField("reason", QString::fromLatin1(reason))});
}

bool LuaEngine::unloadInstance(const Plugin *target, const char *reason) {
    auto it = std::find_if(m_plugins.begin(), m_plugins.end(),
                           [&](const auto &p) { return p.get() == target; });
    if (it == m_plugins.end())
        return false;
    std::unique_ptr<Plugin> owned = std::move(*it);
    m_plugins.erase(it);
    unload(*owned, reason);
    return true;
}

void LuaEngine::deferUnload(const Plugin *target, const QString &id, const QString &name, const QString &dir,
                            int generation) {
    QTimer::singleShot(0, this, [=, this] {
        if (generation != m_generation)
            return;
        const bool loaded = std::any_of(m_plugins.begin(), m_plugins.end(),
                                        [&](const auto &p) { return p.get() == target; });
        if (!loaded)
            return;
        if (target->inCall) {
            deferUnload(target, id, name, dir, generation);
            return;
        }
        unloadInstance(target, "error");
        scheduleRestart(id, name, dir);
    });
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
    deferUnload(&p, id, name, dir, m_generation);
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

bool LuaEngine::hasSubscribers(const char *event) const {
    const int index = eventIndex(event);
    for (const auto &p : m_plugins) {
        if (!p->L || p->failed)
            continue;
        for (const PluginSubscription &s : p->subscriptions) {
            if (s.event == index)
                return true;
        }
    }
    return false;
}

void LuaEngine::dispatch(const char *event, const QList<PluginEventField> &fields, const Plugin *skip) {
    const int index = eventIndex(event);
    if (index < 0 || !hasSubscribers(event))
        return;
    if (m_dispatchDepth >= kMaxDispatchDepth) {
        log("ide", "WARN", QString("событие %1 пропущено: вложенность больше %2")
                               .arg(QString::fromLatin1(event)).arg(kMaxDispatchDepth));
        return;
    }
    ++m_dispatchDepth;
    std::vector<Plugin *> plugins;
    for (auto &p : m_plugins)
        plugins.push_back(p.get());
    for (Plugin *p : plugins) {
        if (p == skip)
            continue;
        const QList<PluginSubscription> subscriptions = p->subscriptions;
        for (const PluginSubscription &s : subscriptions) {
            if (s.event != index || !p->L || p->failed)
                continue;
            const bool active = std::any_of(p->subscriptions.cbegin(), p->subscriptions.cend(),
                                            [&](const PluginSubscription &c) { return c.handle == s.handle; });
            if (!active)
                continue;
            lua_State *L = p->L;
            QString error;
            if (!lua_checkstack(L, 4)) {
                pluginError(*p, QString("событие %1: переполнен стек Lua").arg(QString::fromLatin1(event)));
                continue;
            }
            EventArgs args{s.ref, &fields};
            lua_pushcfunction(L, &eventTrampoline);
            lua_pushlightuserdata(L, &args);
            if (!call(*p, 1, 0, error))
                pluginError(*p, QString("событие %1: %2").arg(QString::fromLatin1(event), error));
        }
    }
    --m_dispatchDepth;
}

EditorWidget *LuaEngine::editorById(int id) const {
    return m_tabs ? m_tabs->editorById(id) : nullptr;
}

void LuaEngine::setEditorTabs(EditorTabs *tabs) {
    m_tabs = tabs;
    connect(tabs, &EditorTabs::bufferOpened, this, [this](EditorWidget *editor) {
        if (hasSubscribers("buffer.opened"))
            dispatch("buffer.opened", {numberField("buffer", PluginEventField::Buffer, editor->id())});
    });
    connect(tabs, &EditorTabs::bufferClosed, this, [this](int id, const QString &path) {
        if (!hasSubscribers("buffer.closed"))
            return;
        QList<PluginEventField> fields{numberField("id", PluginEventField::Int, id)};
        addPath(fields, "path", path);
        dispatch("buffer.closed", fields);
    });
    connect(tabs, &EditorTabs::bufferActivated, this, [this](EditorWidget *editor, EditorWidget *previous) {
        if (!hasSubscribers("buffer.activated"))
            return;
        QList<PluginEventField> fields{numberField("buffer", PluginEventField::Buffer, editor->id())};
        if (previous && editorById(previous->id()))
            fields << numberField("previous", PluginEventField::Buffer, previous->id());
        dispatch("buffer.activated", fields);
    });
    connect(tabs, &EditorTabs::bufferDirtyChanged, this, [this](EditorWidget *editor, bool dirty) {
        if (!hasSubscribers("buffer.dirty_changed"))
            return;
        const int id = editor->id();
        QTimer::singleShot(0, this, [this, id, dirty] {
            if (!editorById(id))
                return;
            dispatch("buffer.dirty_changed", {numberField("buffer", PluginEventField::Buffer, id),
                                              numberField("dirty", PluginEventField::Bool, dirty)});
        });
    });
    connect(tabs, &EditorTabs::bufferBeforeSave, this, [this](EditorWidget *editor) {
        if (hasSubscribers("buffer.before_save"))
            dispatch("buffer.before_save", {numberField("buffer", PluginEventField::Buffer, editor->id())});
    });
    connect(tabs, &EditorTabs::bufferSaved, this, [this](EditorWidget *editor) {
        if (hasSubscribers("buffer.saved"))
            dispatch("buffer.saved", {numberField("buffer", PluginEventField::Buffer, editor->id())});
    });
    connect(tabs, &EditorTabs::bufferPathChanged, this,
            [this](EditorWidget *editor, const QString &oldPath, const QString &newPath) {
        if (!hasSubscribers("buffer.path_changed"))
            return;
        QList<PluginEventField> fields{numberField("buffer", PluginEventField::Buffer, editor->id())};
        addPath(fields, "old_path", oldPath);
        addPath(fields, "new_path", newPath);
        dispatch("buffer.path_changed", fields);
    });
}

void LuaEngine::ideReady() {
    dispatch("ready", {});
}

void LuaEngine::ideShutdown() {
    dispatch("shutdown", {});
}

void LuaEngine::windowFocusChanged(bool active) {
    dispatch(active ? "window.focus_gained" : "window.focus_lost", {});
}

void LuaEngine::themeChanged(const QString &name) {
    dispatch("theme.changed", {textField("name", name)});
}

void LuaEngine::setProject(const QString &root) {
    const QString clean = root.isEmpty() ? QString() : QDir::cleanPath(QFileInfo(root).absoluteFilePath());
    const QString old = m_projectRoot;
    m_projectRoot = clean;
    if (!old.isEmpty())
        dispatch("project.closed", {textField("root", old)});
    if (!clean.isEmpty())
        dispatch("project.opened", {textField("root", clean)});
}

void LuaEngine::pathCreated(const QString &path, bool isDir) {
    QList<PluginEventField> fields;
    addPath(fields, "path", path);
    fields << numberField("is_dir", PluginEventField::Bool, isDir);
    dispatch("path.created", fields);
}

void LuaEngine::pathRenamed(const QString &oldPath, const QString &newPath, bool isDir) {
    QList<PluginEventField> fields;
    addPath(fields, "old_path", oldPath);
    addPath(fields, "new_path", newPath);
    fields << numberField("is_dir", PluginEventField::Bool, isDir);
    dispatch("path.renamed", fields);
}

void LuaEngine::pathRemoved(const QString &path, bool isDir) {
    QList<PluginEventField> fields;
    addPath(fields, "path", path);
    fields << numberField("is_dir", PluginEventField::Bool, isDir);
    dispatch("path.removed", fields);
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
    lua_pushcfunction(L, &LuaEngine::luaEventsOn);
    lua_setfield(L, -2, "on");
    lua_setfield(L, -2, "events");

    const luaL_Reg editorFunctions[] = {
        {"active", &LuaEngine::luaEditorActive},
        {"list", &LuaEngine::luaEditorList},
        {"get", &LuaEngine::luaEditorGet},
        {"open", &LuaEngine::luaEditorOpen},
        {nullptr, nullptr},
    };
    luaL_newlib(L, editorFunctions);
    lua_setfield(L, -2, "editor");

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

    const luaL_Reg bufferMethods[] = {
        {"text", &LuaEngine::luaBufferText},
        {"line", &LuaEngine::luaBufferLine},
        {"line_count", &LuaEngine::luaBufferLineCount},
        {"set_text", &LuaEngine::luaBufferSetText},
        {"insert", &LuaEngine::luaBufferInsert},
        {"replace", &LuaEngine::luaBufferReplace},
        {"delete", &LuaEngine::luaBufferDelete},
        {"edit", &LuaEngine::luaBufferEdit},
        {"cursor", &LuaEngine::luaBufferCursor},
        {"set_cursor", &LuaEngine::luaBufferSetCursor},
        {"selection", &LuaEngine::luaBufferSelection},
        {"selected_text", &LuaEngine::luaBufferSelectedText},
        {"select", &LuaEngine::luaBufferSelect},
        {"save", &LuaEngine::luaBufferSave},
        {"activate", &LuaEngine::luaBufferActivate},
        {"is_valid", &LuaEngine::luaBufferIsValid},
        {nullptr, nullptr},
    };
    luaL_newmetatable(L, kBufferMeta);
    luaL_newlib(L, bufferMethods);
    lua_pushcclosure(L, &LuaEngine::luaBufferIndex, 1);
    lua_setfield(L, -2, "__index");
    lua_pushcfunction(L, &bufferNewIndex);
    lua_setfield(L, -2, "__newindex");
    lua_pushcfunction(L, &bufferToString);
    lua_setfield(L, -2, "__tostring");
    lua_pushboolean(L, 0);
    lua_setfield(L, -2, "__metatable");
    lua_pop(L, 1);

    lua_newtable(L);
    lua_newtable(L);
    lua_pushstring(L, "v");
    lua_setfield(L, -2, "__mode");
    lua_setmetatable(L, -2);
    lua_setfield(L, LUA_REGISTRYINDEX, kBufferCache);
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
    } else if (reg->kind == kRegistrationEvent) {
        for (qsizetype i = 0; i < p->subscriptions.size(); ++i) {
            if (p->subscriptions[i].handle != reg->handle)
                continue;
            luaL_unref(L, LUA_REGISTRYINDEX, p->subscriptions[i].ref);
            p->subscriptions.removeAt(i);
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
int LuaEngine::luaEventsOn(lua_State *L) {
    Plugin *p = pluginOf(L);
    const char *name = luaL_checkstring(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    const int event = eventIndex(name);
    if (event < 0)
        return luaL_error(L, "events.on: неизвестное событие %s", name);
    lua_settop(L, 2);

    auto *reg = static_cast<Registration *>(lua_newuserdatauv(L, sizeof(Registration), 0));
    reg->kind = kRegistrationEvent;
    reg->handle = p->nextHandle++;
    luaL_setmetatable(L, kRegistrationMeta);

    lua_pushvalue(L, 2);
    const int ref = luaL_ref(L, LUA_REGISTRYINDEX);
    PluginSubscription s;
    s.event = event;
    s.ref = ref;
    s.handle = reg->handle;
    p->subscriptions.append(s);
    return 1;
}

EditorWidget *LuaEngine::checkBuffer(lua_State *L, int idx) {
    const auto *ref = static_cast<const BufferRef *>(luaL_checkudata(L, idx, kBufferMeta));
    EditorWidget *editor = pluginOf(L)->engine->editorById(ref->id);
    if (!editor)
        luaL_error(L, "вкладка %d закрыта", ref->id);
    return editor;
}

int LuaEngine::luaEditorActive(lua_State *L) {
    LuaEngine *engine = pluginOf(L)->engine;
    EditorWidget *editor = engine->m_tabs ? engine->m_tabs->currentEditor() : nullptr;
    if (editor)
        pushBuffer(L, editor->id());
    else
        lua_pushnil(L);
    return 1;
}

int LuaEngine::luaEditorList(lua_State *L) {
    LuaEngine *engine = pluginOf(L)->engine;
    lua_newtable(L);
    if (!engine->m_tabs)
        return 1;
    EditorTabs *tabs = engine->m_tabs;
    lua_Integer n = 0;
    for (int i = 0; i < tabs->count(); ++i) {
        auto *editor = qobject_cast<EditorWidget *>(tabs->widget(i));
        if (!editor)
            continue;
        pushBuffer(L, editor->id());
        lua_rawseti(L, -2, ++n);
    }
    return 1;
}

int LuaEngine::luaEditorGet(lua_State *L) {
    const lua_Integer id = luaL_checkinteger(L, 1);
    EditorWidget *editor = (id > 0 && id <= INT_MAX) ? pluginOf(L)->engine->editorById(int(id)) : nullptr;
    if (editor)
        pushBuffer(L, editor->id());
    else
        lua_pushnil(L);
    return 1;
}

int LuaEngine::luaEditorOpen(lua_State *L) {
    std::size_t len = 0;
    const char *path = luaL_checklstring(L, 1, &len);
    LuaEngine *engine = pluginOf(L)->engine;
    enum class Result { Ok, NoProject, Outside, Failed } result = Result::Failed;
    char reason[1024] = {};
    int id = 0;
    {
        const QString root = engine->m_projectRoot;
        QString target = QString::fromUtf8(path, qsizetype(len));
        QString error;
        if (root.isEmpty() || !engine->m_tabs) {
            result = Result::NoProject;
        } else {
            if (QDir::isRelativePath(target))
                target = QDir(root).filePath(target);
            const QString absolute = QDir::cleanPath(QFileInfo(target).absoluteFilePath());
            const QString canonical = QFileInfo(absolute).canonicalFilePath();
            const QString canonicalRoot = QFileInfo(root).canonicalFilePath();
            if (!insideRoot(absolute, root)) {
                result = Result::Outside;
            } else if (canonical.isEmpty()) {
                error = "нет файла " + absolute;
            } else if (canonicalRoot.isEmpty() || !insideRoot(canonical, canonicalRoot)) {
                result = Result::Outside;
            } else if (QFileInfo(canonical).isDir()) {
                error = "это папка: " + absolute;
            } else if (EditorWidget *editor = engine->m_tabs->openEditor(canonical, error)) {
                id = editor->id();
                result = Result::Ok;
            }
        }
        const QByteArray utf8 = error.toUtf8();
        std::snprintf(reason, sizeof reason, "%s", utf8.constData());
    }
    if (result == Result::NoProject)
        return luaL_error(L, "editor.open: нет открытого проекта");
    if (result == Result::Outside)
        return luaL_error(L, "editor.open: путь вне проекта: %s", path);
    if (result == Result::Ok && pluginOf(L)->engine->editorById(id)) {
        pushBuffer(L, id);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, reason[0] ? reason : "не удалось открыть файл");
    return 2;
}

int LuaEngine::luaBufferIndex(lua_State *L) {
    const auto *ref = static_cast<const BufferRef *>(luaL_checkudata(L, 1, kBufferMeta));
    const char *key = luaL_checkstring(L, 2);
    lua_pushvalue(L, 2);
    lua_rawget(L, lua_upvalueindex(1));
    if (!lua_isnil(L, -1))
        return 1;
    lua_pop(L, 1);
    if (std::strcmp(key, "id") == 0) {
        lua_pushinteger(L, ref->id);
        return 1;
    }
    const bool isPath = std::strcmp(key, "path") == 0;
    const bool isDirty = std::strcmp(key, "dirty") == 0;
    const bool isEol = std::strcmp(key, "eol") == 0;
    if (!isPath && !isDirty && !isEol) {
        lua_pushnil(L);
        return 1;
    }
    EditorWidget *editor = checkBuffer(L, 1);
    if (isDirty) {
        lua_pushboolean(L, editor->document()->isModified());
        return 1;
    }
    if (isEol) {
        lua_pushstring(L, editor->isCrlf() ? "\r\n" : "\n");
        return 1;
    }
    int status = LUA_OK;
    bool empty = true;
    {
        const QString filePath = editor->filePath();
        empty = filePath.isEmpty();
        if (!empty)
            status = pushBytes(L, filePath.toUtf8());
    }
    if (status != LUA_OK)
        return lua_error(L);
    if (empty)
        lua_pushnil(L);
    return 1;
}

int LuaEngine::luaBufferText(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    int status;
    {
        status = pushBytes(L, editor->plainText().toUtf8());
    }
    if (status != LUA_OK)
        return lua_error(L);
    return 1;
}

int LuaEngine::luaBufferLine(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    const lua_Integer n = luaL_checkinteger(L, 2);
    const int count = editor->document()->blockCount();
    if (n < 1 || n > count)
        return luaL_error(L, "line: строки %I нет, всего строк %d", n, count);
    int status;
    {
        status = pushBytes(L, editor->document()->findBlockByNumber(int(n - 1)).text().toUtf8());
    }
    if (status != LUA_OK)
        return lua_error(L);
    return 1;
}

int LuaEngine::luaBufferLineCount(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    lua_pushinteger(L, editor->document()->blockCount());
    return 1;
}

int LuaEngine::luaBufferSetText(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    std::size_t len = 0;
    const char *s = luaL_checklstring(L, 2, &len);
    {
        const QString text = normalizeText(s, len);
        QTextCursor cursor(editor->document());
        cursor.beginEditBlock();
        cursor.select(QTextCursor::Document);
        cursor.insertText(text);
        cursor.endEditBlock();
    }
    return 0;
}

int LuaEngine::replaceRange(lua_State *L, EditorWidget *editor, int first, bool hasEnd, int textIndex,
                            const char *name) {
    const lua_Integer l1 = luaL_checkinteger(L, first);
    const lua_Integer c1 = luaL_checkinteger(L, first + 1);
    const lua_Integer l2 = hasEnd ? luaL_checkinteger(L, first + 2) : l1;
    const lua_Integer c2 = hasEnd ? luaL_checkinteger(L, first + 3) : c1;
    std::size_t len = 0;
    const char *s = textIndex ? luaL_checklstring(L, textIndex, &len) : "";
    int from = 0;
    int to = 0;
    bool fromOk;
    bool toOk;
    {
        QTextDocument *doc = editor->document();
        fromOk = resolvePosition(doc, l1, c1, from);
        toOk = resolvePosition(doc, l2, c2, to);
    }
    if (!fromOk)
        return luaL_error(L, "%s: позиция %I:%I вне текста", name, l1, c1);
    if (!toOk)
        return luaL_error(L, "%s: позиция %I:%I вне текста", name, l2, c2);
    if (to < from)
        return luaL_error(L, "%s: конец диапазона %I:%I раньше начала %I:%I", name, l2, c2, l1, c1);
    {
        const QString text = normalizeText(s, len);
        QTextCursor cursor(editor->document());
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        cursor.insertText(text);
    }
    return 0;
}

int LuaEngine::luaBufferInsert(lua_State *L) {
    return replaceRange(L, checkBuffer(L, 1), 2, false, 4, "insert");
}

int LuaEngine::luaBufferReplace(lua_State *L) {
    return replaceRange(L, checkBuffer(L, 1), 2, true, 6, "replace");
}

int LuaEngine::luaBufferDelete(lua_State *L) {
    return replaceRange(L, checkBuffer(L, 1), 2, true, 0, "delete");
}

int LuaEngine::luaBufferEdit(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    luaL_checktype(L, 2, LUA_TFUNCTION);
    lua_settop(L, 2);
    lua_pushcfunction(L, &traceback);
    lua_insert(L, 2);
    int status;
    {
        QTextCursor cursor(editor->document());
        cursor.beginEditBlock();
        status = lua_pcall(L, 0, 0, 2);
        cursor.endEditBlock();
    }
    if (status != LUA_OK)
        return lua_error(L);
    return 0;
}

int LuaEngine::luaBufferCursor(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    lua_Integer line = 1;
    lua_Integer col = 1;
    {
        positionOf(editor->document(), editor->textCursor().position(), line, col);
    }
    lua_pushinteger(L, line);
    lua_pushinteger(L, col);
    return 2;
}

int LuaEngine::luaBufferSetCursor(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    const lua_Integer line = luaL_checkinteger(L, 2);
    const lua_Integer col = luaL_checkinteger(L, 3);
    int pos = 0;
    bool ok;
    {
        ok = resolvePosition(editor->document(), line, col, pos);
    }
    if (!ok)
        return luaL_error(L, "set_cursor: позиция %I:%I вне текста", line, col);
    {
        QTextCursor cursor = editor->textCursor();
        cursor.setPosition(pos);
        editor->setTextCursor(cursor);
        editor->ensureCursorVisible();
    }
    return 0;
}

int LuaEngine::luaBufferSelection(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    bool has;
    lua_Integer l1 = 0, c1 = 0, l2 = 0, c2 = 0;
    {
        const QTextCursor cursor = editor->textCursor();
        has = cursor.hasSelection();
        if (has) {
            positionOf(editor->document(), cursor.selectionStart(), l1, c1);
            positionOf(editor->document(), cursor.selectionEnd(), l2, c2);
        }
    }
    if (!has) {
        lua_pushnil(L);
        return 1;
    }
    lua_pushinteger(L, l1);
    lua_pushinteger(L, c1);
    lua_pushinteger(L, l2);
    lua_pushinteger(L, c2);
    return 4;
}

int LuaEngine::luaBufferSelectedText(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    bool has;
    int status = LUA_OK;
    {
        const QTextCursor cursor = editor->textCursor();
        has = cursor.hasSelection();
        if (has) {
            QString text = cursor.selectedText();
            text.replace(QChar::ParagraphSeparator, QLatin1Char('\n'));
            status = pushBytes(L, text.toUtf8());
        }
    }
    if (status != LUA_OK)
        return lua_error(L);
    if (!has)
        lua_pushnil(L);
    return 1;
}

int LuaEngine::luaBufferSelect(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    const lua_Integer l1 = luaL_checkinteger(L, 2);
    const lua_Integer c1 = luaL_checkinteger(L, 3);
    const lua_Integer l2 = luaL_checkinteger(L, 4);
    const lua_Integer c2 = luaL_checkinteger(L, 5);
    int from = 0;
    int to = 0;
    bool fromOk;
    bool toOk;
    {
        fromOk = resolvePosition(editor->document(), l1, c1, from);
        toOk = resolvePosition(editor->document(), l2, c2, to);
    }
    if (!fromOk)
        return luaL_error(L, "select: позиция %I:%I вне текста", l1, c1);
    if (!toOk)
        return luaL_error(L, "select: позиция %I:%I вне текста", l2, c2);
    if (to < from)
        return luaL_error(L, "select: конец диапазона %I:%I раньше начала %I:%I", l2, c2, l1, c1);
    {
        QTextCursor cursor = editor->textCursor();
        cursor.setPosition(from);
        cursor.setPosition(to, QTextCursor::KeepAnchor);
        editor->setTextCursor(cursor);
        editor->ensureCursorVisible();
    }
    return 0;
}

int LuaEngine::luaBufferSave(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    EditorTabs *tabs = pluginOf(L)->engine->m_tabs;
    bool ok = false;
    char reason[1024] = {};
    {
        QString error;
        ok = tabs && tabs->saveBuffer(editor, error);
        const QByteArray utf8 = error.toUtf8();
        std::snprintf(reason, sizeof reason, "%s", utf8.constData());
    }
    if (ok) {
        lua_pushboolean(L, 1);
        return 1;
    }
    lua_pushnil(L);
    lua_pushstring(L, reason[0] ? reason : "не удалось сохранить");
    return 2;
}

int LuaEngine::luaBufferActivate(lua_State *L) {
    EditorWidget *editor = checkBuffer(L, 1);
    if (EditorTabs *tabs = pluginOf(L)->engine->m_tabs)
        tabs->setCurrentWidget(editor);
    return 0;
}

int LuaEngine::luaBufferIsValid(lua_State *L) {
    const auto *ref = static_cast<const BufferRef *>(luaL_checkudata(L, 1, kBufferMeta));
    lua_pushboolean(L, pluginOf(L)->engine->editorById(ref->id) != nullptr);
    return 1;
}
