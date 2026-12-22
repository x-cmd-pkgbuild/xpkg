/* host_node.c —— **Node.js (NAPI) 入口**（单独一个编译单元：需要 node 的头）
 *
 * 约束（与 python 段同构）：
 *
 *   1. **不能直接调用 napi_* 函数** —— 它们是宿主（node/bun/deno）提供的符号，
 *      直接调用 → 未定义符号；Linux 上未定义符号是致命的（bash/zsh/sqlite 会被
 *      这同一个 .so 一起打死）。⇒ 只 include node_api.h 拿**类型**，
 *      函数一律 dlsym(RTLD_DEFAULT) 运行时解析。
 *
 *   2. **入口符号固定是 napi_register_module_v1**，与文件名无关
 *      ⇒ 与 duckdb 的 <filebase>_init_c_api 不冲突，可以共存于同一个 .so。
 *      node 的 require() 只认 .node 扩展名 ⇒ 用 process.dlopen(module, path)。
 *
 *   3. **返回类型按能力声明的形状给**：bytes → Buffer（napi_create_buffer_copy），
 *      text → 字符串。**这一条正是「载荷形状要声明」的用处** ——
 *      以前每个 shim 自己猜，node 上就栽在「字符串装不下二进制」。
 *
 * **函数指针的类型用 `typeof(真函数)` 取** —— 不要手抄签名：
 *   napi_create_buffer_copy 的第 4/5 个参数是
 *   (void** result_data, napi_value* result) —— **result_data 在前**；
 *   手抄反了 ⇒ node 把「数据指针」写进了 napi_value ⇒ 后面一用就崩
 *   （实测：崩在 v8::Value::IsNumber，值是数据指针不是对象）。
 *   typeof 不产生符号引用，所以不会把 napi_* 变成未定义符号 ✓
 */
#ifndef XPKG_CAP_STR
#error "这个文件只能被生成的胶水 include（胶水先定义 XPKG_CAP_*）"
#endif

#ifndef NO_NODE
#include <node_api.h>
#include "xpkg_runtime.h"
#include "xpkg_dl.h"

typedef typeof(&napi_create_object) fn_create_object;
typedef typeof(&napi_create_string_utf8) fn_create_string_utf8;
typedef typeof(&napi_create_buffer_copy) fn_create_buffer_copy;
typedef typeof(&napi_create_function) fn_create_function;
typedef typeof(&napi_get_value_string_utf8) fn_get_value_string_utf8;
typedef typeof(&napi_get_cb_info) fn_get_cb_info;
typedef typeof(&napi_set_named_property) fn_set_named_property;
typedef typeof(&napi_throw_error) fn_throw_error;
typedef typeof(&napi_typeof) fn_typeof;

static fn_create_object p_create_object;
static fn_create_string_utf8 p_create_string_utf8;
static fn_create_buffer_copy p_create_buffer_copy;
static fn_create_function p_create_function;
static fn_get_value_string_utf8 p_get_value_string_utf8;
static fn_get_cb_info p_get_cb_info;
static fn_set_named_property p_set_named_property;
static fn_throw_error p_throw_error;
static fn_typeof p_typeof;

static int napi_resolve(void) {
    if (p_create_function) return 0;
    xpkg_handle_t h = XPKG_DLDEFAULT(); /* 主程序 = node/bun/deno */
    if (!h) {
        fprintf(stderr, "shim(node): 取主程序句柄失败\n");
        return -1;
    }
    p_create_object = (void *)XPKG_DLSYM(h, "napi_create_object");
    p_create_string_utf8 = (void *)XPKG_DLSYM(h, "napi_create_string_utf8");
    p_create_buffer_copy = (void *)XPKG_DLSYM(h, "napi_create_buffer_copy");
    p_create_function = (void *)XPKG_DLSYM(h, "napi_create_function");
    p_get_value_string_utf8 = (void *)XPKG_DLSYM(h, "napi_get_value_string_utf8");
    p_get_cb_info = (void *)XPKG_DLSYM(h, "napi_get_cb_info");
    p_set_named_property = (void *)XPKG_DLSYM(h, "napi_set_named_property");
    p_throw_error = (void *)XPKG_DLSYM(h, "napi_throw_error");
    p_typeof = (void *)XPKG_DLSYM(h, "napi_typeof");
    if (!p_create_object || !p_create_string_utf8 || !p_create_function ||
        !p_get_value_string_utf8 || !p_get_cb_info || !p_set_named_property ||
        !p_create_buffer_copy || !p_throw_error || !p_typeof) {
        /* **逐个报缺谁** —— 少一个就是崩在调用它的那一刻 */
        const char *missing[9] = {0};
        int mi = 0;
        if (!p_create_object) missing[mi++] = "napi_create_object";
        if (!p_create_string_utf8) missing[mi++] = "napi_create_string_utf8";
        if (!p_create_buffer_copy) missing[mi++] = "napi_create_buffer_copy";
        if (!p_create_function) missing[mi++] = "napi_create_function";
        if (!p_get_value_string_utf8) missing[mi++] = "napi_get_value_string_utf8";
        if (!p_get_cb_info) missing[mi++] = "napi_get_cb_info";
        if (!p_set_named_property) missing[mi++] = "napi_set_named_property";
        if (!p_throw_error) missing[mi++] = "napi_throw_error";
        if (!p_typeof) missing[mi++] = "napi_typeof";
        fprintf(stderr, "shim(node): 当前宿主不是 node/bun/deno（NAPI 符号缺失：");
        for (int i = 0; i < mi; i++) fprintf(stderr, "%s ", missing[i]);
        fprintf(stderr, "）\n");
        return -2;
    }
    return 0;
}

#define X(name, in_shape, out_shape)                                                    \
    static napi_value XPKG_CAT(node_, name)(napi_env env, napi_callback_info info) {    \
        if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) return NULL;        \
        const xpkg_slot *sl = xpkg_rt_slot(#name);                                       \
        uint32_t need = sl ? sl->param_count : 0;                                        \
        size_t argc = 1 + need;                                                          \
        napi_value argv[XPKG_MAX_ARGS + 1];                                               \
        if (p_get_cb_info(env, info, &argc, argv, NULL, NULL) != napi_ok || argc < 1) {  \
            p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 需要一个字符串参数");         \
            return NULL;                                                                 \
        }                                                                                \
        napi_valuetype t;                                                                \
        if (p_typeof(env, argv[0], &t) != napi_ok || t != napi_string) {                  \
            p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 参数必须是字符串");             \
            return NULL;                                                                 \
        }                                                                                \
        size_t len = 0;                                                                  \
        if (p_get_value_string_utf8(env, argv[0], NULL, 0, &len) != napi_ok) return NULL; \
        char *in = (char *)malloc(len + 1);                                              \
        if (!in) return NULL;                                                             \
        size_t got = 0;                                                                  \
        if (p_get_value_string_utf8(env, argv[0], in, len + 1, &got) != napi_ok) {        \
            free(in);                                                                     \
            return NULL;                                                                  \
        }                                                                                \
        /* 参数（abi 2）：argv[1..] 是文本参数 */                                         \
        xpkg_arg args[XPKG_MAX_ARGS];                                                    \
        /* **参数的缓冲要在循环外** —— 声明在循环里的话，循环一结束那块栈就被复用， \
         * core 读到的是垃圾（实测：参数变成了空串） */                                  \
        char pbufs[XPKG_MAX_ARGS][256];                                                  \
        uint32_t argc2 = 0;                                                              \
        /* 参数是 argv[1..need] ⇒ i 从 1 到 need（含）*/                                 \
        for (uint32_t i = 1; i <= need && i < XPKG_MAX_ARGS; i++) {                      \
            napi_valuetype pt;                                                           \
            size_t plen = 0;                                                             \
            if (p_typeof(env, argv[i], &pt) != napi_ok || pt != napi_string) {           \
                free(in);                                                                 \
                p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 参数必须是字符串");         \
                return NULL;                                                              \
            }                                                                            \
            /* **参数用栈上缓冲**：napi 的 get_value_string_utf8 **不接受 NULL 缓冲** \
             * （先问长度会报错 ⇒ 参数会被悄悄丢掉） */                                  \
            char *pv = pbufs[argc2];                                                     \
            if (p_get_value_string_utf8(env, argv[i], pv, sizeof pbufs[0], &plen) != napi_ok) { \
                free(in);                                                                \
                p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 参数读不出来");           \
                return NULL;                                                             \
            }                                                                            \
            args[argc2].data = pv;                                                       \
            args[argc2].len = plen;                                                      \
            args[argc2].shape = XPKG_SHAPE_TEXT;                                         \
            argc2++;                                                                     \
        }                                                                                \
        char *out = NULL;                                                                \
        size_t outlen = 0;                                                               \
        if (xpkg_rt_call(#name, args, argc2, in, got, &out, &outlen) != 0) {             \
            free(in);                                                                     \
            p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 调用失败");                     \
            return NULL;                                                                  \
        }                                                                                \
        free(in);                                                                         \
        napi_value r = NULL;                                                              \
        napi_status st;                                                                   \
        if ((out_shape) == XPKG_SHAPE_BYTES) {                                            \
            void *data = NULL;                                                             \
            /* **参数顺序：result_data 在前、result 在后**（见文件头的说明） */             \
            st = p_create_buffer_copy(env, outlen, out ? out : "", &data, &r);            \
        } else {                                                                          \
            st = p_create_string_utf8(env, out ? out : "", outlen, &r);                   \
        }                                                                                 \
        xpkg_rt_free(out, outlen);                                                        \
        if (st != napi_ok) {                                                              \
            p_throw_error(env, NULL, XPKG_CAP_STR ".#name: 结果造不出来");                 \
            return NULL;                                                                  \
        }                                                                                 \
        return r;                                                                         \
    }
XPKG_SLOT_LIST(X)
#undef X

NAPI_MODULE_INIT() {
    (void)env;
    if (napi_resolve() != 0) return NULL;

#define X(name, in_shape, out_shape)                                                    \
    {                                                                                   \
        napi_value fn = NULL;                                                           \
        if (p_create_function(env, #name, NAPI_AUTO_LENGTH, XPKG_CAT(node_, name),      \
                              NULL, &fn) != napi_ok)                                    \
            return NULL;                                                                \
        if (p_set_named_property(env, exports, #name, fn) != napi_ok) return NULL;      \
    }
    XPKG_SLOT_LIST(X)
#undef X

    return exports;
}
#endif /* NO_NODE */
