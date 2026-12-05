//
// Created by sanek on 05/12/2026.
//

#pragma once
#include <QObject>
#include <QString>

struct lua_State;

class LuaEngine : public QObject {
    Q_OBJECT
public:
    explicit LuaEngine(QObject *parent = nullptr);
    ~LuaEngine() override;

    void loadPlugins(const QString &dir);

    signals:
        void message(const QString &text);

private:
    static int luaMessage(lua_State *L);

    lua_State *m_state = nullptr;
};