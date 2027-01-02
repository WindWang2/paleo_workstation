#!/usr/bin/env python3
# legacy `QString *error` 错误 API 防增长闸（#982 批7）。
#
# 用法：
#   check_error_api.py [--strict]              # 对照基线只缩不涨
#   check_error_api.py --emit-baseline         # 按当前树重写基线（review 后提交）
#   check_error_api.py --selftest              # 内置正/反夹具
# 退出码：0 通过；1 有违规（--strict 另含可收紧/可收缩条目）；2 参数/环境错。
#
# 扫描面与口径（批7设计笔记裁决）：
#   - 只扫生产层 src/**/*.h，排除 src/selfcheck/**；tests/tools/vendor 不扫。
#     头文件是跨对象/跨层 API 面；.cpp 定义多数是同一签名的重复承载，且混入
#     TU 内 helper，不能作为本闸口径。
#   - 违规点位 = 括号内 mutable `QString *` 参数，参数名是明确错误文案载体：
#     error/err/errorMsg/errorMessage/errorOut/ioError/parseError 等。
#   - 不计 `const QString *error`（输入/只读指针），不计 errorCode/errCode
#     （结构化码载体），暂不纳入语义更宽泛的 reason/why/message。
#   - 注释与字符串先剥离；结构体成员等非括号语境不计。
#
# 基线 tools/error-api-baseline.txt：`<src 相对路径>:<冻结点数>`。语义同
# qgs-audit/qgis-spread 的初冻机制（非 layering-baseline 的归零纪律）：
#   - baseline 外的新文件/新点位 → FAIL；
#   - 已册文件点数增加 → FAIL；
#   - 已册文件点数减少但仍非零 → NOTE 可收紧，--strict 红（强制下调计数）；
#   - 文件点数归零或文件消失 → NOTE 可收缩，--strict 红（强制删行）；
#   - baseline 非空不判红（现状冻结）；收敛一批下调/删除一批。
# 计数口径无法识别「同文件同 count 替换」（迁一个又新增一个）；该残余风险
# 由 review 纪律与后续错误政策迁移批兜底。

import bisect
import re
import sys
import tempfile
from collections import Counter
from pathlib import Path

from check_module_sources import CPP_HEADER_EXTENSIONS

for _s in (sys.stdout, sys.stderr):
    try:
        if _s and hasattr(_s, "reconfigure"):
            _s.reconfigure(encoding="utf-8", errors="replace")
    except (ValueError, OSError):
        pass

REPO = Path(__file__).resolve().parents[1]
BASELINE = REPO / "tools" / "error-api-baseline.txt"
EXCLUDED_TOP_DIRS = {"selfcheck"}

_CODE_ONLY_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)
_QSTRING_PTR_RE = re.compile(
    r"\bQString\s*\*\s*(?:const\s*)?([A-Za-z_]\w*)\b")
_PAREN_RE = re.compile(r"[()]")
_TOKEN_RE = re.compile(r"[A-Z]+(?![a-z0-9])|[A-Z][a-z0-9]*|[a-z0-9]+")
_CONTROL_BEFORE_PAREN = {
    "if", "for", "while", "switch", "catch", "sizeof", "alignof",
    "decltype", "static_assert", "return", "throw",
}


def strip_comments_and_strings(text):
    """注释与字符串字面整体替换为空白（保留换行，行号不漂移）。"""
    return _CODE_ONLY_RE.sub(
        lambda m: re.sub(r"[^\n]", " ", m.group()), text)


def identifier_tokens(name):
    """粗略拆分 snake/camel 标识符，用于识别 err/error 语义段。"""
    tokens = []
    for part in name.split("_"):
        tokens.extend(m.group(0).lower() for m in _TOKEN_RE.finditer(part))
    return tokens


def is_error_text_param(name):
    """参数名是否明确是 legacy 错误文案出参。

    采用保守口径：err/error 必须是独立 snake/camel 语义段；全小写连写时
    接受 error 前缀/后缀（如 parseerror/ioerror），但不把 `stderr` 这类
    err 结尾词当作错误出参。`*errorCode` 是结构化码载体，明确排除。
    """
    lower = name.lower()
    compact = lower.replace("_", "")
    if "errorcode" in compact or "errcode" in compact:
        return False
    tokens = identifier_tokens(name)
    for i, tok in enumerate(tokens):
        if tok not in ("err", "error"):
            continue
        if i + 1 < len(tokens) and tokens[i + 1] == "code":
            return False
        return True
    if lower.startswith("error") or lower.endswith("error"):
        return True
    if lower.startswith(("errmsg", "errstr")):
        return True
    return False


def paren_index(text):
    """返回括号区间表与按开括号索引的闭括号表。

    C++ 头文件不是完整预处理后的翻译单元；这里只做词法括号配对。该口径
    足以排除结构体成员等非参数语境，控制语句括号在调用处再按属主词排除。
    """
    stack = []
    intervals = []
    for m in _PAREN_RE.finditer(text):
        if m.group() == "(":
            stack.append(m.start())
        elif stack:
            start = stack.pop()
            intervals.append((start, m.start()))
    opens = sorted(o for o, _ in intervals)
    close_by_open = dict(intervals)
    return opens, close_by_open


def containing_paren(opens, close_by_open, pos):
    """pos 落在哪个已配对括号内；没有则 None。"""
    idx = bisect.bisect_right(opens, pos) - 1
    while idx >= 0:
        open_pos = opens[idx]
        close_pos = close_by_open[open_pos]
        if open_pos < pos < close_pos:
            return open_pos, close_pos
        idx -= 1
    return None


def token_before(text, pos):
    """pos 前紧邻的 ASCII-ish 标识符；中间只有空白时仍视作紧邻。"""
    i = pos - 1
    while i >= 0 and text[i].isspace():
        i -= 1
    end = i + 1
    while i >= 0 and (text[i].isalnum() or text[i] == "_"):
        i -= 1
    return text[i + 1:end]


def scan_header(path):
    """扫描单个头文件 → [(line, name)] legacy 错误文案出参点位。"""
    try:
        raw = path.read_text(encoding="utf-8", errors="replace")
    except OSError:
        return []
    text = strip_comments_and_strings(raw)
    opens, close_by_open = paren_index(text)
    line_starts = [0]
    line_starts.extend(m.end() for m in re.finditer("\n", text))
    hits = []
    for m in _QSTRING_PTR_RE.finditer(text):
        name = m.group(1)
        if not is_error_text_param(name):
            continue
        # `const QString *error` 是只读输入指针，不是 legacy 错误出参。
        if token_before(text, m.start()) == "const":
            continue
        paren = containing_paren(opens, close_by_open, m.start())
        if paren is None:
            continue
        owner = token_before(text, paren[0])
        if owner in _CONTROL_BEFORE_PAREN:
            continue
        line = bisect.bisect_right(line_starts, m.start())
        hits.append((line, name))
    return hits


def iter_headers(root):
    """生产层 src 下全部 C/C++ 头（F9-4 统一扩展名词表），排除 selfcheck 测试壳。"""
    src = root / "src"
    if not src.is_dir():
        return
    for top in sorted((p for p in src.iterdir() if p.is_dir()), key=lambda p: p.name):
        if top.name in EXCLUDED_TOP_DIRS:
            continue
        for path in sorted(top.rglob("*")):
            if path.is_file() and path.suffix in CPP_HEADER_EXTENSIONS:
                yield path


def collect_hits(root):
    """→ {src/相对路径: [(line, name), ...]}（只含有点位文件）。"""
    out = {}
    for path in iter_headers(root):
        rel = str(path.relative_to(root)).replace("\\", "/")
        hits = scan_header(path)
        if hits:
            out[rel] = hits
    return out


def load_baseline(path):
    """→ (entries, errors)；entries = {path: frozen_count}。"""
    entries = {}
    errors = []
    path = Path(path)
    if not path.is_file():
        return entries, errors
    for lineno, raw in enumerate(path.read_text(encoding="utf-8").splitlines(), 1):
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        if ":" not in line:
            errors.append(f"{lineno}: 缺少 ':<count>'：{line}")
            continue
        rel, count_text = line.rsplit(":", 1)
        if not rel.startswith("src/") or ".." in rel.split("/") or "\\" in rel:
            errors.append(f"{lineno}: 非规范化 src/ 相对路径：{rel}")
            continue
        if not count_text.isdigit() or int(count_text) <= 0:
            errors.append(f"{lineno}: 冻结点数必须是正整数：{line}")
            continue
        if rel in entries:
            errors.append(f"{lineno}: 重复基线行：{rel}")
            continue
        entries[rel] = int(count_text)
    return entries, errors


def _distribution(hits):
    by_dir = Counter()
    points = Counter()
    for rel, items in hits.items():
        top = rel.split("/")[1]
        by_dir[top] += 1
        points[top] += len(items)
    return by_dir, points


def emit_baseline(root=REPO, baseline_path=BASELINE):
    hits = collect_hits(root)
    by_dir, points = _distribution(hits)
    total_files = len(hits)
    total_points = sum(len(v) for v in hits.values())
    dist = "；".join(
        f"{d} {by_dir[d]} 文件/{points[d]} 点" for d in sorted(by_dir))
    lines = [
        "# error-api-baseline —— legacy QString* 错误文案出参 API 现状冻结清单",
        "#（#982 批7，tools/check_error_api.py 生成；不得补登新增或上调计数，",
        "# 迁移收敛只允许按实测下调/删除行）。",
        "# 口径：生产层 src/**/*.h（排除 src/selfcheck/**）中，括号内 mutable",
        "# `QString *` 参数且参数名为 error/err/errorMessage/ioError 等明确错误",
        "# 文案载体的签名点位计数。errorCode/errCode 是结构化码载体不计；",
        "# reason/why/message 语义混杂，批7暂不纳入。注释/字符串与非括号语境不计。",
        "# 语义（初冻基线，与 qgs-audit/qgis-spread 同族，不是 layering-baseline 的",
        "# 归零纪律）：",
        "#   - baseline 外新增文件或点位 → FAIL；",
        "#   - 已册文件点数增加 → FAIL；",
        "#   - 点数减少但仍非零 → NOTE 可收紧，--strict 红（强制下调计数）；",
        "#   - 点数归零/文件消失 → NOTE 可收缩，--strict 红（强制删行）；",
        "#   - baseline 非空不判红（现状冻结），收敛一批下调/删除一批。",
        "# 计数口径无法识别同文件同 count 替换（迁一个又新增一个）；该残余风险",
        "# 由 review 纪律与后续错误政策迁移批兜底。",
        "# 初冻归因：#982 批1实测主方言仍在涨，批6第一条 workflow caller 已消费",
        "# Result，批7按接续点冻结存量，防止迁移期间新 legacy 错误通道继续滋生。",
        "# 初冻基线：master 71f8197e（2026-12-14，批7开 PR 前 rebase 后的现状冻结）。",
        "# 上游演进归因：#1264（#978 批5）在闸门引入前提取编辑版本保存状态机，",
        "# MappingEditingVersionService 为保持既有 saveEditingVersion 契约新增 1 个",
        "# 同族 legacy 点位；这是并行上游结构性增长，不是本批补登新增换绿。",
        f"# 条目数：{total_files} 文件 / {total_points} 点位；分层分布：",
    ]
    lines.extend(
        f"#   {d} {by_dir[d]} 文件/{points[d]} 点" for d in sorted(by_dir))
    lines.extend(f"{rel}:{len(hits[rel])}" for rel in sorted(hits))
    Path(baseline_path).write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")
    print(f"baseline written: {baseline_path}（{total_files} 文件 / "
          f"{total_points} 点位；{dist}）")
    return 0


def run_check(root=REPO, baseline_path=BASELINE, strict=False):
    hits = collect_hits(root)
    baseline, baseline_errors = load_baseline(baseline_path)
    for err in baseline_errors:
        print(f"FAIL baseline 格式错误：{err}")

    new_files = []
    grown = []
    tighten = []
    residue_files = 0
    residue_points = 0
    for rel, items in sorted(hits.items()):
        cur = len(items)
        frozen = baseline.get(rel)
        if frozen is None:
            new_files.append((rel, cur, items))
        elif cur > frozen:
            grown.append((rel, cur, frozen, items))
        elif cur < frozen:
            tighten.append((rel, cur, frozen))
        else:
            residue_files += 1
            residue_points += cur

    current_paths = set(hits)
    shrink = sorted(rel for rel in baseline if rel not in current_paths)

    for rel, count, items in new_files:
        detail = ", ".join(f"{line}:{name}" for line, name in items[:8])
        if len(items) > 8:
            detail += f", …共 {count} 点"
        print(f"FAIL {rel} 新增 legacy QString* 错误文案出参 API {count} 点"
              f"（{detail}）——新跨层错误契约应返回 paleo::Result/结构化错误，"
              f"不得继续扩大 message-only 出参主方言")
    for rel, cur, frozen, items in grown:
        detail = ", ".join(f"{line}:{name}" for line, name in items[:8])
        if len(items) > 8:
            detail += f", …共 {cur} 点"
        print(f"FAIL {rel} legacy error API 点位 {cur} > baseline 冻结 {frozen}"
              f"（{detail}）——已册文件内继续新增同样违规；迁移到 Result 或收敛，"
              f"不得上调 baseline 换绿")
    for rel, cur, frozen in tighten:
        print(f"NOTE {rel} 当前 {cur} 点 < baseline 冻结 {frozen}——可收紧，"
              f"请把 tools/error-api-baseline.txt 该行改为 {rel}:{cur}")
    for rel in shrink:
        print(f"NOTE baseline 可收缩：{rel}（该文件已无冻结口径点位，请删除该行）")

    by_dir, points = _distribution(hits)
    total_files = len(hits)
    total_points = sum(len(v) for v in hits.values())
    baseline_points = sum(baseline.values())
    dist = "；".join(
        f"{d} {by_dir[d]} 文件/{points[d]} 点" for d in sorted(by_dir))
    if not dist:
        dist = "无"
    print(f"error-api：legacy QString* 错误出参头文件点位 {total_points}"
          f"（{total_files} 文件；{dist}）；baseline {len(baseline)} 文件/"
          f"{baseline_points} 点，残留 {residue_files} 文件/{residue_points} 点，"
          f"新增文件 {len(new_files)}，超冻结 {len(grown)}，可收紧 {len(tighten)}，"
          f"可收缩 {len(shrink)}——初冻、只缩不涨。")

    if baseline_errors:
        print("\nbaseline 格式错误必须先修复；不允许靠坏行静默改变冻结面。")
        return 1
    if new_files or grown:
        print("\n新增/增长须迁移到 paleo::Result 结构化错误契约；只有迁移存量导致"
              "点数下降时才下调或删除 baseline 行，不许补登新增换绿。")
        return 1
    if strict and (tighten or shrink):
        print(f"\n--strict：error-api baseline 有 {len(tighten)} 条可收紧、"
              f"{len(shrink)} 条可收缩——收敛后同步下调/删除再合入。")
        return 1
    return 0


def selftest():
    """临时树夹具：正例/反例/别名/const/注释/成员/基线三态。"""
    import contextlib
    import io

    failures = 0
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        baseline = root / "error-api-baseline.txt"

        def put(rel, text):
            path = root / rel
            path.parent.mkdir(parents=True, exist_ok=True)
            path.write_text(text, encoding="utf-8", newline="\n")

        def rc(strict=False):
            buf = io.StringIO()
            with contextlib.redirect_stdout(buf):
                result = run_check(root=root, baseline_path=baseline, strict=strict)
            return result, buf.getvalue()

        put("src/workflow/api.h",
            "// 层：功能\n"
            "#pragma once\n"
            "#include <functional>\n"
            "class QString;\n"
            "bool save(const QString &path, QString *error = nullptr);\n"
            "bool load(const QString &path,\n"
            "          QString *errorMessage = nullptr);\n"
            "using ReadFn = std::function<bool(const QString&, QString *ioError)>;\n")
        put("src/io/legacy_alias.h",
            "// 层：数据\n"
            "#pragma once\n"
            "class QString;\n"
            "bool parse(const QString &path, QString *lastError = nullptr);\n")
        put("src/io/legacy.hpp",
            "// 层：数据\n"
            "#pragma once\n"
            "class QString;\n"
            "bool loadHpp(const QString &path, QString *error = nullptr);\n")
        put("src/io/clean.h",
            "// 层：数据\n"
            "#pragma once\n"
            "class QString;\n"
            "struct MemberOnly { QString *error = nullptr; };\n"
            "bool inputOnly(const QString *error);\n"
            "bool coded(QString *errorCode = nullptr);\n"
            "bool diagnostic(QString *reason = nullptr, QString *why = nullptr);\n"
            "// bool commented(QString *error);\n"
            "inline bool literal() { return QStringLiteral(\"QString *error\").isEmpty(); }\n")
        put("src/selfcheck/ignored.h",
            "#pragma once\nclass QString;\nbool testOnly(QString *error);\n")

        hits = collect_hits(root)
        expected = {
            "src/workflow/api.h": 3,
            "src/io/legacy_alias.h": 1,
            "src/io/legacy.hpp": 1,
        }
        actual = {rel: len(items) for rel, items in hits.items()}
        if actual != expected:
            print(f"SELFTEST FAIL scan: 实得 {actual}，期望 {expected}")
            failures += 1
        if any(name == "errorCode" for items in hits.values() for _line, name in items):
            print("SELFTEST FAIL scan: errorCode 结构化码载体不得计入")
            failures += 1

        # 空基线 + 新增点位 → 红，并报告新增文件。
        baseline.write_text("# empty\n", encoding="utf-8")
        result, out = rc()
        if result != 1 or "新增 legacy QString* 错误文案出参 API" not in out:
            print("SELFTEST FAIL gate: 基线外新点位必须红")
            failures += 1

        # 精确冻结 → 普通/strict 双绿。
        baseline.write_text(
            "src/io/legacy_alias.h:1\nsrc/io/legacy.hpp:1\nsrc/workflow/api.h:3\n",
            encoding="utf-8")
        result, out = rc()
        strict_result, strict_out = rc(strict=True)
        if result != 0 or strict_result != 0:
            print(f"SELFTEST FAIL gate: 命中基线应双绿（normal={result}, strict={strict_result}）")
            failures += 1

        # 已册文件新增一个点位 → 超冻结红。
        put("src/workflow/api.h",
            "// 层：功能\n#pragma once\nclass QString;\n"
            "bool save(const QString &path, QString *error = nullptr);\n"
            "bool load(const QString &path, QString *errorMessage = nullptr);\n"
            "using ReadFn = std::function<bool(const QString&, QString *ioError)>;\n"
            "bool extra(QString *parseError = nullptr);\n")
        result, out = rc()
        if result != 1 or "超冻结" not in out:
            print("SELFTEST FAIL gate: 已册文件点位增加必须红")
            failures += 1

        # 点数下降但仍非零 → 非 strict 绿、strict 红（强制收紧计数）。
        put("src/workflow/api.h",
            "// 层：功能\n#pragma once\nclass QString;\n"
            "bool save(const QString &path, QString *error = nullptr);\n"
            "bool load(const QString &path, QString *errorMessage = nullptr);\n"
            "using ReadFn = std::function<bool(const QString&, QString *reason)>;\n")
        # 注：std::function 行缺少 functional include 不影响词法扫描；本夹具只验口径。
        result, out = rc()
        strict_result, strict_out = rc(strict=True)
        if result != 0 or strict_result != 1 or "可收紧" not in strict_out:
            print("SELFTEST FAIL gate: 点数下降应 NOTE 可收紧且 strict 红")
            failures += 1

        # 全部清零/文件消失 → strict 红（强制删行）。
        put("src/workflow/api.h", "// 层：功能\n#pragma once\n")
        put("src/io/legacy_alias.h", "// 层：数据\n#pragma once\n")
        result, out = rc()
        strict_result, strict_out = rc(strict=True)
        if result != 0 or strict_result != 1 or "可收缩" not in strict_out:
            print("SELFTEST FAIL gate: 归零条目应 NOTE 可收缩且 strict 红")
            failures += 1

        # 坏基线不能静默变绿。
        baseline.write_text("src/io/legacy_alias.h:not-a-count\n", encoding="utf-8")
        result, out = rc()
        if result != 1 or "baseline 格式错误" not in out:
            print("SELFTEST FAIL gate: 坏基线必须红")
            failures += 1

    if failures:
        print(f"selftest：{failures} 处夹具失败")
        return 1
    print("selftest 通过：3+1+1 正例、7 反例、基线新增/增长/收紧/收缩/坏行五态全部命中预期。")
    return 0


def main(argv=None):
    argv = list(sys.argv[1:] if argv is None else argv)
    strict = emit = False
    for arg in argv:
        if arg == "--strict":
            strict = True
        elif arg == "--emit-baseline":
            emit = True
        elif arg == "--selftest":
            return selftest()
        elif arg in ("-h", "--help"):
            print(__doc__)
            return 0
        else:
            print(f"FAIL 未知参数：{arg}\n"
                  "       用法：check_error_api.py [--strict] | --emit-baseline | --selftest",
                  file=sys.stderr)
            return 2
    if strict and emit:
        print("FAIL --strict 与 --emit-baseline 互斥", file=sys.stderr)
        return 2
    if not (REPO / "src").is_dir():
        print(f"FAIL 扫描根缺失：{REPO / 'src'}", file=sys.stderr)
        return 2
    if emit:
        return emit_baseline()
    return run_check(strict=strict)


if __name__ == "__main__":
    sys.exit(main())
