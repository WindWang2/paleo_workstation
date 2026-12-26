#!/usr/bin/env bash
# 方向70：增量构建基线测量——刷新 PLAN ET14「单文件改动增量 ≤60s」的实测
# 口径（BUILDING.md 原「3 目标 <1min」是 Phase 0 规模数据，当前 425+ .cpp）。
# C0/E1/E10（2026-12-08）：默认样本改为地震剖面 paint TU；成功时在 JSON 计数
# 之后追加「按 target 分组」的重编 TU / 重链摘要与原始日志路径；失败时打印
# 下一条可复制命令（E10）。
#
# 做三件事：
#   1) 确认 build 目录已全量（无改动增量构建 = no-op，否则提示先全量）；
#   2) touch 一个源文件（默认 src/ui/seismicsection/seismicsectioncanvas_paint.cpp）
#      后计时跑增量构建；
#   3) 解析 ninja 输出统计：执行步数 / 重编 TU 数 / 链接步数 / 墙钟 ms，
#      连同 TU 总数与比率写入 JSON；再按 target 列出重编 TU 与重链产物。
#
# 口径：绝对时长仅记录（跨机不可比），比率（重编 TU / 总 TU、增量步数 /
# 总步数）才是跨机可比的回归口径。JSON 追加写（默认
# build/incremental-baseline.jsonl），趋势自管。JSON 字段与顺序不变。
#
# 用法：bash tools/measure_incremental.sh [build-dir] [源文件] [输出jsonl]
#   build-dir 缺省 build；源文件缺省地震剖面 paint TU；Windows 下需在已加载
#   MSVC 环境（vcvars）的 Git Bash 里跑（或用 .\paleo-dev.ps1 measure）。
#   -h / --help 打印本用法。
set -euo pipefail
cd "$(dirname "$0")/.."

# Windows + Git Bash: usr/bin/link.exe shadows MSVC link.exe used by FreeXL custom
# commands. Prefer Hostx64 tools at the front when VCToolsInstallDir is set
# (paleo-dev.ps1 measure enters MSVC first).
if [[ -n "${VCToolsInstallDir:-}" ]]; then
  _msvc_bin="${VCToolsInstallDir}bin/Hostx64/x64"
  if [[ -x "${_msvc_bin}/link.exe" || -f "${_msvc_bin}/link.exe" ]]; then
    case ":${PATH}:" in
      *":${_msvc_bin}:"*) ;;
      *) export PATH="${_msvc_bin}:${PATH}" ;;
    esac
  fi
  unset _msvc_bin
fi

DEFAULT_SRC="src/ui/seismicsection/seismicsectioncanvas_paint.cpp"
COPY_CMD="bash tools/measure_incremental.sh build $DEFAULT_SRC build/incremental-baseline.jsonl"
PRE_LOG="/tmp/paleo-incr-pre.log"
INC_LOG="/tmp/paleo-incr.log"
RUNBOOK="docs/progress/devex.md#incremental-hello-world"

usage() {
  cat <<USAGE
用法：bash tools/measure_incremental.sh [build-dir] [源文件] [输出jsonl]

位置参数（均可省略）：
  build-dir   已用 Ninja 配置好的构建目录（默认 build）
  源文件      要 touch 的单个 .cpp，仓库根相对路径（默认 $DEFAULT_SRC）
  输出jsonl   追加写入的趋势记录（默认 <build-dir>/incremental-baseline.jsonl）

环境变量：
  PALEO_JOBS  并行度（默认 4）

抄作业（唯一一条）：
  $COPY_CMD

Windows：在已加载 MSVC 环境（vcvars / VsDevCmd）的 Git Bash 里跑同一条命令，
         或在 PowerShell 里运行 .\paleo-dev.ps1 measure（自动进 MSVC 环境并调用 Git Bash）。
失败分支与 ninja -d explain 读法：docs/progress/devex.md「增量 Hello World（C0/E1）」
USAGE
}

# 把「原样再跑一次」的命令按实际参数拼出来（含空格的参数加引号）。
quote_args() {
  local a out=""
  for a in "$@"; do
    if [[ "$a" =~ ^[A-Za-z0-9_./:=+-]+$ ]]; then out+=" $a"; else out+=" '$a'"; fi
  done
  printf '%s' "${out# }"
}

die_usage() {
  # die_usage <code> <what> [fix-lines...]
  local code="$1" what="$2"; shift 2
  {
    echo "measure_incremental: $what ($code)"
    local l
    for l in "$@"; do echo "  $l"; done
  } >&2
  exit 2
}

POSITIONAL=()
for arg in "$@"; do
  case "$arg" in
    -h|--help) usage; exit 0 ;;
    -*)
      die_usage MEASURE_UNKNOWN_OPTION "unknown option: $arg" \
        "fix: 本脚本只接受位置参数；用法如下：" \
        "  $COPY_CMD" ;;
  esac
  POSITIONAL+=("$arg")
done
if [ "${#POSITIONAL[@]}" -gt 3 ]; then
  die_usage MEASURE_TOO_MANY_ARGS "too many arguments: ${#POSITIONAL[@]} (最多 3 个位置参数)" \
    "fix: 用法如下：" \
    "  $COPY_CMD"
fi

BUILD_DIR="${POSITIONAL[0]:-build}"
SRC="${POSITIONAL[1]:-$DEFAULT_SRC}"
OUT="${POSITIONAL[2]:-$BUILD_DIR/incremental-baseline.jsonl}"
JOBS="${PALEO_JOBS:-4}"
case "$JOBS" in
  ''|*[!0-9]*|0) die_usage MEASURE_BAD_JOBS "PALEO_JOBS must be a positive integer: $JOBS" \
                   "fix: 例如 PALEO_JOBS=4 $COPY_CMD" ;;
esac

# 墙钟：GNU date 支持 %s%3N；Git Bash / 部分 busybox 没有毫秒，退到 python 或整秒。
now_ms() {
  local t
  t="$(date +%s%3N 2>/dev/null || true)"
  if [[ "$t" =~ ^[0-9]{13,}$ ]]; then
    printf '%s' "$t"
    return
  fi
  if command -v python3 >/dev/null 2>&1; then
    python3 -c 'import time; print(int(time.time()*1000))' 2>/dev/null && return
  fi
  if command -v python >/dev/null 2>&1; then
    python -c 'import time; print(int(time.time()*1000))' 2>/dev/null && return
  fi
  printf '%s' "$(( $(date +%s) * 1000 ))"
}

RERUN="bash tools/measure_incremental.sh $(quote_args "$BUILD_DIR" "$SRC" "$OUT")"

if ! command -v cmake >/dev/null 2>&1; then
  die_usage MEASURE_CMAKE_MISSING "cmake not found in PATH" \
    "fix: 把 CMake 加到 PATH。Windows 推荐 .\\paleo-dev.ps1 measure（会先进入 MSVC 环境），或在已加载 vcvars 的 Git Bash 里重跑：" \
    "  $COPY_CMD"
fi
if ! command -v ninja >/dev/null 2>&1; then
  die_usage MEASURE_NINJA_MISSING "ninja not found in PATH" \
    "fix: measure 只支持 Ninja 生成器，且 ninja 必须在 PATH 上。Windows 推荐 .\\paleo-dev.ps1 measure，或先进入 VsDevCmd / vcvars 再跑：" \
    "  $COPY_CMD"
fi

if [ ! -f "$SRC" ]; then
  die_usage MEASURE_SRC_NOT_FOUND "source not found: $SRC" \
    "fix: 第 2 个位置参数是要 touch 的 .cpp（仓库根相对路径），例如：" \
    "  $COPY_CMD" \
    "docs: $RUNBOOK"
fi
if [ ! -f "$BUILD_DIR/build.ninja" ]; then
  if [ -f "$BUILD_DIR/CMakeCache.txt" ]; then
    gen=$(sed -n 's/^CMAKE_GENERATOR:INTERNAL=//p' "$BUILD_DIR/CMakeCache.txt" | head -1)
    die_usage MEASURE_BUILD_NOT_NINJA "build dir is configured but has no build.ninja: $BUILD_DIR (generator: ${gen:-unknown})" \
      "fix: measure 只支持 Ninja 生成器。新建 Ninja 构建目录并全量一次：" \
      "  cmake -S . -B build-ninja -G Ninja -DCMAKE_BUILD_TYPE=RelWithDebInfo && cmake --build build-ninja --parallel $JOBS" \
      "  bash tools/measure_incremental.sh build-ninja $DEFAULT_SRC build-ninja/incremental-baseline.jsonl" \
      "docs: $RUNBOOK"
  fi
  die_usage MEASURE_BUILD_NOT_CONFIGURED "build dir not configured: $BUILD_DIR" \
    "fix: 先配置并全量构建一次（Linux: ./paleo-dev build；Windows: .\\paleo-dev.ps1 build），再跑：" \
    "  $COPY_CMD" \
    "docs: $RUNBOOK"
fi

# ninja 总步数（全图，含 phony）：ET14 比率分母。
total_steps=$(ninja -C "$BUILD_DIR" -t targets all 2>/dev/null | wc -l)
total_tu=$(find src -name '*.cpp' | wc -l)

echo "== preflight: no-op incremental build (must be up to date) =="
cmake --build "$BUILD_DIR" --parallel "$JOBS" > "$PRE_LOG" 2>&1 || {
  cat "$PRE_LOG" >&2
  die_usage MEASURE_PREFLIGHT_BUILD_FAILED "preflight build failed (see $PRE_LOG)" \
    "fix: 先修复上面日志里的编译/链接错误（必要时 cmake --build $BUILD_DIR），再原样重跑：" \
    "  $RERUN"
}
# [0/N] 是 glob 重扫/顺序声明（CONFIGURE_DEPENDS 的 Re-checking），非构建步。
# paleo_pi_supply / paleo_pi_runtime 是 add_custom_target：Ninja 每次都执行
#（校验并暂存捆绑的 Pi 运行时），不代表编译产物欠账。连续重跑也会出现这两步，
# 不能据此判 MEASURE_TREE_NOT_SETTLED。
ALWAYS_RUN_RE='prepare-pi-runtime\.cmake|Verifying and staging the bundled Pi runtime'
pre_matches=$(grep -E '^\[[1-9][0-9]*/' "$PRE_LOG" | grep -vE "$ALWAYS_RUN_RE" || true)
if [ -n "$pre_matches" ]; then
  die_usage MEASURE_TREE_NOT_SETTLED "build tree was not up to date; the preflight build settled it" \
    "why: 预检本身把欠着的输出构建掉了（常见于上一次构建中断、切分支/拉代码后、CONFIGURE_DEPENDS 重扫）" \
    "side effects: preflight built pending outputs (see $PRE_LOG)" \
    "fix: 原样再跑一次同一条 measure（这次预检应为 no-op）：" \
    "  $RERUN" \
    "if it repeats: 见 $RUNBOOK 「预检反复红」"
fi

echo "== touch $SRC + timed incremental build (-j$JOBS) =="
touch "$SRC"
start=$(now_ms)
cmake --build "$BUILD_DIR" --parallel "$JOBS" > "$INC_LOG" 2>&1 || {
  cat "$INC_LOG" >&2
  die_usage MEASURE_INCREMENTAL_BUILD_FAILED "incremental build failed (see $INC_LOG)" \
    "fix: 先修复上面日志里的编译/链接错误，再原样重跑：" \
    "  $RERUN"
}
wall_ms=$(( $(now_ms) - start ))

# 只看 ninja 的步骤行 "[i/N] ..."；去掉可能的 CR 与 ANSI 颜色。
STEP_RE='^\[[1-9][0-9]*/[0-9]+\] '
steps=$(grep -E "$STEP_RE" "$INC_LOG" | grep -vE "$ALWAYS_RUN_RE" | grep -c . || true)
tus=$(grep -cE "${STEP_RE}Building CXX object " "$INC_LOG" || true)
# 链接步：CMake 的 "Linking ..." 描述覆盖 Unix (.a/.so) 与 MSVC (.lib/.dll/.exe)。
# 另计入不带 "Linking" 字样但产物是 .a/.lib 静态库的步骤行（防御不同生成器措辞）。
LINK_RE="${STEP_RE}(.*Linking |.*(^|[ /\\\\])[^ /\\\\]*\.(a|lib)[[:space:]]*$)"
links=$(grep -cE "$LINK_RE" "$INC_LOG" || true)

mkdir -p "$(dirname "$OUT")"
printf '{"date":"%s","source":"%s","tu_total":%d,"ninja_targets":%d,"steps_run":%d,"tu_recompiled":%d,"link_steps":%d,"wall_ms":%d,"tu_ratio":%.6f,"step_ratio":%.6f,"jobs":%s,"uname":"%s"}\n' \
  "$(date -Iseconds)" "$SRC" "$total_tu" "$total_steps" "$steps" "$tus" "$links" \
  "$wall_ms" "$(awk -v a="$tus" -v b="$total_tu" 'BEGIN{ if (b==0) print 0; else print a/b }')" \
  "$(awk -v a="$steps" -v b="$total_steps" 'BEGIN{ if (b==0) print 0; else print a/b }')" \
  "$JOBS" "$(uname -srm | tr ' ' '_')" >> "$OUT"

echo "== done =="
tail -1 "$OUT"
echo "ratios: tu $tus/$total_tu, steps $steps/$total_steps (absolute wall ${wall_ms}ms is machine-local, recorded only)"

# ---- E1：按 target 分组的重编 TU / 重链摘要 ----
# 解析规则（CMake Ninja 生成器描述行）：
#   [i/N] Building CXX object <dir>/CMakeFiles/<target>.dir/<src>.o|.obj   → 重编 TU
#   [i/N] Linking CXX static library|shared library|executable|module <out> → 重链
# 路径分隔符 / 与 \ 都接受（MSVC 日志可能用 \）。
SUMMARY=$(awk -v step_re="$STEP_RE" '
  { sub(/\r$/, "") }
  $0 !~ step_re { next }
  {
    line = $0
    sub(step_re, "", line)
    norm = line
    gsub(/\\/, "/", norm)
  }
  norm ~ /^Building CXX object / {
    obj = norm; sub(/^Building CXX object /, "", obj)
    tgt = "(unknown target)"; src = obj
    if (match(obj, /CMakeFiles\/[^\/]+\.dir\//)) {
      pre = substr(obj, 1, RSTART - 1)
      mid = substr(obj, RSTART, RLENGTH)
      post = substr(obj, RSTART + RLENGTH)
      sub(/^CMakeFiles\//, "", mid); sub(/\.dir\/$/, "", mid)
      tgt = mid
      sub(/\.(o|obj)$/, "", post)
      sub(/\/$/, "", pre)
      src = (pre == "" ? post : pre "/" post)
    }
    print "TU\t" tgt "\t" src
    next
  }
  norm ~ /^Linking / {
    rest = norm; sub(/^Linking /, "", rest)
    lang = rest; sub(/ .*/, "", lang)
    rest2 = rest; sub(/^[^ ]+ /, "", rest2)
    kind = ""; out = rest2
    n = split("static library|shared library|shared module|module library|executable", kinds, "|")
    for (i = 1; i <= n; i++) {
      k = kinds[i]
      if (index(rest2, k " ") == 1) { kind = k; out = substr(rest2, length(k) + 2); break }
    }
    if (kind == "") { kind = "link"; out = rest2 }
    base = out; sub(/^.*\//, "", base)
    tgt = base
    sub(/\.(exe|dll|lib|a|so|dylib)(\.[0-9.]+)?$/, "", tgt)
    if (tgt ~ /^lib/ && base ~ /\.(a|so|dylib)(\.[0-9.]+)?$/) sub(/^lib/, "", tgt)
    print "LINK\t" tgt "\t" kind "\t" out
    next
  }
  { print "OTHER\t-\t" norm }
' "$INC_LOG")

print_group() {
  # print_group <kind-tag>：按 target 分组打印，保持首次出现顺序
  local tag="$1" t
  local -a order=()
  local -A seen=()
  while IFS=$'\t' read -r kind t _; do
    [ "$kind" = "$tag" ] || continue
    if [ -z "${seen[$t]:-}" ]; then seen[$t]=1; order+=("$t"); fi
  done <<< "$SUMMARY"
  for t in "${order[@]}"; do
    local n
    n=$(awk -F'\t' -v tag="$tag" -v t="$t" '$1 == tag && $2 == t' <<< "$SUMMARY" | wc -l)
    echo "  $t ($n)"
    awk -F'\t' -v tag="$tag" -v t="$t" '
      $1 == tag && $2 == t {
        if (tag == "LINK") printf "    - %s  %s\n", $3, $4
        else printf "    - %s\n", $3
      }' <<< "$SUMMARY"
  done
}

tu_n=$(awk -F'\t' '$1 == "TU"' <<< "$SUMMARY" | grep -c . || true)
link_n=$(awk -F'\t' '$1 == "LINK"' <<< "$SUMMARY" | grep -c . || true)
other_n=$(awk -F'\t' '$1 == "OTHER"' <<< "$SUMMARY" | grep -c . || true)

echo
echo "== 增量摘要（按 target 分组）=="
echo "touch: $SRC"
echo "重编 TU: $tu_n"
if [ "$tu_n" -gt 0 ]; then print_group TU; else echo "  （无——touch 的源文件没有触发任何 CXX 编译，检查它是否在该构建树的目标里）"; fi
echo "重链: $link_n"
if [ "$link_n" -gt 0 ]; then print_group LINK; else echo "  （无）"; fi
if [ "$other_n" -gt 0 ]; then
  echo "其它步骤（moc/uic/rcc/代码生成等）: $other_n"
  awk -F'\t' '$1 == "OTHER" { print "    - " $3 }' <<< "$SUMMARY"
fi
echo "原始日志: $INC_LOG （预检: $PRE_LOG）"
echo "jsonl: $OUT"

# 下一步提示：挑一个重链产物给 explain（优先 paleo_ui 的静态库）。
explain_out=$(awk -F'\t' '$1 == "LINK" && $2 == "paleo_ui" { print $4; exit }' <<< "$SUMMARY")
[ -n "$explain_out" ] || explain_out=$(awk -F'\t' '$1 == "LINK" { print $4; exit }' <<< "$SUMMARY")
[ -n "$explain_out" ] || explain_out="<输出>"
echo "下一步: 若上面列出的重编/重链范围超出预期（构建是绿的但增量无感），查它为什么被重做："
echo "  ninja -C $BUILD_DIR -d explain $explain_out"
echo "  （看真实构建的 explain；不要用 ninja -n 当增量证据。分支说明见 $RUNBOOK）"
