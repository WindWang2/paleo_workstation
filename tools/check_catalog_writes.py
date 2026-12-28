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
    # #982 批2：Result 变体同样是写能力，不能让视图层经新接缝绕开本闸。
    "addEntityResult", "updateEntityResult",
    "addAssetResult", "addVersionResult", "updateAssetExtraResult",
    "addLinkResult", "updateLinkResult",
    "renameAssetResult", "updateVersionExtraResult",
    # #982 批4：删除族 Result 变体同样列入写面看守。
    "removeAssetResult", "removeAssetsResult", "removeStaleVersionsResult",
    # #982 批8：投影维护 mutator 已 Result 化；它们同样落盘/记 journal，
    # 不得因名字不带 Result 而从写面对账表漏出。
    "setProjectionCheckpoint", "reviewAssetLinks", "reviewMissingModelLinks",
    "attachLink", "setLinkUnresolved", "setLinkPrimary", "clearLinkPrimary",
    "removeAsset", "removeAssets", "removeStaleVersions",
)
# 指针调用 `->name(`；点号调用只在接收者名字含 catalog 时计入，避免误伤
# paleo::dataops 命令服务与 QPainter::save 等无关同名方法。
PATTERNS = tuple(re.compile(r"->\s*%s\s*\(" % name) for name in MUTATORS)
DOT_PATTERNS = tuple(
    re.compile(r"\b\w*[Cc]atalog\w*\s*\.\s*%s\s*\(" % name) for name in MUTATORS
)
WRITE_HEADER = re.compile(r'#\s*include\s*[<"][^>"]*datacatalog_write\.h[>"]')

# #977 第一批查询边界：datapreview 是「只读预览」子树，已完成 CatalogQuery
# 迁移。这里的禁令不是「不许读 catalog」，而是不许重新拿回可写能力：
#   * 非 const DataCatalog*/& 或 QPointer<DataCatalog> 作为成员/参数/局部类型；
#   * 直接调用 PreviewDocService::catalog()（视图读路径应走 catalogQuery()；
#     确需写时必须像 OfficePreviewSession::commitEdit(m_doc, ...) 一样把意图
#     交给 workflow，而不是把可写指针带进视图）。
# const DataCatalog* 本身没有写能力，暂不硬禁；新代码优先 CatalogQuery（带
# 生命周期置空语义）。后续子树迁移后把目录追加进 QUERY_BOUNDARY_ROOTS。
# 批2：realization/dialogs 是纯只读 leaf 面（无登记/编辑/pass-through 写能力）。
QUERY_BOUNDARY_ROOTS = ("src/ui/datapreview", "src/ui/dialogs", "src/ui/realization")
QUERY_ACCESSOR = re.compile(r"->\s*catalog\s*\(\s*\)")
QUERY_POINTER = re.compile(r"\b(const\s+)?DataCatalog\s*[*&]")
QUERY_QPOINTER = re.compile(r"\bQPointer\s*<\s*(const\s+)?DataCatalog\s*>")


def query_boundary_violation(line):
    if QUERY_ACCESSOR.search(line):
        return True
    match = QUERY_POINTER.search(line)
    if match and not match.group(1):
        return True
    match = QUERY_QPOINTER.search(line)
    return bool(match and not match.group(1))


def scan_query_boundary(root=ROOT):
    problems = []
    for relative in QUERY_BOUNDARY_ROOTS:
        base = root / relative
        if not base.exists():
            continue
        sources = sorted(path for pattern in ("*.cpp", "*.h") for path in base.rglob(pattern))
        for path in sources:
            text = path.read_text(encoding="utf-8", errors="replace")
            for number, line in enumerate(text.splitlines(), 1):
                if line.lstrip().startswith("//"):
                    continue
                if query_boundary_violation(line):
                    problems.append(f"{path.relative_to(root).as_posix()}:{number}: {line.strip()}")
    return problems


def scan(root=ROOT):
    problems = []
    sources = sorted(path for pattern in ("*.cpp", "*.h") for path in (root / "src/ui").rglob(pattern))
    for path in sources:
        text = path.read_text(encoding="utf-8", errors="replace")
        for number, line in enumerate(text.splitlines(), 1):
            if line.lstrip().startswith("//"):
                continue
            if WRITE_HEADER.search(line):
                problems.append(f"{path.relative_to(root).as_posix()}:{number}: {line.strip()}")
                continue
            for pattern in PATTERNS + DOT_PATTERNS:
                if pattern.search(line):
                    problems.append(f"{path.relative_to(root).as_posix()}:{number}: {line.strip()}")
                    break
    return problems


def run(root=ROOT):
    problems = scan(root)
    boundary = scan_query_boundary(root)
    if problems or boundary:
        if problems:
            print(f"FAIL 视图层直接写 DataCatalog：{len(problems)} 处")
            for item in problems[:40]:
                print("  -", item)
        if boundary:
            print(f"FAIL 已迁移查询边界子树重新拿可写 catalog 能力：{len(boundary)} 处")
            for item in boundary[:40]:
                print("  -", item)
        return 1
    print("catalog-writes：视图层未发现直接写 DataCatalog；已迁移查询边界干净")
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

        preview_dir = root / "src/ui/datapreview"
        preview_dir.mkdir(parents=True)
        preview_sample = preview_dir / "sample.cpp"
        preview_sample.write_text(
            "  auto *cat = m_doc->catalog();\n"
            "  DataCatalog *raw = nullptr;\n"
            "  const DataCatalog *readOnly = nullptr;\n"
            "  DataCatalog &ref = *raw;\n"
            "  QPointer<DataCatalog> member;\n"
            "  QPointer<const DataCatalog> readOnlyMember;\n"
            "  const CatalogQuery query = m_doc->catalogQuery();\n"
            "  // m_doc->catalog()\n",
            encoding="utf-8")
        extra_leaf_samples = []
        for relative in ("src/ui/dialogs", "src/ui/realization"):
            leaf_dir = root / relative
            leaf_dir.mkdir(parents=True)
            leaf_sample = leaf_dir / "sample.cpp"
            leaf_sample.write_text("  DataCatalog *raw = nullptr;\n", encoding="utf-8")
            extra_leaf_samples.append(leaf_sample)
        boundary = scan_query_boundary(root)
        expect(len(boundary) == 6,
               f"查询边界合成树应报 6 处，实报 {len(boundary)}：{boundary}")
        preview_sample.write_text(
            "  const DataCatalog *readOnly = nullptr;\n"
            "  QPointer<const DataCatalog> readOnlyMember;\n"
            "  const CatalogQuery query = m_doc->catalogQuery();\n"
            "  OfficePreviewSession::commitEdit(m_doc, asset, parent, saved, &error);\n",
            encoding="utf-8")
        for leaf_sample in extra_leaf_samples:
            leaf_sample.write_text("  const CatalogQuery query = m_doc->catalogQuery();\n",
                                   encoding="utf-8")
        expect(not scan_query_boundary(root), "CatalogQuery / const 读指针 / workflow 命令调用不应触发查询边界")
    if ok:
        print("catalog-writes selftest：OK")
    return 0 if ok else 1


if __name__ == "__main__":
    sys.exit(selftest() if "--selftest" in sys.argv[1:] else run())
