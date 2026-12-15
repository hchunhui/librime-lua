#include "lua.h"
#include "lua_templates.h"

namespace LuaImpl {
  int wrap_common(lua_State *L, int (*cfunc)(lua_State *)) {
    alignas(C_State) char room[sizeof(C_State)];
    C_State *C = new (&room) C_State();
    lua_pushcfunction(L, cfunc);
    lua_insert(L, 1);
    lua_pushlightuserdata(L, (void *) C);
    lua_insert(L, 2);
    int status = lua_pcall(L, lua_gettop(L) - 1, LUA_MULTRET, 0);
    if (status != LUA_OK) {
      C->~C_State();
      lua_error(L);
      abort(); // unreachable
    }
    C->~C_State();
    return lua_gettop(L);
  }

  // Pushes the metatable field `key` of the value at `i`. Returns false when
  // the metatable or the field is absent, pushing nothing.
  static bool push_metafield(lua_State *L, int i, const void *key) {
    if (!lua_getmetatable(L, i))
      return false;
    lua_rawgetp(L, -1, key);
    lua_remove(L, -2);
    if (!lua_isnil(L, -1))
      return true;
    lua_pop(L, 1);
    return false;
  }

  static int index(lua_State *L) {
    if (push_metafield(L, 1, &kMethodsKey)) {
      lua_pushvalue(L, 2);
      lua_rawget(L, -2);
      if (!lua_isnil(L, -1))
        return 1;
      lua_pop(L, 2);  // value, methods
    }

    if (push_metafield(L, 1, &kVarsGetKey)) {
      lua_pushvalue(L, 2);
      lua_rawget(L, -2);
      if (!lua_isnil(L, -1)) {
        auto f = lua_tocfunction(L, -1);
        lua_pop(L, 1);
        if (f) {
          lua_remove(L, 2);
          return f(L);
        }
      }
      lua_pop(L, 1);  // getters
    }
    return 0;
  }

  static int newindex(lua_State *L) {
    if (push_metafield(L, 1, &kVarsSetKey)) {
      lua_pushvalue(L, 2);
      lua_rawget(L, -2);
      if (!lua_isnil(L, -1)) {
        auto f = lua_tocfunction(L, -1);
        lua_pop(L, 1);
        if (f) {
          lua_remove(L, 2);
          return f(L);
        }
      }
      lua_pop(L, 1);  // setters
    }
    return 0;
  }

  namespace SetReg {
    static int raw_make(lua_State *L) {
      if (lua_gettop(L) != 1 || lua_type(L, 1) != LUA_TTABLE)
        return 0;
      int n = lua_rawlen(L, 1);
      lua_createtable(L, n, 0);
      for (int i = 1; i <= n; i++) {
        lua_rawgeti(L, 1, i);
        LuaType<bool>::pushdata(L, true);
        lua_rawset(L, -3);
      }
      luaL_setmetatable(L, "__set");
      return 1;
    }

    static int raw_union(lua_State *L) {
      int n = lua_gettop(L);
      for (int i = 1; i <= n; i++)
        if (lua_type(L, i) != LUA_TTABLE)
          return 0;
      lua_createtable(L, 0, 0);
      for (int i = 1; i <= n; i++) {
        lua_pushnil(L);
        while (lua_next(L, i) != 0) {
          lua_pushvalue(L, -2);
          LuaType<bool>::pushdata(L, true);
          lua_rawset(L, -5);
          lua_pop(L, 1);
        }
      }
      luaL_setmetatable(L, "__set");
      return 1;
    }

    static int raw_inter(lua_State *L) {
      int n = lua_gettop(L);
      for (int i = 1; i <= n; i++)
        if (lua_type(L, i) != LUA_TTABLE)
          return 0;
      lua_createtable(L, 0, 0);
      if (n > 0) {
        lua_pushnil(L);
        while (lua_next(L, 1) != 0) {
          bool b = true;
          for (int i = 2; b && i <= n; i++) {
            lua_pushvalue(L, -2);
            lua_rawget(L, i);
            b = (lua_type(L, -1) != LUA_TNIL);
            lua_pop(L, 1);
          }
          if (b) {
            lua_pushvalue(L, -2);
            LuaType<bool>::pushdata(L, true);
            lua_rawset(L, -5);
          }
          lua_pop(L, 1);
        }
      }
      luaL_setmetatable(L, "__set");
      return 1;
    }

    static int raw_diff(lua_State *L) {
      int n = lua_gettop(L);
      for (int i = 1; i <= n; i++)
        if (lua_type(L, i) != LUA_TTABLE)
          return 0;
      lua_createtable(L, 0, 0);
      if (n > 0) {
        lua_pushnil(L);
        while (lua_next(L, 1) != 0) {
          bool b = true;
          for (int i = 2; b && i <= n; i++) {
            lua_pushvalue(L, -2);
            lua_rawget(L, i);
            b = (lua_type(L, -1) == LUA_TNIL);
            lua_pop(L, 1);
          }
          if (b) {
            lua_pushvalue(L, -2);
            LuaType<bool>::pushdata(L, true);
            lua_rawset(L, -5);
          }
          lua_pop(L, 1);
        }
      }
      luaL_setmetatable(L, "__set");
      return 1;
    }

    static int raw_empty(lua_State *L) {
      if (lua_gettop(L) != 1)
        return 0;

      lua_pushnil(L);
      if (lua_next(L, 1) == 0) {
        LuaType<bool>::pushdata(L, true);
      } else {
        lua_pop(L, 2);
        LuaType<bool>::pushdata(L, false);
      }
      return 1;
    }

    static const luaL_Reg methods[] = {
      { "empty", raw_empty },
      { NULL, NULL },
    };

    static const luaL_Reg mt[] = {
      { "__index", index },
      { "__add", raw_union },
      { "__sub", raw_diff },
      { "__mul", raw_inter },
      { NULL, NULL },
    };
  }

  void export_set(lua_State *L) {
    lua_register(L, "Set", SetReg::raw_make);

    luaL_newmetatable(L, "__set");
    luaL_setfuncs(L, SetReg::mt, 0);
    lua_createtable(L, 0, 0);
    luaL_setfuncs(L, SetReg::methods, 0);
    lua_setfield(L, -2, "methods");
    lua_pop(L, 1);
  }

  static int yield(lua_State *L) {
    return lua_yield(L, lua_gettop(L));
  }

  static const char makeclosurekey = 'k';
  static const char luakey = 'k';

  static int pmain(lua_State *L) {
    luaL_openlibs(L);
    xluaopen_utf8(L);
    lua_register(L, "yield", yield);
    export_set(L);

    lua_pushlightuserdata(L, (void *)&makeclosurekey);
    luaL_dostring(L, "table.unpack = table.unpack or unpack\n"
                  "return function (f, ...)\n"
                  "local args = {...}\n"
                  "return (function () return f(table.unpack(args)) end)\n"
                  "end\n");
    lua_settable(L, LUA_REGISTRYINDEX);

    return 0;
  }
}

Lua::Lua() {
  L_ = luaL_newstate();
  if (L_) {
    lua_pushlightuserdata(L_, (void *)&LuaImpl::luakey);
    lua_pushlightuserdata(L_, (void *)this);
    lua_settable(L_, LUA_REGISTRYINDEX);

    lua_pushcfunction(L_, &LuaImpl::pmain);
    lua_call(L_, 0, 0);
  }
}

Lua::~Lua() {
  closing_ = true;   // lua_close 内部会跑 GC；此后禁止任何重入的 GC 调用
  lua_close(L_);
}

Lua *Lua::from_state(lua_State *L) {
  Lua *lua;
  lua_pushlightuserdata(L, (void *)&LuaImpl::luakey);
  lua_gettable(L, LUA_REGISTRYINDEX);
  lua = (Lua *) lua_touserdata(L, -1);
  lua_pop(L, 1);
  return lua;
}

void Lua::to_state(std::function<void (lua_State *)> f) {
  f(L_);
}

std::shared_ptr<LuaObj> Lua::newthreadx(lua_State *L, int nargs) {
  lua_State *C = lua_newthread(L_);
  auto o = LuaObj::todata(L_, -1);
  lua_pop(L_, 1);

  lua_pushlightuserdata(C, (void *)&LuaImpl::makeclosurekey);
  lua_gettable(C, LUA_REGISTRYINDEX);
  lua_xmove(L, C, nargs);
  lua_call(C, nargs, 1);

  return o;
}

std::shared_ptr<LuaObj> Lua::getglobal(const std::string &v) {
  lua_getglobal(L_, v.c_str());
  auto o = LuaObj::todata(L_, -1);
  lua_pop(L_, 1);
  return o;
}

int Lua::gc_step_kb(int kb) {
  // 关闭 Lua 状态时 GC 已由 lua_close 驱动，重入会让某些版本的 GC 活锁。
  if (closing_) {
    return 0;
  }
#if LUA_VERSION_NUM >= 505
  // Lua 5.5 reads a size_t in bytes; earlier versions read an int in KiB.
  return lua_gc(L_, LUA_GCSTEP,
                kb > 0 ? static_cast<size_t>(kb) * 1024 : size_t{0});
#else
  return lua_gc(L_, LUA_GCSTEP, kb);
#endif
}

// Keep the Lua heap near its live-set estimate by driving bounded incremental
// steps at safe points instead of collecting on object destruction.
void Lua::gc_tick() {
  if (closing_) {
    return;
  }
  const int heap_kb = lua_gc(L_, LUA_GCCOUNT, 0);
  if (heap_kb <= 0) {
    return;
  }
  if (gc_live_kb_ == 0) {
    gc_live_kb_ = heap_kb;
    return;
  }
  // Safety valve for scripts that pin a large amount of data: the pacer only
  // bounds garbage, so a runaway live set would otherwise grow without limit.
  constexpr long kHardLimitPercent = 400;
  if (heap_kb > gc_live_kb_ * kHardLimitPercent / 100) {
    lua_gc(L_, LUA_GCCOLLECT, 0);
    const int live_kb = lua_gc(L_, LUA_GCCOUNT, 0);
    if (live_kb > 0) {
      gc_live_kb_ = live_kb;
    }
    return;
  }

  constexpr long kTargetPercent = 200;
  constexpr long kSlackKb = 32;
  constexpr int kStepKb = 4;
  if (heap_kb <= gc_live_kb_ * kTargetPercent / 100 + kSlackKb) {
    return;
  }
  if (gc_step_kb(kStepKb) == 1) {
    const int live_kb = lua_gc(L_, LUA_GCCOUNT, 0);
    if (live_kb > 0) {
      gc_live_kb_ = live_kb;
    }
  }
}

LuaObj::LuaObj(lua_State *L, int i) : L_(L) {
  lua_pushvalue(L, i);
  id_ = luaL_ref(L, LUA_REGISTRYINDEX);
}

LuaObj::~LuaObj() {
  luaL_unref(L_, LUA_REGISTRYINDEX, id_);
}

void LuaObj::pushdata(lua_State *L, std::shared_ptr<LuaObj> &o) {
  lua_rawgeti(L, LUA_REGISTRYINDEX, o->id_);
}

std::shared_ptr<LuaObj> LuaObj::todata(lua_State *L, int i) {
  return std::shared_ptr<LuaObj>(new LuaObj(L, i));
}

void lua_export_type(lua_State *L,
                     const LuaTypeInfo *type, lua_CFunction gc,
                     const luaL_Reg *funcs, const luaL_Reg *methods,
                     const luaL_Reg *vars_get, const luaL_Reg *vars_set) {
  for (int i = 0; funcs[i].name; i++) {
    lua_register(L, funcs[i].name, funcs[i].func);
  }

  luaL_newmetatable(L, type->name());
  lua_pushlightuserdata(L, (void *) type);
  lua_rawsetp(L, -2, &LuaImpl::kTypeFieldKey);
  if (gc) {
    lua_pushcfunction(L, gc);
    lua_setfield(L, -2, "__gc");
  }
  lua_createtable(L, 0, 0);
  luaL_setfuncs(L, methods, 0);
  lua_rawsetp(L, -2, &LuaImpl::kMethodsKey);
  lua_createtable(L, 0, 0);
  luaL_setfuncs(L, vars_get, 0);
  lua_rawsetp(L, -2, &LuaImpl::kVarsGetKey);
  lua_createtable(L, 0, 0);
  luaL_setfuncs(L, vars_set, 0);
  lua_rawsetp(L, -2, &LuaImpl::kVarsSetKey);
  lua_pushcfunction(L, LuaImpl::index);
  lua_setfield(L, -2, "__index");
  lua_pushcfunction(L, LuaImpl::newindex);
  lua_setfield(L, -2, "__newindex");
  LuaImpl::register_metatable(L, type);
  lua_pop(L, 1);
}
