/* xpkg_dl.h —— 动态加载的可移植封装
 *
 * POSIX 用 dlopen/dlsym，Windows 用 LoadLibrary/GetProcAddress。
 * 两者对"符号是否已定义"的处理也不同：POSIX 可用弱符号，MSVC 没有
 * __attribute__((weak)) —— 所以 Windows 上不编 zsh 段（见 build.sh 的 NOZSH）。
 *
 * 所有跨宿主符号一律走这里解析，**不留在 .so 的未定义符号表里** ——
 * Linux 上未定义符号是致命的（bash / zsh / sqlite 会被 python 的
 * PyErr_SetString 一起打死）。
 */
#ifndef XPKG_DL_H
#define XPKG_DL_H

#if defined(_WIN32)
#  include <windows.h>
   typedef void *xpkg_handle_t;
   /* **LOAD_WITH_ALTERED_SEARCH_PATH**：被加载的 DLL 自己的目录先进搜索路径 ——
    * 否则它同目录的依赖 DLL 找不到（PE 默认搜索顺序里没有「被加载者自己的目录」）。 */
#  define XPKG_DLOPEN(p)   ((xpkg_handle_t)LoadLibraryExA((p), NULL, LOAD_WITH_ALTERED_SEARCH_PATH))
#  define XPKG_DLSYM(h, s) GetProcAddress((HMODULE)(h), (s))
#  define XPKG_DLDEFAULT() ((xpkg_handle_t)GetModuleHandleA(NULL))
#  define XPKG_DLERROR()   "LoadLibrary/GetProcAddress 失败"
#else
#  include <dlfcn.h>
   typedef void *xpkg_handle_t;
#  define XPKG_DLOPEN(p)   dlopen((p), RTLD_LOCAL|RTLD_NOW)
#  define XPKG_DLSYM(h, s) dlsym((h), (s))
#  define XPKG_DLDEFAULT() dlopen(NULL, RTLD_NOW|RTLD_GLOBAL)
#  define XPKG_DLERROR()   dlerror()
#endif

#endif
