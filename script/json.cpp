#include "script/json.h"
#include "lua.h"
#include "lualib.h"
#include <cmath>
#include <cstdio>

namespace gk::script {

void push_json(lua_State* L, const nlohmann::json& j, int depth) {
    if (depth > kJsonDepth || !lua_checkstack(L, 3)) { lua_pushnil(L); return; }
    switch (j.type()) {
    case nlohmann::json::value_t::object: {
        lua_createtable(L, 0, (int)j.size());
        for (const auto& [k, v] : j.items()) {
            if (v.is_null()) continue;
            push_json(L, v, depth + 1);
            lua_setfield(L, -2, k.c_str());
        }
        return;
    }
    case nlohmann::json::value_t::array: {
        lua_createtable(L, (int)j.size(), 0);
        int i = 0;
        for (const auto& v : j) {
            push_json(L, v, depth + 1);
            lua_rawseti(L, -2, ++i);
        }
        return;
    }
    case nlohmann::json::value_t::string: {
        const std::string& s = j.get_ref<const std::string&>();
        lua_pushlstring(L, s.data(), s.size());
        return;
    }
    case nlohmann::json::value_t::boolean: lua_pushboolean(L, j.get<bool>()); return;
    case nlohmann::json::value_t::number_integer: lua_pushnumber(L, (double)j.get<int64_t>()); return;
    case nlohmann::json::value_t::number_unsigned: lua_pushnumber(L, (double)j.get<uint64_t>()); return;
    case nlohmann::json::value_t::number_float: lua_pushnumber(L, j.get<double>()); return;
    default: lua_pushnil(L); return;
    }
}

namespace {
// A number as JSON: integral values as integers, so 3 stays 3.
nlohmann::json number(double d) {
    if (d == std::floor(d) && std::fabs(d) < 9.007199254740992e15) return (int64_t)d;
    return d;
}
} // namespace

bool to_json(lua_State* L, int idx, nlohmann::json& out, std::string& error, int depth) {
    if (depth > kJsonDepth) { error = "nested too deep for JSON (a table inside itself?)"; return false; }
    if (idx < 0 && idx > LUA_REGISTRYINDEX) idx = lua_gettop(L) + idx + 1;
    switch (lua_type(L, idx)) {
    case LUA_TNIL: out = nullptr; return true;
    case LUA_TBOOLEAN: out = lua_toboolean(L, idx) != 0; return true;
    case LUA_TNUMBER: {
        const double d = lua_tonumber(L, idx);
        if (!std::isfinite(d)) { error = "NaN and infinity have no JSON"; return false; }
        out = number(d);
        return true;
    }
    case LUA_TSTRING: {
        size_t n = 0;
        const char* s = lua_tolstring(L, idx, &n);
        out = std::string(s, n);
        return true;
    }
    case LUA_TTABLE: {
        if (!lua_checkstack(L, 4)) { error = "out of stack"; return false; }
        // Count the keys and see whether they are exactly 1..n.
        const int n = lua_objlen(L, idx);
        int keys = 0;
        bool only_numbers = true;
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            ++keys;
            if (lua_type(L, -2) != LUA_TNUMBER) only_numbers = false;
            lua_pop(L, 1);
        }
        if (keys > 0 && keys == n && only_numbers) {
            out = nlohmann::json::array();
            for (int i = 1; i <= n; ++i) {
                lua_rawgeti(L, idx, i);
                nlohmann::json v;
                const bool ok = to_json(L, -1, v, error, depth + 1);
                lua_pop(L, 1);
                if (!ok) return false;
                out.push_back(std::move(v));
            }
            return true;
        }
        out = nlohmann::json::object();
        lua_pushnil(L);
        while (lua_next(L, idx)) {
            std::string key;
            if (lua_type(L, -2) == LUA_TSTRING) {
                size_t kn = 0;
                const char* k = lua_tolstring(L, -2, &kn);
                key.assign(k, kn);
            } else if (lua_type(L, -2) == LUA_TNUMBER) {
                char buf[32];
                const double d = lua_tonumber(L, -2);
                if (d == std::floor(d) && std::fabs(d) < 1e15) snprintf(buf, sizeof buf, "%lld", (long long)d);
                else snprintf(buf, sizeof buf, "%.17g", d);
                key = buf;
            } else {
                lua_pop(L, 2);
                error = std::string("a ") + luaL_typename(L, -2) + " can't be a JSON key";
                return false;
            }
            nlohmann::json v;
            if (!to_json(L, -1, v, error, depth + 1)) { lua_pop(L, 2); return false; }
            out[key] = std::move(v);
            lua_pop(L, 1);
        }
        return true;
    }
    default:
        error = std::string("a ") + luaL_typename(L, idx) + " has no JSON";
        return false;
    }
}

} // namespace gk::script
