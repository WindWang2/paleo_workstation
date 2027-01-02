#!/usr/bin/env python3
# 层：测试壳
# P2 风格迁移 QSS 预算与 Qlementine 封装闸门（只减不增）。
#
# 用法：
#   check_qss_budget.py [--strict] [--root ROOT] [--baseline PATH] [--write-baseline]
#   check_qss_budget.py --selftest
#   未知参数 exit 2。
#
# 规则面：
#   1. qss-budget（src/ui/**/*.{h,cpp}，豁免 src/ui/paleotheme.{h,cpp}）：
#      统计剥注释后的 applyThemedStyleSheet( 与非空 setStyleSheet( 调用次数。
#      空清空调用 setStyleSheet(QString()) / setStyleSheet("") 不计入。
#      baseline 记录 `<relpath> <count>`；新增文件或次数上升即红；--strict 下
#      条目可收缩/已归零同样红（强制同步下调基线）。
#   2. no-global-qss：src/ui/paleotheme.cpp 与 src/ui/paleoqlementine.cpp
#      禁止非空的 qApp->setStyleSheet(...)。
#   3. qlementine-encapsulation：src/** 下 `#include <oclero/qlementine/...>`
#      只允许出现在 src/ui/paleoqlementine.cpp 与 src/ui/paleoicons.cpp。

import re
import shutil
import sys
import tempfile
from pathlib import Path

from check_module_sources import CPP_EXTENSIONS

CPP_COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
APPLY_THEMED_RE = re.compile(r"\bapplyThemedStyleSheet\s*\(")
SET_STYLE_RE = re.compile(r"\bsetStyleSheet\s*\(")
EMPTY_SET_STYLE_RE = re.compile(r"\bsetStyleSheet\s*\(\s*(?:QString\s*\(\s*\)|\"\"|QStringLiteral\s*\(\s*\"\"\s*\))\s*\)")
NON_EMPTY_QAPP_QSS_RE = re.compile(
    r"\bqApp->setStyleSheet\s*\(\s*(?!\s*(?:QString\s*\(\s*\)|\"\"|QStringLiteral\s*\(\s*\"\"\s*\))\s*\))"
)
QLEMENTINE_INC_RE = re.compile(r'^\s*#\s*include\s*[<"]oclero/qlementine/', re.M)

EXEMPT_BUDGET_FILES = {"src/ui/paleotheme.h", "src/ui/paleotheme_tokens.h", "src/ui/paleotheme.cpp"}
GLOBAL_QSS_CHECK_FILES = ("src/ui/paleotheme.cpp", "src/ui/paleoqlementine.cpp")
QLEMENTINE_ALLOWED_FILES = {"src/ui/paleoqlementine.cpp", "src/ui/paleoicons.cpp"}


def count_qss_calls(text: str) -> int:
    code = CPP_COMMENT_RE.sub(" ", text)
    n_themed = len(APPLY_THEMED_RE.findall(code))
    n_set = len(SET_STYLE_RE.findall(code))
    n_empty = len(EMPTY_SET_STYLE_RE.findall(code))
    return n_themed + max(0, n_set - n_empty)


def scan_repo(root: Path):
    counts = {}
    errors = []
    ui_dir = root / "src" / "ui"
    if not ui_dir.is_dir():
        # 扫描根缺失 = 定位错误，不是「零违规」（同 check_ui_invariants）。
        raise FileNotFoundError(f"scan root not found: {ui_dir}")
    ui_files = 0
    for p in sorted(ui_dir.rglob("*")):
        if p.suffix not in CPP_EXTENSIONS or not p.is_file():
            continue
        ui_files += 1
        rel = p.relative_to(root).as_posix()
        if rel in EXEMPT_BUDGET_FILES:
            continue
        txt = p.read_text(encoding="utf-8")
        n = count_qss_calls(txt)
        if n > 0:
            counts[rel] = n
    if ui_files == 0:
        raise FileNotFoundError(f"scan root has no sources: {ui_dir}")

    for rel in GLOBAL_QSS_CHECK_FILES:
        p = root / rel
        if not p.is_file():
            continue
        code = CPP_COMMENT_RE.sub(" ", p.read_text(encoding="utf-8"))
        for m in NON_EMPTY_QAPP_QSS_RE.finditer(code):
            line = code.count("\n", 0, m.start()) + 1
            errors.append(f"{rel}:{line}: non-empty qApp->setStyleSheet(...) is forbidden")

    src_dir = root / "src"
    if not src_dir.is_dir():
        raise FileNotFoundError(f"scan root not found: {src_dir}")
    for p in sorted(src_dir.rglob("*")):
        if p.suffix not in CPP_EXTENSIONS or not p.is_file():
            continue
        rel = p.relative_to(root).as_posix()
        if rel in QLEMENTINE_ALLOWED_FILES:
            continue
        txt = p.read_text(encoding="utf-8")
        if QLEMENTINE_INC_RE.search(txt):
            errors.append(f"{rel}: <oclero/qlementine/...> include outside allowed wrappers")

    return counts, errors


def load_baseline(path: Path):
    baseline = {}
    if not path.is_file():
        return baseline
    for raw in path.read_text(encoding="utf-8").splitlines():
        line = raw.strip()
        if not line or line.startswith("#"):
            continue
        parts = line.split()
        if len(parts) != 2 or not parts[1].isdigit():
            raise ValueError(f"invalid baseline line: {raw!r}")
        baseline[parts[0]] = int(parts[1])
    return baseline


def write_baseline(path: Path, counts: dict, previous_total: int = 370):
    total = sum(counts.values())
    lines = [
        "# QSS 预算基线（只减不增；tools/check_qss_budget.py 维护）。",
        f"# P2 迁移记录：370 -> {total}（减少 {previous_total - total} 处调用）。",
        "# 格式：<relpath> <applyThemedStyleSheet + non-empty setStyleSheet 次数>",
    ]
    for rel in sorted(counts):
        lines.append(f"{rel} {counts[rel]}")
    path.write_text("\n".join(lines) + "\n", encoding="utf-8", newline="\n")


def write_baseline_checked(path: Path, counts: dict) -> int:
    """只减不增地刷新基线：存在旧基线时拒绝新增文件或计数上涨。返回 0=已写，1=拒绝。"""
    old = load_baseline(path) if path.is_file() else None
    if old is not None:
        grown = [f"{rel}: {n} > baseline {old.get(rel, 0)}"
                 for rel, n in sorted(counts.items())
                 if n > old.get(rel, 0)]
        if grown:
            print("check_qss_budget：--write-baseline 拒绝上涨：" + ", ".join(grown),
                  file=sys.stderr)
            return 1
    write_baseline(path, counts)
    return 0


def evaluate(root: Path, baseline_path: Path, strict: bool):
    counts, errors = scan_repo(root)
    baseline = load_baseline(baseline_path)
    regressed = []
    shrinkable = []
    for rel, n in sorted(counts.items()):
        limit = baseline.get(rel, 0)
        if n > limit:
            regressed.append(f"{rel}: {n} > baseline {limit}")
        elif strict and n < limit:
            shrinkable.append(f"{rel}: {n} < baseline {limit} (shrink baseline)")
    if strict:
        for rel, limit in sorted(baseline.items()):
            if rel not in counts:
                shrinkable.append(f"{rel}: 0 < baseline {limit} (remove stale entry)")
    return counts, errors, regressed, shrinkable


def run_selftest() -> int:
    tmp = Path(tempfile.mkdtemp(prefix="qss_budget_selftest_"))
    try:
        (tmp / "src" / "ui").mkdir(parents=True)
        (tmp / "tools").mkdir(parents=True)
        bl = tmp / "tools" / "qss-budget-baseline.txt"
        (tmp / "src" / "ui" / "paleotheme.cpp").write_text(
            "void apply() { qApp->setStyleSheet(QString()); }\n", encoding="utf-8"
        )
        (tmp / "src" / "ui" / "paleoqlementine.cpp").write_text(
            "#include <oclero/qlementine/style/Theme.hpp>\n"
            "void clear(QWidget *w) { w->setStyleSheet(QString()); }\n",
            encoding="utf-8",
        )
        (tmp / "src" / "ui" / "sample.cpp").write_text(
            'void f(QWidget *w) { w->setStyleSheet("color: red;"); }\n',
            encoding="utf-8",
        )
        counts, errors = scan_repo(tmp)
        assert not errors, errors
        assert counts == {"src/ui/sample.cpp": 1}, counts
        write_baseline(bl, counts)
        _, e, r, s = evaluate(tmp, bl, True)
        assert not (e or r or s), (e, r, s)

        # Regression: extra setStyleSheet
        (tmp / "src" / "ui" / "sample.cpp").write_text(
            'void f(QWidget *w) { w->setStyleSheet("a"); w->setStyleSheet("b"); }\n',
            encoding="utf-8",
        )
        _, _, r, _ = evaluate(tmp, bl, True)
        assert len(r) == 1, r

        # Shrinkable under --strict
        (tmp / "src" / "ui" / "sample.cpp").write_text(
            "void f(QWidget *w) { w->setStyleSheet(QString()); }\n",
            encoding="utf-8",
        )
        _, _, r, s = evaluate(tmp, bl, True)
        assert not r and len(s) == 1, (r, s)

        # Forbidden global QSS & forbidden include
        (tmp / "src" / "ui" / "paleotheme.cpp").write_text(
            'void apply() { qApp->setStyleSheet("QWidget{}"); }\n', encoding="utf-8"
        )
        (tmp / "src" / "ui" / "sample.cpp").write_text(
            "#include <oclero/qlementine/style/Theme.hpp>\n", encoding="utf-8"
        )
        _, e, _, _ = evaluate(tmp, bl, True)
        assert len(e) == 2, e

        # --write-baseline 只减不增：存在旧基线时拒绝新增/上涨，允许缩小
        bl2 = tmp / "tools" / "ratchet-baseline.txt"
        assert write_baseline_checked(bl2, {"src/ui/a.cpp": 2}) == 0
        assert write_baseline_checked(bl2, {"src/ui/a.cpp": 3}) == 1
        assert write_baseline_checked(bl2, {"src/ui/a.cpp": 2, "src/ui/b.cpp": 1}) == 1
        assert load_baseline(bl2) == {"src/ui/a.cpp": 2}
        assert write_baseline_checked(bl2, {"src/ui/a.cpp": 1}) == 0
        assert load_baseline(bl2) == {"src/ui/a.cpp": 1}

        # 扫描根缺失/为空必须报错（不得静默 0 违规假绿）
        empty_root = tmp / "empty_root"
        empty_root.mkdir()
        assert main(["--root", str(empty_root)]) == 2
        (empty_root / "src" / "ui").mkdir(parents=True)
        assert main(["--root", str(empty_root)]) == 2
        print("check_qss_budget selftest: OK")
        return 0
    finally:
        shutil.rmtree(tmp, ignore_errors=True)


def main(argv) -> int:
    strict = False
    do_write = False
    selftest = False
    root = Path(__file__).resolve().parent.parent
    baseline_path = None

    i = 0
    while i < len(argv):
        arg = argv[i]
        if arg == "--strict":
            strict = True
        elif arg == "--write-baseline":
            do_write = True
        elif arg == "--selftest":
            selftest = True
        elif arg == "--root" and i + 1 < len(argv):
            i += 1
            root = Path(argv[i]).resolve()
        elif arg == "--baseline" and i + 1 < len(argv):
            i += 1
            baseline_path = Path(argv[i]).resolve()
        else:
            print(f"unknown argument: {arg}", file=sys.stderr)
            return 2
        i += 1

    if selftest:
        return run_selftest()

    if baseline_path is None:
        baseline_path = root / "tools" / "qss-budget-baseline.txt"

    if do_write:
        try:
            counts, errors = scan_repo(root)
        except FileNotFoundError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2
        if errors:
            for msg in errors:
                print(f"ERROR: {msg}", file=sys.stderr)
            return 1
        try:
            if write_baseline_checked(baseline_path, counts):
                return 1
        except ValueError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2
        print(f"Wrote {baseline_path} ({len(counts)} files, total {sum(counts.values())} calls)")
        return 0

    try:
        counts, errors, regressed, shrinkable = evaluate(root, baseline_path, strict)
    except FileNotFoundError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    total = sum(counts.values())
    for msg in errors:
        print(f"ERROR: {msg}", file=sys.stderr)
    for msg in regressed:
        print(f"REGRESSION: {msg}", file=sys.stderr)
    for msg in shrinkable:
        print(f"SHRINKABLE: {msg}", file=sys.stderr)
    print(f"check_qss_budget: {len(counts)} files, {total} QSS calls, "
          f"{len(errors)} errors, {len(regressed)} regressions, {len(shrinkable)} shrinkable")
    return 1 if (errors or regressed or shrinkable) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
