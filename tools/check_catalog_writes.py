#!/usr/bin/env python3
"""#977：视图层不得直接写 DataCatalog。

视图只能读 catalog 查询面；关联/extra 变更必须走 workflow 命令或服务门面。
扫描 src/ui 下的 ->addLink( / ->updateVersionExtra( 直接调用。
"""
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
PATTERNS = (
    re.compile(r"->\s*addLink\s*\("),
    re.compile(r"->\s*updateVersionExtra\s*\("),
    re.compile(r"->\s*addAsset\s*\("),
    re.compile(r"->\s*addVersion\s*\("),
)


def run(root=ROOT):
    problems = []
    for path in sorted((root / "src/ui").rglob("*.cpp")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("//"):
                continue
            for pattern in PATTERNS:
                if pattern.search(line):
                    problems.append(f"{path.relative_to(root)}:{number}: {line.strip()}")
                    break
    if problems:
        print(f"FAIL 视图层直接写 DataCatalog：{len(problems)} 处")
        for item in problems[:40]:
            print("  -", item)
        return 1
    print("catalog-writes：视图层未发现直接写 DataCatalog")
    return 0


if __name__ == "__main__":
    sys.exit(run())
