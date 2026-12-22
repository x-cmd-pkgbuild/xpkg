#!/bin/sh
# 在 **Linux 容器**里逐宿主验 —— 本机是 macOS，Linux 的产物只能这样验。
#
# 用法：container.sh <dist 目录> <capability.json> <包测试目录> [平台]
#   例：container.sh dist/linux.arm64.0 1.0.0-dev/capability.json 1.0.0-dev/test
#
# 容器里装齐宿主：bash / zsh / sqlite3 / python3 / node / lua5.4 / duckdb 2.x，
# 然后跑**同一套**共享的逐宿主加载（断言是包自己的）。
#
# duckdb 的 CLI 在**宿主侧**先下好（GitHub 的下载在容器里经常抖），再挂进去。
set -eu

D="${1:?usage: container.sh <dist dir> <capability.json> <包测试目录> [platform]}"
SPEC="${2:?usage: container.sh <dist dir> <capability.json> <包测试目录> [platform]}"
CASE_DIR="${3:?usage: container.sh <dist dir> <capability.json> <包测试目录> [platform]}"
PLATFORM="${4:-linux/arm64}"

D="$(cd "$D" && pwd)"
SPEC="$(cd "$(dirname "$SPEC")" && pwd)/$(basename "$SPEC")"
CASE_DIR="$(cd "$CASE_DIR" && pwd)"
HERE="$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)"

DUCK_VER="${DUCK_VER:-v2.0.1}"
case "$PLATFORM" in
    linux/arm64) DUCK_ASSET="duckdb-cli-linux-arm64.tar.gz" ;;
    *)          DUCK_ASSET="duckdb-cli-linux-amd64.tar.gz" ;;
esac

CACHE="${TMPDIR:-/tmp}/xpkg-duckdb-cache"
mkdir -p "$CACHE"
if [ ! -x "$CACHE/duckdb" ]; then
    echo "==> 取 duckdb ${DUCK_VER}（${DUCK_ASSET}）"
    ( cd "$CACHE" && gh release download "$DUCK_VER" --repo duckdb/duckdb \
        --pattern "$DUCK_ASSET" --clobber >/dev/null 2>&1 ) || true
    if [ -f "$CACHE/$DUCK_ASSET" ]; then
        ( cd "$CACHE" && tar xzf "$DUCK_ASSET" )
    fi
fi

docker run --rm --platform "$PLATFORM" \
    -v "$D:/pkg:ro" -v "$SPEC:/case/capability.json:ro" -v "$CASE_DIR:/case/t:ro" \
    -v "$HERE:/xpkg-test:ro" -v "$CACHE:/duck:ro" \
    public.ecr.aws/docker/library/ubuntu:24.04 bash -c "
set -e
apt-get update -qq >/dev/null
apt-get install -y -qq zsh sqlite3 lua5.4 nodejs python3 >/dev/null

# duckdb 的 CLI（宿主侧下好挂进来的）
if [ -x /duck/duckdb ]; then
    cp /duck/duckdb /usr/local/bin/duckdb && chmod +x /usr/local/bin/duckdb
fi

sh /xpkg-test/hosts.sh /pkg /case/capability.json /case/t
"
