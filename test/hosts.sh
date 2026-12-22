#!/bin/sh
# **逐宿主加载**（通用）—— 加载那半是共享的，断言那半由**包**自己给。
#
# 用法：hosts.sh <dist 目录> <capability.json> <包测试目录>
#   例：hosts.sh dist/darwin.arm64.0 1.0.0-dev/capability.json 1.0.0-dev/test
#
# 包测试目录里要有：
#   payload     载荷（文件）
#   params      参数（每行一个；**可省** ⇒ 没有参数的能力就不用这个文件）
#   assert.sh   断言：$1 = 输出文件（**原始字节**）⇒ 退出 0 = 过
#
# **为什么拆开**：加载那半（怎么按各宿主的规矩找到入口、怎么调）是**所有能力一样的**
# ⇒ 住共享仓；断言那半（输出对不对）是**能力的事** ⇒ 归包。
#
# **三态**：✓ 过 · ✗ 不过 · – 跳过（宿主没装 ⇒ CI 上常见，不是失败）。
#
# **上游 CLI 不在这儿验**：各上游的用法千差万别 ⇒ 那是包自己的事。
set -u

D="${1:?usage: hosts.sh <dist dir> <capability.json> <包测试目录>}"
SPEC="${2:?usage: hosts.sh <dist dir> <capability.json> <包测试目录>}"
CASE_DIR="${3:?usage: hosts.sh <dist dir> <capability.json> <包测试目录>}"

# **绝对路径** —— macOS 的 dlopen 拒绝相对路径（enable -f / zmodload / .load 都撞）
D="$(cd "$D" && pwd)"
SPEC="$(cd "$(dirname "$SPEC")" && pwd)/$(basename "$SPEC")"
CASE_DIR="$(cd "$CASE_DIR" && pwd)"

PAYLOAD="$CASE_DIR/payload"
ASSERT="$CASE_DIR/assert.sh"
[ -f "$PAYLOAD" ] || { echo "缺 $PAYLOAD"; exit 2; }
[ -f "$ASSERT" ] || { echo "缺 $ASSERT"; exit 2; }

# —— 能力描述：名字、主槽位、形状、参数 ——
read_cap() {
    python3 - "$SPEC" "$1" <<'PYEOF'
import json, sys
spec = json.load(open(sys.argv[1]))
what = sys.argv[2]
slots = spec["slots"]
primary = spec.get("primary", slots[0]["name"])
slot = next((s for s in slots if s["name"] == primary), None)
if what == "name":
    print(spec["name"])
elif what == "slot":
    print(primary)
elif what == "shape":
    print(slot["in"], slot["out"])
elif what == "params":
    for p in slot.get("params", []):
        print(p["name"])
PYEOF
}

CAP="$(read_cap name)"
SLOT="$(read_cap slot)"
SHAPES="$(read_cap shape)"
IN_SHAPE="${SHAPES%% *}"
OUT_SHAPE="${SHAPES##* }"

# 参数（每行一个；文件可省）
PARAM_COUNT=0
PARAMS=""
PARAMS_SQL=""
if [ -f "$CASE_DIR/params" ]; then
    while IFS= read -r line; do
        [ -n "$line" ] || continue
        PARAM_COUNT=$((PARAM_COUNT + 1))
        PARAMS="$PARAMS $line"
        # SQL 里的字面量：单引号 doubled
        esc=$(printf '%s' "$line" | sed "s/'/''/g")
        PARAMS_SQL="$PARAMS_SQL, '$esc'"
    done < "$CASE_DIR/params"
fi

# 平台后缀（入口的文件名）—— Windows 的 loader 路径是 PATH（平的），别的平台是各自的变量
UNAME_S="$(uname -s)"
case "$UNAME_S" in
    Darwin)                SO=".dylib"; SHELL_EXT=".so";  LIBPATH_VAR="DYLD_LIBRARY_PATH" ;;
    MINGW*|MSYS*|CYGWIN*)  SO=".dll";   SHELL_EXT=".dll"; LIBPATH_VAR="PATH" ;;
    *)                     SO=".so";    SHELL_EXT=".so";  LIBPATH_VAR="LD_LIBRARY_PATH" ;;
esac

# 入口文件（按**平台的规矩**）
SHELL_ENTRY="$D/lib.shell/$CAP$SHELL_EXT"
SQ_ENTRY="$D/lib.sqlite/x-$CAP$SO"
PY_ENTRY=""
for f in "$D/lib.python/$CAP.abi3.so" "$D/lib.python/$CAP.pyd" "$D/lib.python/$CAP.so"; do
    [ -f "$f" ] && PY_ENTRY="$f" && break
done

PASS=0; FAIL=0; SKIP=0
ok(){ printf "  ✓ %-8s %s\n" "$1" "$2"; PASS=$((PASS+1)); }
no(){ printf "  ✗ %-8s %s\n" "$1" "$2"; FAIL=$((FAIL+1)); }
sk(){ printf "  – %-8s %s\n" "$1" "$2"; SKIP=$((SKIP+1)); }

# 失败时给点线索（压成一行，别刷屏）
# 传参就折那个参数；不传就从 stdin 读（两种用法都要能）
brief(){ if [ $# -gt 0 ]; then printf '%s' "$1"; else cat; fi | tr '\n' ' ' | cut -c1-300; }
# runtime 的调试输出（XPKG_DEBUG=1）混在结果里 ⇒ 断言前先滤掉
#
# **必须对文件做**：输出可能是二进制（PNG）⇒ 走 shell 变量会把 NUL 吞掉（内容被截断）
# **只在开了调试时才滤** —— grep 会给最后一行补一个换行 ⇒ 二进制内容会多 1 字节
strip_debug_file(){
    [ -n "${XPKG_DEBUG:-}" ] || return 0
    grep -a -v '^xpkg: ' "$1" > "$1.tmp" 2>/dev/null
    mv "$1.tmp" "$1"
}

# 把某个目录加进 loader 路径（Windows 是 PATH，平的；别的平台是自己的变量）
with_lib(){
    _d="$1"; shift
    if [ "$LIBPATH_VAR" = "PATH" ]; then
        env "PATH=$_d:$PATH" "$@"
    else
        env "$LIBPATH_VAR=$_d:${LIBPATH_VAR:-}" "$@"
    fi
}

TMP="${TMPDIR:-/tmp}/xpkg-hosts.$$"
mkdir -p "$TMP"

# 跑一个宿主：输出已经落在 $TMP/out.<host> ⇒ 用包的断言判
check(){   # check <宿主名> <输出文件> [错误输出]
    _host="$1"; _out="$2"; _err="${3:-}"
    if [ ! -s "$_out" ]; then
        no "$_host" "没有输出${_err:+：$(brief "$_err")}"
        return
    fi
    if sh "$ASSERT" "$_out" >/dev/null 2>&1; then
        ok "$_host" "✓（$(wc -c < "$_out" | tr -d ' ') 字节）"
    else
        no "$_host" "断言不过：$(sh "$ASSERT" "$_out" 2>&1 | brief)"
    fi
}

echo "== 能力 ${CAP}（主槽位 ${SLOT} · 载荷 ${IN_SHAPE} → 输出 ${OUT_SHAPE} · 参数 ${PARAM_COUNT} 个）=="

echo "== bash（全路径 enable -f）=="
if [ "$SO" = ".dll" ]; then
    # MSYS/Git Bash 的 bash **没编 dlopen** ⇒ enable -f 用不了（宿主限制）
    sk bash "这个 bash 没编 dlopen（MSYS/Git Bash 就是这样）"
elif ! command -v bash >/dev/null 2>&1; then sk bash "没装 bash"
elif [ ! -f "$SHELL_ENTRY" ]; then no bash "没有入口（$SHELL_ENTRY）"
else
    bash -c "enable -f '$SHELL_ENTRY' $CAP && $CAP$PARAMS" < "$PAYLOAD" \
        > "$TMP/out.bash" 2>"$TMP/err"
    strip_debug_file "$TMP/out.bash"
    check bash "$TMP/out.bash" "$(cat "$TMP/err")"
fi

echo "== zsh（shell 内设 module_path，按名 zmodload）=="
if [ "$SO" = ".dll" ]; then
    sk zsh "Windows 的入口只有 bash 段（弱符号过不了 PE 链接）"
elif ! command -v zsh >/dev/null 2>&1; then sk zsh "没装 zsh"
elif [ ! -f "$SHELL_ENTRY" ] && [ ! -f "$D/lib.shell/$CAP.bundle" ]; then
    no zsh "没有入口"
else
    zsh -c "module_path=('$D/lib.shell'); zmodload $CAP; $CAP$PARAMS" < "$PAYLOAD" \
        > "$TMP/out.zsh" 2>"$TMP/err"
    strip_debug_file "$TMP/out.zsh"
    check zsh "$TMP/out.zsh" "$(cat "$TMP/err")"
fi

echo "== python（PYTHONPATH，按名 import）=="
PY=""
for c in python3 python; do command -v "$c" >/dev/null 2>&1 && { PY="$c"; break; }; done
if [ -z "$PY" ]; then sk python "没装 python"
elif [ -z "$PY_ENTRY" ]; then no python "没有入口（$D/lib.python/）"
else
    PYTHONPATH="$D/lib.python" "$PY" - "$PAYLOAD" "$CAP" "$SLOT" "$IN_SHAPE" $PARAMS \
        > "$TMP/out.python" 2>"$TMP/err" <<'PYEOF'
import sys
path, cap, slot, in_shape = sys.argv[1], sys.argv[2], sys.argv[3], sys.argv[4]
rest = sys.argv[5:]
data = open(path, "rb").read()
payload = data if in_shape == "bytes" else data.decode("utf-8")
out = getattr(__import__(cap), slot)(payload, *rest)
if isinstance(out, str):
    out = out.encode("utf-8")
sys.stdout.buffer.write(out)
PYEOF
    strip_debug_file "$TMP/out.python"
    check python "$TMP/out.python" "$(cat "$TMP/err")"
fi

echo "== node（NODE_PATH，按名 require）=="
if ! command -v node >/dev/null 2>&1; then sk node "没装 node"
elif [ ! -f "$D/lib.node/$CAP.node" ]; then no node "没有入口（$D/lib.node/）"
else
    NODE_PATH="$D/lib.node" node -e "
const fs = require('fs');
const path = process.argv[1], cap = process.argv[2], slot = process.argv[3], shape = process.argv[4];
const rest = process.argv.slice(5);
const data = fs.readFileSync(path);
const payload = shape === 'bytes' ? data : data.toString('utf8');
const r = require(cap)[slot](payload, ...rest);
process.stdout.write(Buffer.isBuffer(r) ? r : Buffer.from(String(r), 'utf8'));
" "$PAYLOAD" "$CAP" "$SLOT" "$IN_SHAPE" $PARAMS > "$TMP/out.node" 2>"$TMP/err"
    strip_debug_file "$TMP/out.node"
    check node "$TMP/out.node" "$(cat "$TMP/err")"
fi

echo "== lua（package.cpath，按名 require）=="
if [ "$SO" = ".dll" ]; then sk lua "Windows 不编 lua 桥（未定义符号过不了 PE 链接）"
elif ! command -v lua >/dev/null 2>&1; then sk lua "没装 lua"
elif [ ! -f "$D/lib.lua/$CAP.so" ]; then no lua "没有入口（$D/lib.lua/）"
else
    # **lua 的 `...` 是脚本后面的全部参数** ⇒ 参数改走环境变量（XPKG_PARAMS）
    XPKG_PARAMS="$PARAMS" lua - "$PAYLOAD" "$CAP" "$SLOT" "$IN_SHAPE" "$D/lib.lua" \
        > "$TMP/out.lua" 2>"$TMP/err" <<'LUAEOF'
local path, cap, slot, shape, cpath = ...
local f = assert(io.open(path, "rb"))
local data = f:read("*a")
f:close()
package.cpath = cpath .. "/?.so"
local payload = data
if shape ~= "bytes" then payload = data end
-- 参数：从环境变量来（`...` 里是脚本的全部参数 ⇒ 不能直接用）
local rest = {}
local p = os.getenv("XPKG_PARAMS")
if p and p ~= "" then
    for w in string.gmatch(p, "%S+") do rest[#rest + 1] = w end
end
local unpack = unpack or table.unpack   -- 5.1 是 unpack，5.2+ 是 table.unpack
local out = require(cap)[slot](payload, unpack(rest))
io.write(out)
LUAEOF
    strip_debug_file "$TMP/out.lua"
    check lua "$TMP/out.lua" "$(cat "$TMP/err")"
fi

echo "== duckdb（LOAD 全路径；2.0 起要 .duckdb_extension 与 -unsigned）=="
DUCK="${DUCKDB:-duckdb}"
if ! command -v "$DUCK" >/dev/null 2>&1; then sk duckdb "没装 duckdb（DUCKDB=<路径> 可指定）"
elif [ ! -f "$D/lib.duckdb/$CAP.duckdb_extension" ]; then no duckdb "没有入口（$D/lib.duckdb/）"
else
    # duckdb 的 COPY **会多加一个换行** ⇒ 断言前去掉（统一各宿主给的是原始字节）
    # 载荷：duckdb 的 read_text / read_blob 是**表函数** ⇒ 放 FROM 里（内容字节精确）
    # 输出：duckdb 的 COPY 是 **CSV** ⇒ 二进制会被转义 ⇒ 走 encode()（base64）再解回来
    if [ "$IN_SHAPE" = "bytes" ]; then SRC="read_blob('$PAYLOAD')"; else SRC="read_text('$PAYLOAD')"; fi
    # 输出是 text 时：duckdb 的 cast(… as blob) **不接非 ASCII** ⇒ 走 encode()（str→blob）
    if [ "$OUT_SHAPE" = "bytes" ]; then
        OUT_EXPR="cast($SLOT(t.content$PARAMS_SQL) as blob)"
    else
        OUT_EXPR="encode($SLOT(t.content$PARAMS_SQL))"
    fi
    "$DUCK" -no-agent -unsigned -noheader -list -c \
        "LOAD '$D/lib.duckdb/$CAP.duckdb_extension';
         COPY (SELECT to_base64($OUT_EXPR) FROM $SRC t)
           TO '$TMP/out.duckdb.b64' (FORMAT csv, QUOTE '', ESCAPE '', HEADER false);" \
        >/dev/null 2>"$TMP/err"
    if [ -f "$TMP/out.duckdb.b64" ]; then
        # 去掉 COPY 加的那一个换行，再 base64 解码 ⇒ 字节精确
        head -c -1 "$TMP/out.duckdb.b64" > "$TMP/out.duckdb.b64.tmp" 2>/dev/null \
            || cp "$TMP/out.duckdb.b64" "$TMP/out.duckdb.b64.tmp"
        python3 -c "import base64,sys; open(sys.argv[2],'wb').write(base64.b64decode(open(sys.argv[1],'rb').read()))" \
            "$TMP/out.duckdb.b64.tmp" "$TMP/out.duckdb"
    fi
    check duckdb "$TMP/out.duckdb" "$(cat "$TMP/err")"
fi

echo "== sqlite（loader 路径，按名 .load）=="
if ! command -v sqlite3 >/dev/null 2>&1; then sk sqlite "没装 sqlite3"
elif [ ! -f "$SQ_ENTRY" ]; then no sqlite "没有入口（$SQ_ENTRY）"
else
    # writefile ⇒ 输出落成文件（原始字节）；readfile ⇒ 载荷从文件读（免得引号地狱）
    # **输出是 bytes 时要 cast 成 blob** —— 否则 sqlite 把二进制当文本（内嵌 NUL 就毁了）
    OUT_CAST=""
    [ "$OUT_SHAPE" = "bytes" ] && OUT_CAST="cast("
    OUT_CAST_END=""
    [ "$OUT_SHAPE" = "bytes" ] && OUT_CAST_END=" as blob)"
    printf ".load x-%s\nselect writefile('%s', %s%s(cast(readfile('%s') as text)%s)%s);\n" \
        "$CAP" "$TMP/out.sqlite" "$OUT_CAST" "$SLOT" "$PAYLOAD" "$PARAMS_SQL" "$OUT_CAST_END" \
        | with_lib "$D/lib.sqlite" sqlite3 >/dev/null 2>"$TMP/err"
    check sqlite "$TMP/out.sqlite" "$(cat "$TMP/err")"
fi

echo
echo "过 $PASS 个，败 $FAIL 个，跳过 $SKIP 个"
rm -rf "$TMP"
[ "$FAIL" -eq 0 ]
