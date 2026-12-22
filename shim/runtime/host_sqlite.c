/* host_sqlite.c —— **SQLite 入口**（由生成的胶水 include 进来）
 *
 * 走 sqlite 的 api_routines 机制（sqlite3ext.h）—— 扩展**不链** libsqlite3。
 *
 * **返回类型按能力声明的形状给**：bytes → result_blob，text → result_text。
 * （resvg 的输出是 PNG 字节 —— 给 blob 才对，text 会把二进制塞进 TEXT 值。）
 */
#ifndef XPKG_CAP_STR
#error "这个文件只能被生成的胶水 include（胶水先定义 XPKG_CAP_*）"
#endif

#ifndef NO_SQLITE
#include "sqlite3ext.h"
SQLITE_EXTENSION_INIT1

#define X(name, in_shape, out_shape)                                                   \
    static void XPKG_CAT(sql_, name)(sqlite3_context *ctx, int argc,                  \
                                     sqlite3_value **argv) {                            \
        (void)argc;                                                                    \
        if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) {                 \
            sqlite3_result_error(ctx, "core 载入失败", -1);                             \
            return;                                                                     \
        }                                                                              \
        const unsigned char *in = sqlite3_value_text(argv[0]);                          \
        int n = sqlite3_value_bytes(argv[0]);                                           \
        /* 参数（abi 2）：argv[1..] 是文本参数 */                                       \
        const xpkg_slot *s = xpkg_rt_slot(#name);                                      \
        uint32_t need = s ? s->param_count : 0;                                        \
        xpkg_arg args[XPKG_MAX_ARGS];                                                  \
        uint32_t argc2 = 0;                                                            \
        for (int i = 1; i < argc && argc2 < need && argc2 < XPKG_MAX_ARGS; i++) {       \
            const unsigned char *p = sqlite3_value_text(argv[i]);                      \
            args[argc2].data = (const char *)p;                                        \
            args[argc2].len = p ? strlen((const char *)p) : 0;                         \
            args[argc2].shape = XPKG_SHAPE_TEXT;                                       \
            argc2++;                                                                   \
        }                                                                              \
        char *out = NULL;                                                              \
        size_t outlen = 0;                                                             \
        if (xpkg_rt_call(#name, args, argc2, (const char *)in, (size_t)n,               \
                         &out, &outlen) != 0) {                                        \
            sqlite3_result_error(ctx, "调用失败", -1);                                  \
            return;                                                                     \
        }                                                                              \
        if ((out_shape) == XPKG_SHAPE_BYTES)                                            \
            sqlite3_result_blob(ctx, out, (int)outlen, SQLITE_TRANSIENT);              \
        else                                                                            \
            sqlite3_result_text(ctx, (const char *)out, (int)outlen, SQLITE_TRANSIENT);\
        xpkg_rt_free(out, outlen);                                                     \
    }
XPKG_SLOT_LIST(X)
#undef X

XPKG_EXPORT int sqlite3_extension_init(sqlite3 *db, char **pzErrMsg,
                                        const sqlite3_api_routines *pApi) {
    SQLITE_EXTENSION_INIT2(pApi);
    (void)pzErrMsg;
    /* **函数的元数 = 1 + 参数个数**（abi 2）—— 读槽位的参数表 */
    if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) return SQLITE_ERROR;
#define X(name, in_shape, out_shape)                                                     \
    do {                                                                                \
        const xpkg_slot *s = xpkg_rt_slot(#name);                                        \
        int nargs = 1 + (s ? (int)s->param_count : 0);                                  \
        sqlite3_create_function(db, #name, nargs, SQLITE_UTF8 | SQLITE_DETERMINISTIC, 0, \
                                 XPKG_CAT(sql_, name), 0, 0);                            \
    } while (0);
    XPKG_SLOT_LIST(X)
#undef X
    return SQLITE_OK;
}
#endif /* NO_SQLITE */
