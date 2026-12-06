//
// Created by sanek on 05/12/2026.
//

#include "LuaEngine.h"

#include <QDir>
#include <QFile>
#include <QDebug>
#include <lua.hpp>

LuaEngine::LuaEngine(QObject *parent) : QObject(parent) {
    m_state = luaL_newstate();
    luaL_openlibs(m_state);

    lua_newtable(m_state);
    lua_pushlightuserdata(m_state, this);
    lua_pushcclosure(m_state, &LuaEngine::luaMessage, 1);
    lua_setfield(m_state, -2, "message");
    lua_setglobal(m_state, "ide");
}

LuaEngine::~LuaEngine() {
    lua_close(m_state);
}

int LuaEngine::luaMessage(lua_State *L) {
    auto *self = static_cast<LuaEngine *>(lua_touserdata(L, lua_upvalueindex(1)));
    emit self->message(QString::fromUtf8(luaL_checkstring(L, 1)));
    return 0;
}

void LuaEngine::loadPlugins(const QString &dir) {
    const QDir root(dir);
    const QStringList plugins = root.entryList(QDir::Dirs | QDir::NoDotAndDotDot);
    for (const QString &name : plugins) {
        QFile file(root.filePath(name + "/init.lua"));
        if (!file.open(QIODevice::ReadOnly))
            continue;
        const QByteArray code = file.readAll();
        const QByteArray chunk = "@" + file.fileName().toUtf8();
        if (luaL_loadbuffer(m_state, code.constData(), code.size(), chunk.constData()) != LUA_OK
            || lua_pcall(m_state, 0, 0, 0) != LUA_OK) {
            qWarning() << "plugin" << name << ":" << lua_tostring(m_state, -1);
            lua_pop(m_state, 1);
            }
    }
}