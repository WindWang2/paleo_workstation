#!/usr/bin/env bash
# 构建期优化实验（goal/perf-systematize 簇4）：-O3 / LTO vs 现状 -O2。
# 同一 scratch build 三口径对比：
#   .build/<preset> 现状 RelWithDebInfo -O2（基线，已存在）
#   build-x-o3  RelWithDebInfo -O3
#   build-x-lto RelWithDebInfo -O2 + -flto=8（链接期优化）
# 基准面：paleo_selfcheck perf --json（数据层基准组）+ 启动分段
# （measure_startup.sh——loader 段是 LTO 的理论收益面）。
# 产出：/tmp/buildopt_results/{o3,lto}/{perf.json,startup.json,startup_report.json}
# 构建树固定落在仓库外 scratch（PALEO_BUILDOPT_ROOT，默认系统临时目录），
# 不在仓库内新建 build-* 目录（AGENTS「统一构建入口」）。
set -euo pipefail

# 审计 01 L1：不再写死开发机路径——PALEO_ROOT / QGIS_PREFIX 可覆盖，默认取本仓库。
ROOT="${PALEO_ROOT:-$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd)}"
PREFIX="${QGIS_PREFIX:-$ROOT/vendor/superbuild/prefix}"
OUT="${PALEO_BUILDOPT_OUT:-/tmp/buildopt_results}"
BUILD_ROOT="${PALEO_BUILDOPT_ROOT:-${TMPDIR:-/tmp}/paleo-buildopt}"
mkdir -p "$OUT/o3" "$OUT/lto" "$BUILD_ROOT"
failures=0

config_build() { # $1=builddir  $2=extra-cxxflags  $3=extra-linkflags
  if ! cmake -S "$ROOT" -B "$BUILD_ROOT/$1" \
    -DCMAKE_BUILD_TYPE=RelWithDebInfo \
    -DQGIS_PREFIX="$PREFIX" \
    -DCMAKE_CXX_FLAGS_RELWITHDEBINFO="-O2 -g $2" \
    -DCMAKE_EXE_LINKER_FLAGS_RELWITHDEBINFO="$3" \
    > "$OUT/$1-configure.log" 2>&1; then
    echo "[$(date +%T)] $1 CONFIGURE FAILED（日志 $OUT/$1-configure.log）" >&2
    exit 1
  fi
}

echo "[$(date +%T)] configure o3"
config_build build-x-o3 "-O3" ""
echo "[$(date +%T)] configure lto"
config_build build-x-lto "-flto=8 -ffat-lto-objects" "-flto=8"

for pair in "o3 build-x-o3" "lto build-x-lto"; do
  set -- $pair
  name=$1; dir=$2
  echo "[$(date +%T)] build $name"
  built=0
  for attempt in 1 2 3; do
    # 本机工具链偶发 ICE/ld 崩：重试续传（BUILDING.md 口径）
    if cmake --build "$BUILD_ROOT/$dir" -j8 --target paleo_selfcheck paleo \
        > "$OUT/$name-build.log" 2>&1; then
      built=1
      break
    fi
    echo "[$(date +%T)] $name build attempt $attempt failed — retry"
    sleep 5
  done
  if [ "$built" -ne 1 ] || [ ! -x "$BUILD_ROOT/$dir/paleo_selfcheck" ] || [ ! -x "$BUILD_ROOT/$dir/bin/paleo" ]; then
    echo "[$(date +%T)] $name BUILD FAILED（如实记录）" >&2
    tail -5 "$OUT/$name-build.log" > "$OUT/$name-FAILED.txt"
    failures=$((failures + 1))
    continue
  fi
  echo "[$(date +%T)] bench $name"
  if ! QGIS_PREFIX_PATH="$PREFIX" "$BUILD_ROOT/$dir/paleo_selfcheck" perf --json "$OUT/$name/perf.json" \
      > "$OUT/$name/perf-stdout.log" 2>&1; then
    echo "[$(date +%T)] $name perf bench FAILED" >&2
    failures=$((failures + 1))
  fi
  if ! QGIS_PREFIX_PATH="$PREFIX" QT_QPA_PLATFORM=offscreen \
      "$ROOT/tools/measure_startup.sh" "$BUILD_ROOT/$dir/bin/paleo" 7 "$OUT/$name/startup.json" \
      > "$OUT/$name/startup_report.json" 2> "$OUT/$name/startup-stderr.log"; then
    echo "[$(date +%T)] $name startup bench FAILED" >&2
    failures=$((failures + 1))
  fi
  cp "$OUT/$name/startup_report.json" "$OUT/$name/startup_report_copy.json" 2>/dev/null || true
done
if [ "$failures" -ne 0 ]; then
  echo "[$(date +%T)] DONE with $failures failure(s)" >&2
  exit 1
fi
echo "[$(date +%T)] DONE — 基线（.build/<preset>）的对照数据由主会话补跑"
