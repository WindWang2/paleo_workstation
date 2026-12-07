#!/usr/bin/env python3
"""#973：UI 内业务对象构造棘轮闸门。

组装根应在 src/app。src/ui 只创建视图对象；新增 Workflow/Service/Controller/
Store 构造视为回归。基线只允许收缩，不允许新增。
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / "tools/composition-root-baseline.txt"
PATTERN = re.compile(r"\bnew\s+([A-Za-z_][A-Za-z0-9_]*(?:Workflow|Service|Controller|Store))\b")


def collect(root=ROOT):
    found = []
    for path in sorted((root / "src/ui").rglob("*.cpp")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            for match in PATTERN.finditer(line):
                found.append(f"{path.relative_to(root).as_posix()}:{number}:{match.group(1)}")
    return sorted(found)


def run(root=ROOT):
    actual = collect(root)
    expected = BASELINE.read_text(encoding="utf-8").splitlines() if BASELINE.is_file() else []
    expected = sorted(line for line in expected if line and not line.startswith("#"))
    added = sorted(set(actual) - set(expected))
    removed = sorted(set(expected) - set(actual))
    if added:
        print(f"FAIL UI 内新增业务对象构造：{len(added)} 处（应移到 src/app 组装根）")
        for item in added[:40]:
            print("  -", item)
        return 1
    if removed:
        print(f"FAIL composition-root 基线可收缩：{len(removed)} 条已删除，请同步下调基线")
        for item in removed[:40]:
            print("  -", item)
        return 1
    print(f"composition-root：UI 内业务对象构造 {len(actual)} 处，未回升")
    return 0


if __name__ == "__main__":
    sys.exit(run())
