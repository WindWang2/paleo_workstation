#!/usr/bin/env python3
"""#977：视图层不得直接写 DataCatalog。

视图只能读 catalog 查询面；关联/extra 变更必须走 workflow 命令或服务门面
（paleo::assetassociation / paleo::dataops）。扫描 src/ui 下（.cpp 与 .h）对 DataCatalog
全部写方法的直接指针调用 `->name(`。只看守指针调用这一种形式：点号形式会误伤
paleo::dataops 命令服务（它的方法与 catalog 写面同名），经引用别名调用不在本闸
内，由评审兜底。MUTATORS 与 src/catalog/datacatalog.h 的写面对账，--selftest 看守。
"""
import re
import sys
import tempfile
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
HEADER = ROOT / "src/catalog/datacatalog.h"
# DataCatalog 写面（datacatalog.h 内落盘的变更方法；重载只登名字）。
MUTATORS = (
    "addEntity", "updateEntity",
    "addAsset", "addVersion", "updateAssetExtra",
    "addLink", "updateLink",
    "renameAsset", "updateVersionExtra",
    "attachLink", "setLinkUnresolved", "setLinkPrimary", "clearLinkPrimary",
    "removeAsset", "removeAssets", "removeStaleVersions",
)
PATTERNS = tuple(re.compile(r"->\s*%s\s*\(" % name) for name in MUTATORS)


def scan(root=ROOT):
    problems = []
    sources = sorted(path for pattern in ("*.cpp", "*.h") for path in (root / "src/ui").rglob(pattern))
    for path in sources:
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("//"):
                continue
            for pattern in PATTERNS:
                if pattern.search(line):
                    problems.append(f"{path.relative_to(root).as_posix()}:{number}: {line.strip()}")
                    break
    return problems


def run(root=ROOT):
    problems = scan(root)
    if problems:
        print(f"FAIL 视图层直接写 DataCatalog：{len(problems)} 处")
        for item in problems[:40]:
            print("  -", item)
        return 1
    print("catalog-writes：视图层未发现直接写 DataCatalog")
    return 0


def selftest():
    ok = True

    def expect(condition, message):
        nonlocal ok
        if not condition:
            print(f"FAIL catalog-writes selftest：{message}")
            ok = False

    header = HEADER.read_text(encoding="utf-8", errors="replace")
    missing = [name for name in MUTATORS if not re.search(r"\b%s\s*\(" % name, header)]
    expect(not missing, f"MUTATORS 有名字不在 {HEADER.relative_to(ROOT).as_posix()} 的声明里"
                        f"（写面改名后同步本表）：{missing}")
    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "src/ui").mkdir(parents=True)
        sample = root / "src/ui/sample.cpp"
        sample.write_text("".join(f"  cat->{name}(arg);\n" for name in MUTATORS)
                          + "  const auto r = m_cmdSvc.renameAsset(id, next);\n"  # 命令服务，不是目录写
                          + "  // cat->addLink(l);\n  cat->links();\n  cat->addLinks(1);\n",
                          encoding="utf-8")
        found = scan(root)
        expect(len(found) == len(MUTATORS),
               f"合成树应报 {len(MUTATORS)} 处，实报 {len(found)}")
        expect(all(item.startswith("src/ui/sample.cpp") for item in found), "定位信息缺失")
        sample.write_text("  paleo::assetassociation::addLink(cat, l);\n  cat->links();\n",
                          encoding="utf-8")
        header_sample = root / "src/ui/sample.h"
        header_sample.write_text("  cat->addVersion(v);\n", encoding="utf-8")
        expect(len(scan(root)) == 1, "视图头文件里的内联写调用也应被打红")
        header_sample.unlink()
        expect(not scan(root), "注释行 / 查询面 / 门面调用不应被打红")
    if ok:
        print("catalog-writes selftest：OK")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(selftest() if "--selftest" in sys.argv[1:] else run())
