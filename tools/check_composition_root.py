#!/usr/bin/env python3
"""#973：UI 内业务对象构造棘轮闸门。

组装根应在 src/app。src/ui 只创建视图对象；新增 Workflow/Service/Controller/
Store 构造视为回归。基线只允许收缩，不允许新增。

用法：
  check_composition_root.py [--root PATH] [--baseline PATH]
  check_composition_root.py --selftest

口径（2026-12-10 第二批扩闸）：
- 数 `new` 表达式与 `std::make_unique` / `std::make_shared`（含命名空间限定名）。
- 视图自有类豁免 = 类定义在 src/ui **且在评审白名单 VIEW_LOCAL_TYPES 里**
  （WellCompositeStore 等本就属于视图模块的类型）。白名单之外的 src/ui 新定义
  业务类照样计违规——防止把业务类挪进视图树逃避棘轮；在别处定义、只在 src/ui
  前置声明的仍算。
- 找不到定义的按违规计（保守）。注释与字符串里的字样不算构造；
  `new Outer::Nested` 构造的是嵌套类型，不归到 Outer。
- 不在闸内（已知边界）：栈构造的临时对象——同步即用即毁、不带来生命周期/
  接线问题，src/ui 现有 7 处，属「视图直接调用业务 API」的另一类收敛，另列。
"""
import argparse
import re
import sys
from pathlib import Path

from check_module_sources import CPP_EXTENSIONS

ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / "tools/composition-root-baseline.txt"
_SUFFIX = r"(?:Workflow|Service|Controller|Store)"
_QUALIFIED = r"((?:[A-Za-z_][A-Za-z0-9_]*::)*[A-Za-z_][A-Za-z0-9_]*" + _SUFFIX + r")"
PATTERNS = [
    re.compile(r"\bnew\s+" + _QUALIFIED + r"(?!::)\b"),
    re.compile(r"\bstd::make_(?:unique|shared)\s*<\s*" + _QUALIFIED + r"\s*>"),
]
# 注释与字符串整体抹成空白（保留换行，行号不漂移）。
_CODE_ONLY_RE = re.compile(
    r'R"([^(\s\\]*)\(.*?\)\1"|"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)
_CLASS_HEAD_RE = re.compile(r"^\s*(?:class|struct)\s+(?:PALEO_[A-Z0-9_]+_EXPORT\s+)?([A-Za-z_][A-Za-z0-9_]*)\b(.*)$")

# 经评审的视图自有类：定义在 src/ui 且本就是视图模块的组成部分。豁免必须同时满足
# 「定义在 src/ui」与「在本白名单」——新写进视图树的业务类不在此列，照计违规。
VIEW_LOCAL_TYPES = {
    "WellCompositeStore",
    "ConstraintDrawController",
    "TypedConstraintDrawController",
    "PaleoMapBookController",
    "MappingReferenceController",
    "MappingWorkbenchCommandController",
    "WorkspaceStatusBarController",  # 纯 QStatusBar 控件控制器（无 domain/service/workflow 依赖）
}


def _strip(raw):
    return _CODE_ONLY_RE.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), raw)


def class_locations(root=ROOT):
    """类名 → 定义所在顶层目录集合（只收定义，不收 `class X;` 前置声明）。"""
    locations = {}
    src = root / "src"
    if not src.is_dir():
        return locations
    for path in sorted(src.rglob("*")):
        if path.suffix not in CPP_EXTENSIONS:
            continue
        top = path.relative_to(src).parts[0]
        lines = _strip(path.read_text(encoding="utf-8", errors="replace")).splitlines()
        for i, line in enumerate(lines):
            m = _CLASS_HEAD_RE.match(line)
            if not m:
                continue
            name, rest = m.group(1), m.group(2)
            tail = rest
            if "{" not in tail.split(";")[0]:
                # 可能换行才见 `{`：向后看几行，`';'` 先来则是前置声明。
                for follow in lines[i + 1:i + 5]:
                    tail += follow
                    if ";" in follow or "{" in follow:
                        break
            if "{" in tail.split(";")[0]:
                locations.setdefault(name, set()).add(top)
    return locations


def collect(root=ROOT, locations=None):
    if locations is None:
        locations = class_locations(root)
    found = []
    for path in sorted((root / "src/ui").rglob("*")):
        if path.suffix not in CPP_EXTENSIONS:
            continue
        raw = path.read_text(encoding="utf-8", errors="replace")
        text = _strip(raw)
        for number, line in enumerate(text.splitlines(), 1):
            for pattern in PATTERNS:
                for match in pattern.finditer(line):
                    name = match.group(1).rsplit("::", 1)[-1]
                    tops = locations.get(name)
                    if tops and tops <= {"ui"} and name in VIEW_LOCAL_TYPES:
                        continue  # 评审过的视图自有类：构造它不是跨层装配问题
                    found.append(f"{path.relative_to(root).as_posix()}:{number}:{name}")
    return sorted(found)


def run(root=ROOT, baseline=BASELINE):
    actual = collect(root)
    expected = baseline.read_text(encoding="utf-8").splitlines() if baseline.is_file() else []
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


def selftest():
    """合成树：定义位置归属 + new/make_unique/make_shared 覆盖 + 三种 run() 出口。"""
    import tempfile

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        (root / "src" / "app").mkdir(parents=True)
        (root / "src" / "app" / "main.cpp").write_text(
            "auto *x = new ReleaseStore(p);\n", encoding="utf-8")
        (root / "src" / "metadata").mkdir()
        (root / "src" / "metadata" / "stores.h").write_text(
            "class ReleaseStore\n{\n};\n"
            "namespace metadata {\n"
            "class WellSectionStore\n"
            "{\n"
            "public:\n"
            "    WellSectionStore();\n"
            "};\n"
            "}\n",
            encoding="utf-8")
        (root / "src" / "services").mkdir()
        (root / "src" / "services" / "seismictaskservice.h").write_text(
            "namespace seismic {\n"
            "class SeismicTaskService\n"
            "{\n"
            "public:\n"
            "    SeismicTaskService();\n"
            "};\n"
            "}\n",
            encoding="utf-8")
        (root / "src" / "workflow").mkdir()
        (root / "src" / "workflow" / "wf.h").write_text(
            "class InversionWorkflow { public: InversionWorkflow(); };\n"
            "class WellTopsEditorWorkflow;\n"
            "class WellTopsEditorWorkflow { public: WellTopsEditorWorkflow(); };\n",
            encoding="utf-8")
        ui = root / "src" / "ui" / "pages"
        ui.mkdir(parents=True)
        (root / "src" / "ui" / "localstore.h").write_text(
            "class WellCompositeStore\n{\n};\n"
            "class SneakyWorkflow { public: SneakyWorkflow(); };\n", encoding="utf-8")
        (root / "src" / "ui" / "fwd.h").write_text(
            "class WellTopsEditorWorkflow;\n", encoding="utf-8")  # 仅前置声明不算定义
        (ui / "x.cpp").write_text(
            "auto *a = new ReleaseStore(p);\n"
            "auto b = std::make_unique<metadata::WellSectionStore>(path, store);\n"
            "auto c = std::make_shared<paleo::inv::InversionWorkflow>();\n"
            "auto d = std::make_unique<WellCompositeStore>(path);\n"  # 白名单视图自有类：豁免
            "auto e = std::make_unique<WellTopsEditorWorkflow>(cat, dir);\n"
            "auto *f = new SomePanel(parent);\n"
            "auto *g = new seismic::SeismicTaskService(svc, 256, this);\n"
            "auto h = std::make_unique<SneakyWorkflow>();\n"  # 未审的 ui 新定义业务类：照计
            "// 说明：不再 new ReleaseStore(p)\n"
            "auto note = QStringLiteral(\"was new ReleaseStore(p)\");\n"
            "auto guard = new ReleaseStore::Cursor();\n",
            encoding="utf-8")
        locations = class_locations(root)
        for name, tops in [("WellSectionStore", {"metadata"}),
                           ("SeismicTaskService", {"services"}),
                           ("WellTopsEditorWorkflow", {"workflow"}),
                           ("WellCompositeStore", {"ui"})]:
            if locations.get(name) != tops:
                print(f"FAIL composition-root selftest：{name} 的定义归属不对 {locations.get(name)}")
                return 1
        found = collect(root, locations)
        if [item.rsplit(":", 1)[-1] for item in found] != [
                "ReleaseStore", "WellSectionStore", "InversionWorkflow",
                "WellTopsEditorWorkflow", "SeismicTaskService", "SneakyWorkflow"]:
            print(f"FAIL composition-root selftest：收到的构造不对 {found}")
            return 1
        if any(not item.startswith("src/ui/pages/x.cpp:") for item in found):
            print(f"FAIL composition-root selftest：src/app 不该被扫 {found}")
            return 1
        baseline = root / "baseline.txt"
        baseline.write_text("\n".join(found) + "\n", encoding="utf-8")
        if run(root, baseline) != 0:
            print("FAIL composition-root selftest：与基线相等时应绿")
            return 1
        escaped = ui / "y.cpp"
        escaped.write_text(
            "auto g = std::make_unique<ReleaseStore>(p);\n", encoding="utf-8")
        if run(root, baseline) != 1:
            print("FAIL composition-root selftest：make_unique 构造新增必须红")
            return 1
        escaped.unlink()
        baseline.write_text("\n".join(found[:-1]) + "\n", encoding="utf-8")
        if run(root, baseline) != 1:
            print("FAIL composition-root selftest：基线可收缩必须红")
            return 1
    print("composition-root selftest: ok")
    return 0


if __name__ == "__main__":
    parser = argparse.ArgumentParser(description="UI 内业务对象构造棘轮闸门")
    parser.add_argument("--root", type=Path, default=ROOT)
    parser.add_argument("--baseline", type=Path, default=BASELINE)
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args()  # 未知参数 exit 2（被静默忽略即假绿）
    sys.exit(selftest() if args.selftest else run(args.root, args.baseline))
