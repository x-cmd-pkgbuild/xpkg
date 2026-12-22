#!/bin/sh
# 给 .so 追加 **duckdb 要的 512 字节元数据尾**。
#
# 为什么：duckdb 载 .so 时会读文件**最后 512 字节**，当元数据解析 ——
# 没有这块（或 magic 不对）⇒ 直接拒载
# （"The file is not a DuckDB extension. The metadata at the end of the file is invalid"）。
#
# 布局（duckdb v1.4.3 的 src/main/extension/extension_load.cpp：
#      ExtensionHelper::ParseExtensionMetaData）：
#   最后 512 字节 = [8 个 32 字节字段][256 字节签名区]
#   字段**倒序**读（读出来是 std::reverse 过的）：
#     field[0] = magic "4"      field[1] = 平台串
#     field[2] = duckdb C API 版本   field[3] = 扩展版本
#     field[4] = ABI 类型       field[5..7] = 空
#   ⇒ **磁盘上的顺序是 field[7] … field[0]** —— magic 在字段区**最末尾**。
#
# **字段必须用 NUL 补齐**（不是空格）：duckdb 用 FilterZeroAtEnd 只剥尾部的 NUL ⇒
# 补空格会让 magic 变成 "4" + 31 个空格 ≠ "4" ⇒ 整块被判为无效。
#
# 平台串是**硬匹配**：duckdb 拿自己的平台串与这里的比，不一样就拒载。
#   linux x86_64 → linux_amd64 · linux arm64 → linux_arm64
#   macOS x64    → osx_amd64    · macOS arm64 → osx_arm64
#   Windows x64  → windows_amd64
#
# 用法：
#   tools/add_meta.sh <文件> <平台串> <duckdb版本> <扩展版本> <ABI类型>
#   例：tools/add_meta.sh out/resvg.so osx_arm64 v1.2.0 0.51.0 C_STRUCT
#
# （同一份逻辑在 zilu-sh/lish 的 tools/add_meta.py —— 纯 shell 版是为了
#   不给构建容器添 python 依赖。）
set -eu

FILE="${1:?usage: add_meta.sh <file> <platform> <duckdb-version> <ext-version> <abi>}"
PLATFORM="${2:?}"
DUCK_VER="${3:?}"
EXT_VER="${4:?}"
ABI="${5:?}"

# 一个 32 字节字段：**NUL 补齐**（duckdb 只剥尾部的 NUL）
field() {
    printf '%s' "$1"
    pad=$((32 - ${#1}))
    [ "$pad" -gt 0 ] && dd if=/dev/zero bs=1 count="$pad" 2>/dev/null
    return 0
}

{
    field ""              # field[7]
    field ""              # field[6]
    field ""              # field[5]
    field "$ABI"          # field[4]
    field "$EXT_VER"      # field[3]
    field "$DUCK_VER"     # field[2]
    field "$PLATFORM"     # field[1]
    field "4"             # field[0] magic
    # 256 字节签名区（未签名扩展 ⇒ 全 0）
    dd if=/dev/zero bs=256 count=1 2>/dev/null
} >>"$FILE"

echo "appended 512-byte footer to $FILE: platform=$PLATFORM duckdb=$DUCK_VER ext=$EXT_VER abi=$ABI"
