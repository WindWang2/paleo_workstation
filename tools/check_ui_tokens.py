#!/usr/bin/env python3
"""Inventory UI literals against DESIGN.md; exceptions are exact, counted sources.

方向 49 起例外清单是收缩债：条目数入 tools/ui-token-baseline.txt ratchet
（同 layering-baseline 先例，只降不升）——非 strict 偏差仅提示，
--strict 下偏差（升或降）即红：清理例外须同 commit 下调 baseline 数，
新增例外须先走 DESIGN 域评审而不是加表项。"""

import argparse
from collections import Counter
import json
from pathlib import Path
import re
import sys
import tempfile

from check_module_sources import CPP_EXTENSIONS

# 编码守卫（check_layering/check_i18n 同款）：ui-token-exceptions.json 与
# 源文件均含中文，非 UTF-8 默认 locale（Windows GBK）下裸 read_text 会
# UnicodeDecodeError 假红。
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8")
if hasattr(sys.stderr, "reconfigure"):
    sys.stderr.reconfigure(encoding="utf-8")

PATTERNS = {
    "hex": re.compile(r"#[0-9a-fA-F]{8}\b|#[0-9a-fA-F]{6}\b|#[0-9a-fA-F]{4}\b|#[0-9a-fA-F]{3}\b"),
    "packed-color": re.compile(r"QColor\(\s*0x[0-9a-fA-F]{6,8}\s*\)"),
    "rgb": re.compile(r"QColor\(\s*\d+\s*,\s*\d+\s*,\s*\d+(?:\s*,\s*\d+)?\s*\)"),
    "qt-color": re.compile(r"Qt::(?:white|black|gray|darkGray|lightGray)\b"),
    "font": re.compile(r"set(?:PointSizeF?|PixelSize)\(\s*\d+(?:\.\d+)?"),
    "font-constructor": re.compile(r'QFont(?:\s+\w+)?\(\s*QStringLiteral\(\s*"[^"]+"\s*\)\s*,\s*\d+'),
    "font-factory": re.compile(r"\b(?:bodyFont|monoFont|pointFont)\(\s*\d+(?:\.\d+)?"),
    "painter-radius": re.compile(r"drawRoundedRect\([^\n]*,\s*\d+(?:\.\d+)?\s*,\s*\d+(?:\.\d+)?\s*\)"),
    "qss": re.compile(r"(?:padding(?:-[a-z]+)?|margin(?:-[a-z]+)?|border(?:-[a-z-]+)?-radius|font-size):[^;\"\n]*\d+(?:px|pt)"),
    "layout": re.compile(r"(?:setContentsMargins\(\s*\d+(?:\s*,\s*\d+){3}\s*\)|(?:set(?:Horizontal|Vertical)?Spacing|addSpacing)\(\s*[1-9]\d*\s*\)|FlowLayout\([^\n]*?\b(?:spacing\s*=\s*[1-9]\d*|,\s*[1-9]\d*\s*\)))"),
}
TOKEN_SOURCES = {"src/ui/paleotheme.h", "src/ui/paleotheme_tokens.h", "src/ui/paleotheme.cpp"}


def without_comments(text):
    # Keep string/character literals (incl. C++11 raw strings) intact, while
    # replacing comments with whitespace to preserve source line numbers.
    pattern = re.compile(
        r'R"([^(\s\\]*)\(.*?\)\1"|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)
    return pattern.sub(lambda m: re.sub(r"[^\n]", " ", m.group())
                       if m.group().startswith(("//", "/*")) else m.group(), text)


def scan(root):
    ui = root / "src/ui"
    if not ui.is_dir():
        raise ValueError(f"missing scan root: {ui}")
    found = []
    for path in sorted(ui.rglob("*")):
        if path.suffix not in CPP_EXTENSIONS:
            continue
        relative = path.relative_to(root).as_posix()
        if relative in TOKEN_SOURCES:
            continue
        original = path.read_text(encoding="utf-8").splitlines()
        for number, code in enumerate(without_comments(path.read_text(encoding="utf-8")).splitlines(), 1):
            # 只剔除零边距片段，同行其它 layout 违规（setSpacing/addSpacing/FlowLayout）仍须报。
            layout_code = re.sub(r"setContentsMargins\(\s*0,\s*0,\s*0,\s*0\s*\)", " ", code)
            for rule, pattern in PATTERNS.items():
                for match in pattern.finditer(layout_code if rule == "layout" else code):
                    if rule == "qss" and not re.search(r"(?<![%\d])\b\d+(?:px|pt)\b", match.group()):
                        continue
                    found.append({"file": relative, "line": number, "rule": rule,
                                  "literal": match.group(), "source": code.strip(),
                                  "original": original[number - 1].strip()})
    return found


def classify(found, exceptions):
    allowed = {}
    for item in exceptions:
        if not item.get("reason") or item.get("count", 0) < 1:
            raise ValueError("exceptions need a concrete reason and positive count")
        key = (item["file"], item["rule"], item["source"])
        if key in allowed:
            raise ValueError(f"duplicate exception: {key}")
        allowed[key] = item
    used = Counter()
    violations = []
    for item in found:
        key = (item["file"], item["rule"], item["source"])
        exception = allowed.get(key)
        if exception and used[key] < exception["count"]:
            item["exception"] = exception["reason"]
            used[key] += 1
        else:
            violations.append(item)
    stale = [list(key) for key, item in allowed.items() if used[key] != item["count"]]
    return violations, stale


def load_baseline_counts(path):
    """baseline 文件首个非注释行取 `<entries> [total_occurrences]`；兼容单整数格式。"""
    try:
        for line in Path(path).read_text(encoding="utf-8").splitlines():
            text = line.strip()
            if text and not text.startswith("#"):
                parts = text.split()
                if len(parts) == 1:
                    return int(parts[0]), None
                if len(parts) == 2:
                    return int(parts[0]), int(parts[1])
                return None, None
    except (OSError, ValueError):
        return None, None
    return None, None


def load_baseline_count(path):
    """兼容旧调用：只返回条目数。"""
    entries, _ = load_baseline_counts(path)
    return entries


def ratchet_lines(count, baseline_count, strict):
    """(提示/失败行列表, 是否红)。相等=绿；偏差在非 strict 为 NOTE、strict 为 FAIL。"""
    if baseline_count is None:
        if strict:
            return (["FAIL 例外计数 baseline 缺失或不可解析：tools/ui-token-baseline.txt"], True)
        return [], False
    if count == baseline_count:
        return [], False
    direction = "回升" if count > baseline_count else "收缩"
    detail = f"{count} vs baseline {baseline_count}"
    if strict:
        return ([f"FAIL 例外计数{direction}（{detail}）——只降不升：清理例外后同 "
                 f"commit 下调 baseline；新增例外须先走 DESIGN 域评审而非加表项。"], True)
    return ([f"NOTE 例外计数{direction}（{detail}）——strict 闸门口径见 "
             f"tools/ui-token-baseline.txt。"], False)


def selftest():
    with tempfile.TemporaryDirectory() as directory:
        root = Path(directory)
        ui = root / "src/ui"
        ui.mkdir(parents=True)
        (ui / "paleotheme.cpp").write_text('auto color = "#123456";')
        (ui / "example.cpp").write_text(
            '// ignored #123456 setPointSize(7)\n'
            'auto color = "#123456"; /* ignored #ffffff */\n'
            'auto alpha = QColor(1, 2, 3, 4);\n'
            'auto packed = QColor(0x123456);\n'
            'auto white = Qt::white;\n'
            'font.setPointSize(7);\n'
            'auto mono = PaleoTheme::monoFont(7);\n'
            'lay->setContentsMargins(0, 0, 0, 0);\n'
            'lay->setContentsMargins(0, 4, 0, 4);\n'
            'lay->setContentsMargins(0, t.spacingXs, 0, t.spacingXs);\n'
            'grid->setHorizontalSpacing(10); grid->setVerticalSpacing(6);\n'
            'lay->addSpacing(16); lay->addSpacing(t.spacingMd);\n'
            'auto flow = new FlowLayout(host, 0, 4);\n'
            'explicit FlowLayout(QWidget *parent, int margin = 0, int spacing = 4);\n'
            'p.drawRoundedRect(QRectF(x, y, w, h), 2.0, 2.0);\n'
            'auto sheet = "padding: 4px; border-radius: %8px;";\n'
            'auto url = "http://example/#abcdef";\n')
        # F9-4：非 .cpp/.h 扩展名（.hpp/.cc/.cxx）同样进入扫描面。
        (ui / "extra.hpp").write_text('auto hpp = "#abcdef";\n')
        found = scan(root)
        assert Counter(m["rule"] for m in found) == {
            "hex": 3, "rgb": 1, "packed-color": 1, "qt-color": 1, "font": 1, "layout": 6, "qss": 1, "painter-radius": 1, "font-factory": 1}
        item = found[0]
        exception = dict(file=item["file"], rule=item["rule"], source=item["source"],
                         count=1, reason="Fixture data symbol")
        violations, stale = classify(found, [exception])
        assert len(violations) == len(found) - 1 and not stale
        _, stale = classify([], [exception])
        assert stale
        duplicated = found + [item.copy()]
        violations, _ = classify(duplicated, [exception])
        assert len(violations) == len(found)  # extra identical literal is rejected
        try:
            classify(found, [exception, exception])
        except ValueError:
            pass
        else:
            raise AssertionError("duplicate whitelist entry accepted")
        # 方向 49：例外计数 ratchet（相等绿 / 偏差 strict 红 / 非 strict 提示 / 缺失红）
        baseline = root / "baseline.txt"
        baseline.write_text("# comment\n1 3\n", encoding="utf-8")
        assert load_baseline_counts(baseline) == (1, 3)
        assert load_baseline_count(baseline) == 1
        assert load_baseline_count(root / "missing.txt") is None
        bad = root / "bad.txt"
        bad.write_text("not-a-number\n", encoding="utf-8")
        assert load_baseline_count(bad) is None
        # Raw string containing // must stay intact instead of truncating as comment.
        raw_src = 'auto s = R"(http://example/#a1b2c3; padding: 4px;)";\n'
        assert "#a1b2c3" in without_comments(raw_src) and "padding: 4px" in without_comments(raw_src)
        assert ratchet_lines(1, 1, strict=False) == ([], False)
        assert ratchet_lines(1, 1, strict=True) == ([], False)
        lines, fail = ratchet_lines(2, 1, strict=True)
        assert fail and lines and "回升" in lines[0]
        lines, fail = ratchet_lines(1, 2, strict=True)
        assert fail and lines and "收缩" in lines[0]
        lines, fail = ratchet_lines(2, 1, strict=False)
        assert not fail and lines and lines[0].startswith("NOTE")
        lines, fail = ratchet_lines(1, None, strict=True)
        assert fail and lines
        assert ratchet_lines(1, None, strict=False) == ([], False)
    print("UI token scanner selftest passed")
    return 0


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--selftest", action="store_true")
    parser.add_argument("--strict", action="store_true",
                        help="例外计数 ratchet：与 tools/ui-token-baseline.txt 偏差即红")
    parser.add_argument("--root", type=Path, default=Path(__file__).resolve().parents[1])
    parser.add_argument("--report", type=Path)
    parser.add_argument("--inventory", action="store_true", help="record candidates without claiming a clean scan")
    args = parser.parse_args()
    if args.selftest:
        return selftest()
    root = args.root.resolve()
    exceptions_path = root / "tools/ui-token-exceptions.json"
    exceptions = json.loads(exceptions_path.read_text(encoding="utf-8")) if exceptions_path.exists() else []
    baseline_count, baseline_total = load_baseline_counts(root / "tools/ui-token-baseline.txt")
    notes, ratchet_fail = ratchet_lines(len(exceptions), baseline_count, args.strict)
    if baseline_total is not None:
        total_occurrences = sum(item.get("count", 0) for item in exceptions)
        t_notes, t_fail = ratchet_lines(total_occurrences, baseline_total, args.strict)
        notes.extend(line.replace("例外计数", "例外总命中数") for line in t_notes)
        ratchet_fail = ratchet_fail or t_fail
    found = scan(root)
    violations, stale = classify(found, exceptions)
    report = {"candidates": len(found), "byRule": dict(Counter(item["rule"] for item in found)),
              "exceptions": len(found) - len(violations), "violations": len(violations),
              "staleExceptions": stale, "matches": found}
    if args.report:
        args.report.parent.mkdir(parents=True, exist_ok=True)
        args.report.write_text(json.dumps(report, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    print(json.dumps({k: v for k, v in report.items() if k != "matches"}, ensure_ascii=False))
    for line in notes:
        print(line)
    if not args.inventory:
        for item in violations:
            print(f"FAIL {item['file']}:{item['line']} {item['rule']}: {item['literal']}")
        return int(bool(violations or stale) or ratchet_fail)
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
