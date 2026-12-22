/* host_python.c —— **Python 入口**（abi3；由生成的胶水 include 进来）
 *
 * **不 include Python.h** —— 那会引入未定义的 Py* 符号，
 * Linux 上未定义符号是致命的（bash/zsh/sqlite 会被这同一个 .so 一起打死）。
 * 改成自己声明 abi3 的最小结构，函数一律 dlsym(RTLD_DEFAULT) 运行时解析。
 *
 * **返回类型按能力声明的形状给**：bytes → PyBytes，text → PyUnicode。
 */
#ifndef XPKG_CAP_STR
#error "这个文件只能被生成的胶水 include（胶水先定义 XPKG_CAP_*）"
#endif

#include "xpkg_dl.h"

#ifndef NO_PY
typedef struct _object PyObject;
typedef long Py_ssize_t;

typedef struct PyMethodDef {
    const char *ml_name;
    PyObject *(*ml_meth)(PyObject *, PyObject *);
    int ml_flags;
    const char *ml_doc;
} PyMethodDef;

typedef struct PyObjHead {
    Py_ssize_t ob_refcnt;
    void *ob_type;
} PyObjHead;

typedef struct PyModuleDef_Base {
    PyObjHead ob_base;
    void *(*m_init)(void);
    Py_ssize_t m_index;
    void *m_copy;
} PyModuleDef_Base;

typedef struct PyModuleDef {
    PyModuleDef_Base m_base;
    const char *m_name;
    const char *m_doc;
    Py_ssize_t m_size;
    PyMethodDef *m_methods;
    PyObject *m_slots;
    PyObject *m_traverse;
    PyObject *m_clear;
    PyObject *m_free;
} PyModuleDef;

#define PyModuleDef_HEAD_INIT                                              \
    {                                                                      \
        {1, 0}, 0, 0, 0                                                   \
    }

static PyObject *(*p_PyBytes_FromStringAndSize)(const char *, Py_ssize_t);
static PyObject *(*p_PyUnicode_FromStringAndSize)(const char *, Py_ssize_t);
static int (*p_PyArg_ParseTuple)(PyObject *, const char *, ...);
static PyObject *(*p_PyModule_Create2)(PyModuleDef *, int);

#if defined(_WIN32)
/* Windows 上 Python 的 C API **不在 python.exe 里** —— 它在 python3XX.dll 里。
 * 枚举进程里已加载的模块，找**第一个导出 PyModule_Create2 的** ——
 * 那个就是 python 的 DLL。不猜文件名、不猜目录。 */
static HMODULE find_python_dll(void) {
    typedef BOOL(WINAPI *EnumProc)(HANDLE, HMODULE *, DWORD, DWORD *);
    EnumProc enum_mods;
    HMODULE mods[512];
    DWORD need = 0, n, i;
    HMODULE found = NULL;

    enum_mods = (EnumProc)GetProcAddress(GetModuleHandleA("kernel32.dll"),
                                         "K32EnumProcessModules");
    if (!enum_mods) return NULL;
    if (!enum_mods(GetCurrentProcess(), mods, (DWORD)sizeof mods, &need)) return NULL;
    n = need / (DWORD)sizeof(HMODULE);
    if (n > (DWORD)(sizeof mods / sizeof mods[0])) n = (DWORD)(sizeof mods / sizeof mods[0]);
    for (i = 0; i < n && !found; i++) {
        if (GetProcAddress(mods[i], "PyModule_Create2")) found = mods[i];
    }
    return found;
}
#endif

static int py_resolve(void) {
    if (p_PyModule_Create2) return 0;
#if defined(_WIN32)
    HMODULE p = find_python_dll();
    if (!p) {
        fprintf(stderr, "shim(py): 找不到 python 的 DLL\n");
        return -2;
    }
    p_PyBytes_FromStringAndSize = (void *)GetProcAddress(p, "PyBytes_FromStringAndSize");
    p_PyUnicode_FromStringAndSize =
        (void *)GetProcAddress(p, "PyUnicode_FromStringAndSize");
    p_PyArg_ParseTuple = (void *)GetProcAddress(p, "PyArg_ParseTuple");
    p_PyModule_Create2 = (void *)GetProcAddress(p, "PyModule_Create2");
#else
    xpkg_handle_t h = XPKG_DLDEFAULT(); /* 主程序 = python */
    if (!h) return -1;
    p_PyBytes_FromStringAndSize = (void *)XPKG_DLSYM(h, "PyBytes_FromStringAndSize");
    p_PyUnicode_FromStringAndSize = (void *)XPKG_DLSYM(h, "PyUnicode_FromStringAndSize");
    p_PyArg_ParseTuple = (void *)XPKG_DLSYM(h, "PyArg_ParseTuple");
    p_PyModule_Create2 = (void *)XPKG_DLSYM(h, "PyModule_Create2");
#endif
    if (!p_PyBytes_FromStringAndSize || !p_PyUnicode_FromStringAndSize ||
        !p_PyArg_ParseTuple || !p_PyModule_Create2) {
        fprintf(stderr, "shim(py): 当前宿主不是 python\n");
        return -2;
    }
    return 0;
}

/* 每个槽位一个 python 函数 —— 返回类型按形状给 */
#define X(name, in_shape, out_shape)                                                  \
    static PyObject *XPKG_CAT(py_, name)(PyObject *self, PyObject *args) {            \
        (void)self;                                                                  \
        if (py_resolve() != 0) return NULL;                                          \
        if (xpkg_rt_load(XPKG_CAP_STR, XPKG_CORE_BASENAME_STR) != 0) return NULL;   \
        const xpkg_slot *sl = xpkg_rt_slot(#name);                                   \
        uint32_t need = sl ? sl->param_count : 0;                                    \
        /* 格式：载荷（按形状）+ 每个参数一个 s（可选） */                              \
        char fmt[16];                                                                \
        size_t fi = 0;                                                               \
        fmt[fi++] = ((in_shape) == XPKG_SHAPE_BYTES) ? 'y' : 's';                    \
        if (need) {                                                                  \
            fmt[fi++] = '|';                                                         \
            for (uint32_t i = 0; i < need && fi + 1 < sizeof fmt; i++) fmt[fi++] = 's'; \
        }                                                                            \
        fmt[fi] = 0;                                                                 \
        const char *in = "";                                                         \
        Py_ssize_t n = 0;                                                            \
        const char *pv[XPKG_MAX_ARGS];                                               \
        for (uint32_t i = 0; i < XPKG_MAX_ARGS; i++) pv[i] = NULL;                    \
        /* "y" = bytes-like（不含嵌入 NUL），长度自己算 */                             \
        if (!p_PyArg_ParseTuple(args, fmt, &in, &pv[0], &pv[1], &pv[2], &pv[3],        \
                                &pv[4], &pv[5], &pv[6], &pv[7])) return NULL;        \
        n = (Py_ssize_t)strlen(in);                                                  \
        xpkg_arg xargs[XPKG_MAX_ARGS];                                               \
        uint32_t argc2 = 0;                                                          \
        for (uint32_t i = 0; i < need && i < XPKG_MAX_ARGS; i++) {                    \
            xargs[argc2].data = pv[i] ? pv[i] : "";                                  \
            xargs[argc2].len = pv[i] ? strlen(pv[i]) : 0;                            \
            xargs[argc2].shape = XPKG_SHAPE_TEXT;                                    \
            argc2++;                                                                 \
        }                                                                            \
        char *out = NULL;                                                            \
        size_t outlen = 0;                                                           \
        if (xpkg_rt_call(#name, xargs, argc2, in, (size_t)n, &out, &outlen) != 0)    \
            return NULL;                                                             \
        PyObject *r;                                                                 \
        if ((out_shape) == XPKG_SHAPE_BYTES)                                         \
            r = p_PyBytes_FromStringAndSize(out ? out : "", (Py_ssize_t)outlen);     \
        else                                                                         \
            r = p_PyUnicode_FromStringAndSize(out ? out : "", (Py_ssize_t)outlen);   \
        xpkg_rt_free(out, outlen);                                                   \
        return r;                                                                    \
    }
XPKG_SLOT_LIST(X)
#undef X

static PyMethodDef pymethods[] = {
#define X(name, in_shape, out_shape) \
    {#name, XPKG_CAT(py_, name), 0x0001, "xpkg 能力"},
    XPKG_SLOT_LIST(X)
#undef X
    {NULL, NULL, 0, NULL}};

static PyModuleDef pymod = {PyModuleDef_HEAD_INIT, XPKG_CAP_STR, NULL, -1, pymethods};

XPKG_EXPORT PyObject *XPKG_CAT(PyInit_, XPKG_CAP_NAME)(void) {
    if (py_resolve() != 0) return NULL;
    return p_PyModule_Create2(&pymod, 1013); /* PYTHON_API_VERSION (3.12) */
}
#endif /* NO_PY */
