# xpkg —— 跨宿主原生能力的**共享件**

> 一个能力包（resvg、zhhz、…）里**与能力无关**的那部分，都住在这里。
> 设计 HQ 在 `x-cmd-pkgbuild/mneme`；共享构建库（镜像 / 打包 / 清单）在 `goruzi/build`。

## 里面有什么

```
shim/xpkg_core.h        **ABI 头**（core 与 runtime 共用）：槽位、形状、参数
shim/xpkg_dl.h          动态加载的可移植封装（dlopen / LoadLibraryEx）
shim/runtime/
  xpkg_runtime.c/.h    **通用 runtime**：找 core → 读描述符 → 按槽位调
  host_shell.c         bash + zsh 的入口模板（一份文件两个宿主）
  host_sqlite.c        sqlite 的入口模板
  host_duckdb.c        duckdb 的入口模板
  host_python.c        python 的入口模板（abi3）
  host_node.c          node 的入口模板（napi）
  host_lua.c           lua 的入口模板
tools/gen_glue.py       **胶水生成器**：按能力描述生成各宿主的入口
tools/add_meta.sh       给 duckdb 的扩展追加 512 字节元数据尾
test/hosts.sh           **逐宿主加载**（通用）+ 包的断言脚本
test/container.sh      容器里跑同一套
```

## 两条规矩

1. **宿主入口是模板**：换能力时，`shim/runtime/host_*.c` **一个字都不用改** ——
   能力的名字、槽位、形状、参数全在 `capability.json` 里，由 `tools/gen_glue.py` 生成胶水。
2. **runtime 不认识任何具体能力**：它只做「找 core → 读描述符 → 按槽位名调」。

## ABI

`abi 2`：槽位带**参数**（`convert(文本, "s2t")` 那种）。
**位置的约定：载荷在前，参数在后**；参数的**名字**给 python 的关键字用法与文档用，
别的宿主按位置传。

| | |
|---|---|
| 载荷形状 | `text` / `bytes`（core 与宿主按它选呈现方式）|
| 参数 | v2 只支持**文本参数**（`xpkg_arg.shape` 先留着）|
| 核心 ABI 号 | `XPKG_CORE_ABI`（头里写死；core 与 runtime 对不上就拒载）|

## 怎么用（包这一侧）

```sh
XPKG="${XPKG:-$HOME/.x-repo/github.com/x-cmd-pkgbuild/xpkg}"
[ -d "$XPKG" ] || { echo "缺 x-cmd-pkgbuild/xpkg：$XPKG"; exit 1; }

python3 "$XPKG/tools/gen_glue.py" capability.json glue     # 生成宿主入口
# 编的时候把 $XPKG 挂进容器：-v "$XPKG":/xpkg:ro ⇒ -I /xpkg/shim
```

## 相关

- `x-cmd-pkgbuild/mneme` —— 设计 HQ（规范、决策）
- `goruzi/build` —— 共享构建库（镜像 / 确定性打包 / 清单）
- `x-cmd-pkgbuild/resvg` —— 第一个包
