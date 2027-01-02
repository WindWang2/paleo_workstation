#!/usr/bin/env python3
# 层：测试壳
# UI 优化 P0：原生 QInputDialog 调用点预算（只减不增）。
#
# 用法：
#   check_ui_dialogs.py [--strict] [--root ROOT] [--baseline PATH] [--write-baseline]
#   check_ui_dialogs.py --selftest
#   未知参数 exit 2。
#
# 规则面：
#   src/**/*.{h,cpp,hpp} 中剥注释后的 `QInputDialog::` 调用次数（getText/getItem/
#   getDouble/getInt/getMultiLineText）。#include <QInputDialog> 不计。
#   新的输入/选择弹窗应使用 PaleoPrompt（src/ui/paleoprompt.h）。
#   baseline 记录 `<relpath> <count>`；新增文件或次数上升即红；--strict 下
#   条目收缩/归零同样红（强制同步下调基线）。

import re
import shutil
import sys
import tempfile
from pathlib import Path

from check_module_sources import CPP_EXTENSIONS

CPP_COMMENT_RE = re.compile(r"//[^\n]*|/\*.*?\*/", re.S)
CALL_RE = re.compile(r"\bQInputDialog\s*::")
SUFFIXES = CPP_EXTENSIONS


def count_calls(text: str) -> int:
    code = CPP_COMMENT_RE.sub(" ", text)
    return len(CALL_RE.findall(code))


def scan_repo(root: Path):
    counts = {}
    src_dir = root / "src"
    if not src_dir.is_dir():
        # 扫描根缺失 = 定位错误，不是「零违规」（同 check_ui_invariants）。
        raise FileNotFoundError(f"scan root not found: {src_dir}")
    sources = 0
    for p in sorted(src_dir.rglob("*")):
        if p.suffix not in SUFFIXES or not p.is_file():
            continue
        sources += 1
        n = count_calls(p.read_text(encoding="utf-8", errors="replace"))
        if n > 0:
            counts[p.relative_to(root).as_posix()] = n
    if sources == 0:
        raise FileNotFoundError(f"scan root has no sources: {src_dir}")
    return counts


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


def write_baseline(path: Path, counts: dict):
    total = sum(counts.values())
    lines = [
        "# 原生 QInputDialog 调用点基线（只减不增；tools/check_ui_dialogs.py 维护）。",
        f"# UI 优化 P0 冻结：{total} 处。新弹窗请用 PaleoPrompt。",
        "# 格式：<relpath> <QInputDialog:: 调用次数>",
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
            print("check_ui_dialogs：--write-baseline 拒绝上涨：" + ", ".join(grown),
                  file=sys.stderr)
            return 1
    write_baseline(path, counts)
    return 0


def evaluate(root: Path, baseline_path: Path, strict: bool):
    counts = scan_repo(root)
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
    return counts, regressed, shrinkable


def run_selftest() -> int:
    tmp = Path(tempfile.mkdtemp(prefix="ui_dialogs_selftest_"))
    try:
        (tmp / "src" / "ui").mkdir(parents=True)
        bl = tmp / "tools" / "ui-dialogs-baseline.txt"
        bl.parent.mkdir(parents=True)
        sample = tmp / "src" / "ui" / "sample.cpp"
        sample.write_text(
            "#include <QInputDialog>\n"
            "// QInputDialog::getText( in a comment\n"
            "/* QInputDialog::getItem */\n"
            "void f() { QInputDialog::getText(nullptr, {}, {}); }\n",
            encoding="utf-8",
        )
        counts = scan_repo(tmp)
        assert counts == {"src/ui/sample.cpp": 1}, counts
        write_baseline(bl, counts)
        _, r, s = evaluate(tmp, bl, True)
        assert not (r or s), (r, s)

        sample.write_text(
            "void f() { QInputDialog::getText(0, {}, {}); QInputDialog::getInt(0, {}, {}); }\n",
            encoding="utf-8",
        )
        _, r, _ = evaluate(tmp, bl, True)
        assert len(r) == 1, r

        (tmp / "src" / "ui" / "other.cpp").write_text("void g() { QInputDialog::getItem(0,{},{},{}); }\n",
                                                      encoding="utf-8")
        sample.write_text("void f() { QInputDialog::getText(0, {}, {}); }\n", encoding="utf-8")
        _, r, _ = evaluate(tmp, bl, True)
        assert len(r) == 1 and "other.cpp" in r[0], r

        (tmp / "src" / "ui" / "other.cpp").unlink()
        sample.write_text("void f() {}\n", encoding="utf-8")
        _, r, s = evaluate(tmp, bl, True)
        assert not r and len(s) == 1, (r, s)
        _, r, s = evaluate(tmp, bl, False)
        assert not r and not s, (r, s)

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
        (empty_root / "src").mkdir()
        assert main(["--root", str(empty_root)]) == 2
        print("check_ui_dialogs selftest: OK")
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
        baseline_path = root / "tools" / "ui-dialogs-baseline.txt"

    if do_write:
        try:
            counts = scan_repo(root)
        except FileNotFoundError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2
        try:
            if write_baseline_checked(baseline_path, counts):
                return 1
        except ValueError as exc:
            print(f"ERROR: {exc}", file=sys.stderr)
            return 2
        print(f"Wrote {baseline_path} ({len(counts)} files, total {sum(counts.values())} calls)")
        return 0

    try:
        counts, regressed, shrinkable = evaluate(root, baseline_path, strict)
    except FileNotFoundError as exc:
        print(f"ERROR: {exc}", file=sys.stderr)
        return 2
    total = sum(counts.values())
    for msg in regressed:
        print(f"REGRESSION: {msg}", file=sys.stderr)
    for msg in shrinkable:
        print(f"SHRINKABLE: {msg}", file=sys.stderr)
    print(f"check_ui_dialogs: {len(counts)} files, {total} QInputDialog calls, "
          f"{len(regressed)} regressions, {len(shrinkable)} shrinkable")
    return 1 if (regressed or shrinkable) else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
