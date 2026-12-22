/* host_lua.c —— **lua 桥**（单独一个 .so：由生成的胶水 include 进来）
 *
 * **为什么单独一个 .so**（而别的那几个宿主共用一份 shim）：
 *
 *   lua 的 C API 符号（lua_*）在宿主进程里 **dlsym 不到** —— 发行版给的 lua
 *   常常是静态链进可执行文件的，符号既不在导出表里、也不在全局作用域里。
 *   而扩展的常规做法就是**留着未定义符号**，由宿主（lua 自己）来解析。
 *
 *   ⇒ 这份 .so 里带着 lua_* 的未定义符号，**只会被 lua 加载** ——
 *   这正是所有 lua 扩展的样子。（多宿主那份 .so 里**不能**有 lua 段：
 *   Linux 上未定义符号是致命的，会把 bash / zsh / sqlite 一起打死。）
 *
 * **不要 include lua.h**（与 python 段同一个道理）：
 *   1. 头文件里的东西是**按平台生成的**（Debian 的 luaconf.h 会 include
 *      一个 multiarch 头 —— 交叉编到 macOS/Windows 时会把容器的 glibc 头拖进来，
 *      直接编不过）；
 *   2. luaL_* 宏带**版本检查**（luaL_checkversion_）⇒「一份 .so 通吃五档」不成立
 *      （实测：5.4 编的 .so 载进 5.3 会被拒：
 *      "version mismatch: app. needs 504.0, Lua core provides 503.0"）。
 *
 *   ⇒ 只**自己声明**用到的几个 lua_*（下面这 8 个在 5.1 到 5.5 上签名一致）：
 *      lua_createtable / lua_pushcclosure / lua_setfield / lua_tolstring /
 *      lua_pushlstring / lua_pushnil / lua_gettop
 *   不带任何版本检查 ⇒ **一份 .so 通吃五档**，也不需要任何 lua 头文件
 *   ⇒ 交叉编到哪个平台都行。
 */
#ifndef XPKG_CAP_STR
#error "这个文件只能被生成的胶水 include（胶水先定义 XPKG_CAP_*）"
#endif

#ifndef NO_LUA

#include "xpkg_runtime.h"

/* —— lua 的 C API：自己声明（不 include lua.h）—— */
typedef struct lua_State lua_State;
typedef int (*lua_CFunction)(lua_State *L);

extern void lua_createtable(lua_State *L, int narray, int nrec);
extern void lua_pushcclosure(lua_State *L, lua_CFunction fn, int n);
extern void lua_setfield(lua_State *L, int idx, const char *k);
extern const char *lua_tolstring(lua_State *L, int idx, size_t *len);
extern void lua_pushlstring(lua_State *L, const char *s, size_t len);
extern void lua_pushnil(lua_State *L);
extern int lua_gettop(lua_State *L);

/* 推一个 C 字符串（只用 lua_pushlstring —— 那是所有档位都有的真函数） */
static void lua_pushcstr(lua_State *L, const char *s) {
    lua_pushlstring(L, s ? s : "", s ? strlen(s) : 0);
}

#define X(name, in_shape, out_shape)                                                  \
    static int XPKG_CAT(lua_, name)(lua_State *L) {                                   \
        size_t len = 0;                                                               \
        const char *text = lua_tolstring(L, 1, &len);                                 \
        if (!text) {                                                                  \
            lua_pushnil(L);                                                            \
            lua_pushcstr(L, "要一个字符串参数");                             \
            return 2;                                                                 \
        }                                                                             \
        if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) {               \
            lua_pushnil(L);                                                            \
            lua_pushcstr(L, "core 载入失败");                               \
            return 2;                                                                 \
        }                                                                             \
        /* 参数（abi 2）：栈上第 2.. 个是文本参数 */                                    \
        const xpkg_slot *sl = xpkg_rt_slot(#name);                                    \
        uint32_t need = sl ? sl->param_count : 0;                                     \
        xpkg_arg args[XPKG_MAX_ARGS];                                                 \
        uint32_t argc2 = 0;                                                           \
        for (uint32_t i = 0; i < need && i < XPKG_MAX_ARGS; i++) {                     \
            size_t plen = 0;                                                          \
            const char *pv = lua_tolstring(L, (int)(i + 2), &plen);                   \
            args[argc2].data = pv ? pv : "";                                          \
            args[argc2].len = pv ? plen : 0;                                          \
            args[argc2].shape = XPKG_SHAPE_TEXT;                                      \
            argc2++;                                                                  \
        }                                                                             \
        char *out = NULL;                                                             \
        size_t outlen = 0;                                                            \
        if (xpkg_rt_call(#name, args, argc2, text, len, &out, &outlen) != 0) {        \
            lua_pushnil(L);                                                            \
            lua_pushcstr(L, "调用失败");                                     \
            return 2;                                                                 \
        }                                                                             \
        lua_pushlstring(L, out ? out : "", outlen);                                   \
        xpkg_rt_free(out, outlen);                                                    \
        return 1;                                                                     \
    }
XPKG_SLOT_LIST(X)
#undef X

/** 模块入口 —— `require("resvg")` 走这里 */
XPKG_EXPORT int XPKG_CAT(luaopen_, XPKG_CAP_NAME)(lua_State *L) {
    lua_createtable(L, 0, 0);
#define X(name, in_shape, out_shape)                    \
    lua_pushcclosure(L, XPKG_CAT(lua_, name), 0);       \
    lua_setfield(L, -2, #name);
    XPKG_SLOT_LIST(X)
#undef X
    return 1;
}
#endif /* NO_LUA */
