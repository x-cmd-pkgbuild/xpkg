/* xpkg_runtime.h —— **通用 runtime**：不认识任何具体能力
 *
 * 这是「每宿主一份 runtime」的那一份代码：能力相关的部分全在生成的胶水里
 * （XPKG_CAP_STR / XPKG_SLOT_STR），runtime 只管：
 *   ① 找到并载入 core
 *   ② 读它的描述符
 *   ③ 按槽位名调用
 *
 * **core 在哪**：环境变量 XPKG_CORE_PATH 优先；否则从**自己这个 .so 旁边**找
 * （POSIX 用 dladdr、Windows 用 GetModuleFileName），往上一层层试
 * —— shim 与 core 同目录时一步命中，lua 桥在 lib/lua/5.4/ 时两层命中。
 */
#ifndef XPKG_RUNTIME_H
#define XPKG_RUNTIME_H

#include "xpkg_core.h"

/** 载入 core（幂等）。cap / core_base 由生成的胶水给出。 */
int xpkg_rt_load(const char *cap, const char *core_base);

/** 按名字取槽位（第一次调用时才真正载入 core）。找不到返回 NULL。 */
const xpkg_slot *xpkg_rt_slot(const char *name);

/** 便捷调用：找槽位 → 调。失败返回非 0。
 *  args/arg_count = 槽位的参数（可为 NULL/0）；in/n = 载荷。 */
int xpkg_rt_call(const char *slot, const xpkg_arg *args, uint32_t arg_count,
                 const char *in, size_t n, char **out, size_t *outlen);

/** 释放 core 给的缓冲区（core 的 free_buf）。 */
void xpkg_rt_free(char *p, size_t n);

/** 找到**上游那份库**（返回路径；找不到返回 NULL）。
 *  顺序：XPKG_LIB_DIR（env，逃生口）→ core 旁边 → 自己旁边与祖先（每层也试 <这一层>/lib）。
 *  候选文件名由构建时给的 XPKG_UPSTREAM_LIB_NAME 决定（各平台不同）。 */
const char *xpkg_rt_find_upstream(void);

/** 能力名（从描述符里读）。 */
const char *xpkg_rt_cap(void);

/** 实际载到的 core 路径（排查用）。 */
const char *xpkg_rt_core_path(void);

/** 读光 stdin 到一个 malloc 出来的缓冲区。 */
int xpkg_rt_read_stdin(char **buf, size_t *len);

#endif
