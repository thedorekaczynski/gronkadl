// script/json.h - Lua values to JSON and back: json.encode/json.decode for
// scripts, and what the store keeps.
//
// JSON to Lua: objects are tables with string keys, arrays are tables from
// 1, null is nil, numbers are Lua numbers. Lua to JSON: a table whose keys
// are exactly 1..n is an array, any other table an object (number keys
// become their decimal text); an empty table is an empty object. Functions,
// threads, userdata, NaN and infinities have no JSON, and nesting past 64
// levels (a cycle, usually) is refused.
#pragma once
#include "nlohmann/json.hpp"
#include <string>

struct lua_State;

namespace gk::script {

constexpr int kJsonDepth = 64;

// Pushes `j`. Never fails (past the depth, it pushes nil).
void push_json(lua_State* L, const nlohmann::json& j, int depth = 0);
// The value at `idx`; false with `error` when it has no JSON.
bool to_json(lua_State* L, int idx, nlohmann::json& out, std::string& error, int depth = 0);

} // namespace gk::script
