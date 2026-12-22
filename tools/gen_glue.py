#!/usr/bin/env python3
"""从**能力描述**生成宿主胶水 —— 这就是「宿主入口模板化」的那一步。

**为什么**：能力是原子，一个能力只该写 **core**（能力本体）；
宿主入口（bash/zsh/python/sqlite/duckdb/node/lua）是**模板**，
由这里按能力描述生成 —— 换能力时，**宿主那一层一个字都不用改**。

**每个宿主一份入口文件**（2026-12-20 定的）：
- 拆开的理由不是"好看"，是 **Windows 的 dll 同名冲突** + **各宿主按名加载的钉子**
  （sqlite/duckdb/python 的文件名被宿主钉死 ⇒ 只能各放各的目录）
- 于是「一份 .so 通吃多宿主」那套弱符号/dlsym 技巧可以退休

生成的��件：
    <cap>_defs.h      能力名 / 槽位表（X 宏）/ 各宿主的文件名 —— 被所有宿主段 include
    <cap>.<host>.c    每个宿主一份（include 对应的模板）

**文件名的两种**（见 defs 里的注释）：
- **钉死的**（sqlite / duckdb / python / zsh）⇒ 文件名必须**就是能力名**
- **自由的**（bash / node / lua）⇒ 文件名可以带宿主名（归属一眼可辨）

用法：
    tools/gen_glue.py <能力描述.json> <输出目录>
    例：tools/gen_glue.py capability.json glue
"""

import json
import pathlib
import sys

SHAPES = {"text": "XPKG_SHAPE_TEXT", "bytes": "XPKG_SHAPE_BYTES"}

# 宿主 → (模板, 额外的 -D, 文件名基准的前缀)
#   前缀只有 sqlite 有：它那份要上 loader 路径，名字不得与上游那份库撞。
HOSTS = [
    ("bash", "host_shell.c", ["NO_ZSH"], ""),
    ("zsh", "host_shell.c", ["NO_BASH"], ""),
    ("sqlite", "host_sqlite.c", [], "x-"),
    ("duckdb", "host_duckdb.c", [], ""),
    ("python", "host_python.c", [], ""),
    ("node", "host_node.c", [], ""),
    ("lua", "host_lua.c", [], ""),
]


def main(argv):
    if len(argv) != 3:
        print(__doc__)
        return 2
    spec_path = pathlib.Path(argv[1])
    outdir = pathlib.Path(argv[2])
    spec = json.loads(spec_path.read_text())

    cap = spec["name"]
    core = spec["core"]["name"]
    slots = spec["slots"]
    if not slots:
        print(f"{spec_path}: 没有槽位")
        return 1
    primary = spec.get("primary", slots[0]["name"])
    if primary not in [s["name"] for s in slots]:
        print(f"{spec_path}: 主槽位 {primary} 不在槽位表里")
        return 1

    outdir.mkdir(parents=True, exist_ok=True)

    STD = "#include <stdio.h>\n#include <stdlib.h>\n#include <string.h>\n\n"

    slot_macro = " ".join(
        f'X({s["name"]}, {SHAPES[s["in"]]}, {SHAPES[s["out"]]})' for s in slots
    )

    # 各宿主的**文件名基准**（构建时再拼平台扩展名；python 在 unix 上还会加 `.abi3`）
    file_defs = []
    for host, _tpl, _d, prefix in HOSTS:
        file_defs.append(f'#define XPKG_FILE_{host.upper()} "{prefix}{cap}"')

    defs = f"""/* **自动生成** —— 别手改。
 * 改 {spec_path.name} 再重新生成：tools/gen_glue.py {spec_path.name} {outdir}
 */
#ifndef XPKG_DEFS_H
#define XPKG_DEFS_H

/* 能力名 —— 既是宿主入口符号的前缀（bash 的 <name>_struct），
 * 也是 core 文件名的基准（lib<core_basename>.so）。 */
#define XPKG_CAP_NAME {cap}
#define XPKG_CAP_STR "{cap}"
#define XPKG_CORE_BASENAME {core}
#define XPKG_CORE_BASENAME_STR "{core}"

/* 主槽位 —— 不带参数时用它 */
#define XPKG_PRIMARY_SLOT {primary}
#define XPKG_PRIMARY_SLOT_STR "{primary}"

/* 槽位表：X(名字, 进形状, 出形状) */
#define XPKG_SLOT_LIST(X) {slot_macro}

/* 各宿主入口的**文件名基准**（构建时拼上平台扩展名 .so / .dylib / .pyd）
 *
 *   钉死的（文件名必须就是能力名）：
 *     zsh     —— \`zmodload resvg\` ⇒ 找 resvg.so
 *     sqlite  —— \`.load resvg\` ⇒ dlopen 按名（macOS 上还会补 .dylib）
 *     duckdb  —— 入口符号由**文件 basename** 推 ⇒ resvg.so ⇒ resvg_init_c_api
 *     python  —— \`import resvg\` ⇒ resvg.so / resvg.pyd
 *   自由的（可以带宿主名，归属一眼可辨）：
 *     bash / node / lua
 */
{chr(10).join(file_defs)}

#endif
"""
    (outdir / f"{cap}_defs.h").write_text(defs)

    for host, tpl, defines, _prefix in HOSTS:
        body = f"""/* **自动生成** —— 别手改（见 {cap}_defs.h）
 * 宿主：{host}
 */
#include "{cap}_defs.h"
{STD}#include "runtime/xpkg_runtime.h"
#include "xpkg_dl.h"
#include "runtime/{tpl}"
"""
        (outdir / f"{cap}.{host}.c").write_text(body)

    print(
        f"{cap}: {len(slots)} 个槽位 · {len(HOSTS)} 个宿主 → "
        f"{outdir}/{cap}_defs.h 等 {len(HOSTS) + 1} 个文件"
    )
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv))
