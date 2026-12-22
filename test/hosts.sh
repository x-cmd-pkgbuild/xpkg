#!/bin/sh
# **逐个宿主验**（2026-12-21 定案的布局：各宿主独立目录、独立处理）。
#
# 用法：test/hosts.sh <dist 目录>
#   例：test/hosts.sh 1.0.0-dev/dist/darwin.arm64.0
#
# 布局：
#   bin/resvg                       上游的 CLI
#   lib/libx_resvg.<ext>            我们的能力实现（core）
#   lib/libresvg.<ext>              上游那份库
#   include/                        头文件
#   lib.<宿主>/<入口>               每宿主一份入口（名字按该宿主的规矩）
#
# **入口怎么找到 core**：自己旁边 → 往上，每层试 <这一层>/ 与 <这一层>/lib/
# ⇒ 本脚本**不给 core 设任何环境变量**；下面那些 env 是**宿主自己的搜索路径**
# （PYTHONPATH / NODE_PATH / module_path / loader 路径），不是给我们的。
#
# **三态**：✓ 过 · ✗ 不过 · – 跳过（宿主没装 ⇒ CI 上常见，不是失败）。
#
# 载荷：把一段 SVG 渲染成 PNG —— 验的是「输出是不是 PNG」（魔数 89504E47）。
set -u

D="${1:?usage: hosts.sh <dist dir>}"
# **绝对路径** —— macOS 的 dlopen 拒绝相对路径（enable -f / zmodload / .load 都撞）
D="$(cd "$D" && pwd)"

SVG='<svg xmlns="http://www.w3.org/2000/svg" width="10" height="10"><rect width="10" height="10" fill="red"/></svg>'
PASS=0; FAIL=0; SKIP=0
ok(){ printf "  ✓ %-8s %s\n" "$1" "$2"; PASS=$((PASS+1)); }
no(){ printf "  ✗ %-8s %s\n" "$1" "$2"; FAIL=$((FAIL+1)); }
sk(){ printf "  – %-8s %s\n" "$1" "$2"; SKIP=$((SKIP+1)); }

# 平台后缀（入口的文件名）—— Windows 的 loader 路径是 PATH（平的），别的平台是各自的变量
UNAME_S="$(uname -s)"
case "$UNAME_S" in
    Darwin)                SO=".dylib"; SHELL_EXT=".so";  LIBPATH_VAR="DYLD_LIBRARY_PATH" ;;
    MINGW*|MSYS*|CYGWIN*)  SO=".dll";   SHELL_EXT=".dll"; LIBPATH_VAR="PATH" ;;
    *)                     SO=".so";    SHELL_EXT=".so";  LIBPATH_VAR="LD_LIBRARY_PATH" ;;
esac

# 入口文件（按**平台的规矩**，不是能力名硬编）
SHELL_ENTRY="$D/lib.shell/resvg$SHELL_EXT"
SQ_ENTRY="$D/lib.sqlite/x-resvg$SO"

# MSYS 路径 → Windows 路径（给**原生程序**用：sqlite3 / node / duckdb 都不认 /d/a/…）
winpath(){
    if [ "$LIBPATH_VAR" = "PATH" ] && command -v cygpath >/dev/null 2>&1; then
        cygpath -w "$1"
    else
        printf '%s' "$1"
    fi
}

# 把某个目录加进 loader 路径（Windows 是 PATH，平的；别的平台是自己的变量）
with_lib(){   # 用法：with_lib <目录> <命令> [参数…]
    _d="$1"; shift
    if [ "$LIBPATH_VAR" = "PATH" ]; then
        env "PATH=$_d:$PATH" "$@"
    else
        env "$LIBPATH_VAR=$_d:${LIBPATH_VAR:-}" "$@"
    fi
}

# 失败时给点线索（压成一行，别刷屏）
brief(){ printf '%s' "$1" | tr '\n' ' ' | cut -c1-300; }

# runtime 的调试输出（XPKG_DEBUG=1）混在结果里 ⇒ 断言前先滤掉
# （**-a**：结果可能是 PNG 二进制 ⇒ grep 默认会说「binary file matches」然后什么都不吐）
strip_debug(){ printf '%s' "$1" | grep -a -v '^xpkg: ' || true; }

echo "== 命令行（上游自己的）=="
CLI=""
for f in "$D/bin/resvg" "$D/bin/resvg.exe"; do
    [ -f "$f" ] && CLI="$f" && break
done
if [ -n "$CLI" ]; then
    # CI 下载的产物不带可执行位 ⇒ 先 chmod（本地构建出来的本来就有）
    chmod +x "$CLI" 2>/dev/null || true
    printf '%s' "$SVG" > /tmp/xpkg-t.svg
    # 上游那份库在 lib/ —— exe 要在 loader 路径上找得到它
    if with_lib "$D/lib" "$CLI" /tmp/xpkg-t.svg /tmp/xpkg-t.png >/dev/null 2>&1 \
       && [ -s /tmp/xpkg-t.png ]; then
        ok cli "PNG $(wc -c < /tmp/xpkg-t.png | tr -d ' ') 字节"
    else no cli "跑不出 PNG"; fi
else no cli "没有 CLI"; fi

echo "== bash（全路径 enable -f）=="
if [ "$SO" = ".dll" ]; then
    # MSYS/Git Bash 的 bash **没编 dlopen** ⇒ enable -f 用不了（宿主限制，不是我们的问题）
    sk bash "这个 bash 没编 dlopen（MSYS/Git Bash 就是这样）"
elif ! command -v bash >/dev/null 2>&1; then sk bash "没装 bash"
elif [ ! -f "$SHELL_ENTRY" ]; then no bash "没有入口（$SHELL_ENTRY）"
else
    out=$(printf '%s\n' "$SVG" | bash -c "enable -f '$SHELL_ENTRY' resvg && resvg" 2>&1)
    out=$(strip_debug "$out")
    o=$(printf '%s' "$out" | head -c 4 | od -An -tx1 | tr -d ' \n')
    case "$o" in 89504e47) ok bash "PNG ✓";; *) no bash "$(brief "$out")";; esac
fi

echo "== zsh（shell 内设 module_path，按名 zmodload）=="
if [ "$SO" = ".dll" ]; then
    # Windows 上那份入口只有 bash 段（zsh 的弱符号过不了 PE 链接）⇒ zsh 用不了
    sk zsh "Windows 的入口只有 bash 段（弱符号过不了 PE 链接）"
else
    # 入口：macOS 上**两个名字**（.so 给系统的 zsh，.bundle 给 brew 的 zsh）
    have_shell=0
    [ -f "$SHELL_ENTRY" ] && have_shell=1
    [ -f "$D/lib.shell/resvg.bundle" ] && have_shell=1
    if [ "$have_shell" -eq 0 ]; then
        no zsh "没有入口（$SHELL_ENTRY）"
    else
        # **两种 zsh 都试**：它们要的模块后缀不同（编译期定的 DL_EXT）
        seen=""
        for zb in zsh /bin/zsh; do
            zbin=$(command -v "$zb" 2>/dev/null) || continue
            case " $seen " in *" $zbin "*) continue ;; esac
            seen="$seen $zbin"
            label="zsh"
            [ "$zbin" != "$(command -v zsh)" ] && label="zsh($zbin)"
            out=$(printf '%s\n' "$SVG" | "$zbin" -c "module_path=('$D/lib.shell'); zmodload resvg; resvg" 2>&1)
            out=$(strip_debug "$out")
            o=$(printf '%s' "$out" | head -c 4 | od -An -tx1 | tr -d ' \n')
            case "$o" in 89504e47) ok "$label" "PNG ✓";; *) no "$label" "$(brief "$out")";; esac
        done
        [ -n "$seen" ] || sk zsh "没装 zsh"
    fi
fi

echo "== python（PYTHONPATH，按名 import）=="
PY_ENTRY=""
for f in "$D/lib.python/resvg.abi3.so" "$D/lib.python/resvg.pyd" "$D/lib.python/resvg.so"; do
    [ -f "$f" ] && PY_ENTRY="$f" && break
done
PY=""
for c in python3 python; do command -v "$c" >/dev/null 2>&1 && { PY="$c"; break; }; done
if [ -z "$PY" ]; then sk python "没装 python"
elif [ -z "$PY_ENTRY" ]; then no python "没有入口（$D/lib.python/）"
else
    out=$(PYTHONPATH="$(winpath "$D/lib.python")" "$PY" -c "
import resvg
print(resvg.render_svg(b'''$SVG''')[:4].hex().upper())
" 2>&1)
    out=$(strip_debug "$out")
    case "$out" in 89504E47*) ok python "PNG ✓（$(basename "$PY_ENTRY")）";;
                  *) no python "$(brief "$out")";; esac
fi

echo "== node（NODE_PATH，按名 require）=="
if ! command -v node >/dev/null 2>&1; then sk node "没装 node"
elif [ ! -f "$D/lib.node/resvg.node" ]; then no node "没有入口（$D/lib.node/）"
else
    out=$(NODE_PATH="$(winpath "$D/lib.node")" node -e "
const r = require('resvg').render_svg(process.argv[1]);
console.log((Buffer.isBuffer(r) ? 'buffer:' : 'notbuffer:') + Buffer.from(r).slice(0,4).toString('hex').toUpperCase());
" "$SVG" 2>&1)
    out=$(strip_debug "$out")
    case "$out" in buffer:89504E47) ok node "PNG ✓（Buffer）";;
                  *) no node "$(brief "$out")";; esac
fi

echo "== lua（package.cpath，按名 require）=="
if [ "$SO" = ".dll" ]; then sk lua "Windows 不编 lua 桥（未定义符号过不了 PE 链接）"
elif ! command -v lua >/dev/null 2>&1; then sk lua "没装 lua"
elif [ ! -f "$D/lib.lua/resvg.so" ]; then no lua "没有入口（$D/lib.lua/）"
else
    out=$(lua -e "package.cpath = '$D/lib.lua/?.so'; local m = require('resvg'); local p = m.render_svg([[$SVG]]); local b = {string.byte(p,1,4)}; print(b[1]..','..b[2]..','..b[3]..','..b[4])" 2>&1)
    out=$(strip_debug "$out")
    case "$out" in 137,80,78,71) ok lua "PNG ✓";; *) no lua "$(brief "$out")";; esac
fi

echo "== duckdb（LOAD 全路径；2.0 起要 .duckdb_extension 与 -unsigned）=="
DUCK="${DUCKDB:-duckdb}"
if ! command -v "$DUCK" >/dev/null 2>&1; then sk duckdb "没装 duckdb（DUCKDB=<路径> 可指定）"
elif [ ! -f "$D/lib.duckdb/resvg.duckdb_extension" ]; then no duckdb "没有入口（$D/lib.duckdb/）"
else
    out=$("$DUCK" -no-agent -unsigned -noheader -list -c \
        "LOAD '$(winpath "$D/lib.duckdb/resvg.duckdb_extension")'; select hex(render_svg('$SVG'));" 2>&1)
    o=$(printf '%s' "$out" | tail -1 | cut -c1-8)
    case "$o" in 89504E47*) ok duckdb "PNG ✓（$("$DUCK" --version 2>/dev/null | head -1)）";;
                  *) no duckdb "$(brief "$out")";; esac
fi

echo "== sqlite（loader 路径，按名 .load x-resvg）=="
if ! command -v sqlite3 >/dev/null 2>&1 && [ -z "$PY" ]; then sk sqlite "没装 sqlite3"
elif [ ! -f "$SQ_ENTRY" ]; then no sqlite "没有入口（$SQ_ENTRY）"
else
    # **有些 sqlite3 没有 `.load`**（Apple 的系统 sqlite3 与 brew 的都关了
    # load_extension）⇒ 那就用 python 的 sqlite3 模块验同一件事
    if command -v sqlite3 >/dev/null 2>&1 \
       && printf ".help load\n" | sqlite3 2>&1 | grep -q "load FILE"; then
        out=$(strip_debug "$(printf ".load x-resvg\nselect hex(substr(render_svg('%s'),1,4));\n" "$SVG" \
            | with_lib "$D/lib.sqlite" sqlite3 2>&1)")
        o=$(printf '%s' "$out" | head -1)
        case "$o" in 89504E47) ok sqlite "PNG ✓（按名 .load x-resvg）";;
                      *) no sqlite "$(brief "$out")";; esac
        # 全路径也要通（不经 loader 路径）
        out=$(strip_debug "$(printf ".load '%s'\nselect hex(substr(render_svg('%s'),1,4));\n" "$(winpath "$SQ_ENTRY")" "$SVG" | sqlite3 2>&1)")
        o=$(printf '%s' "$out" | head -1)
        case "$o" in 89504E47) ok sqlite "PNG ✓（全路径）";;
                      *) no sqlite "全路径：$(brief "$out")";; esac
    elif [ -n "$PY" ]; then
        out=$("$PY" - "$SQ_ENTRY" "$SVG" 2>&1 <<'PYEOF'
import sqlite3, sys
path, svg = sys.argv[1], sys.argv[2]
c = sqlite3.connect(":memory:")
c.enable_load_extension(True)
c.load_extension(path)
print(c.execute("select hex(substr(render_svg(?),1,4))", (svg,)).fetchone()[0])
PYEOF
)
        out=$(strip_debug "$out")
        case "$out" in 89504E47*) ok sqlite "PNG ✓（这个 sqlite3 没有 .load ⇒ 用 python 的 sqlite3 模块验）";;
                      *) no sqlite "$(brief "$out")";; esac
    else
        sk sqlite "这个 sqlite3 没有 .load，也没有 python 可用"
    fi
fi

echo
echo "过 $PASS 个，败 $FAIL 个，跳过 $SKIP 个"
[ "$FAIL" -eq 0 ]
