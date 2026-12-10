#!/usr/bin/env python3
"""#973：UI 内业务对象构造棘轮闸门。

组装根应在 src/app。src/ui 只创建视图对象；新增 Workflow/Service/Controller/
Store 构造视为回归。基线只允许收缩，不允许新增。

用法：
  check_composition_root.py [--root PATH] [--baseline PATH]
  check_composition_root.py --selftest

口径：数的是 `new` 表达式，含带命名空间限定的形式（`new seismic::SeismicTaskService`）。
限定名曾让两处兜底构造既不进基线也不被拦，--selftest 钉住这一形态必须被打红。
注释与字符串里的字样不算构造；`new Outer::Nested` 构造的是嵌套类型，不归到 Outer。
不在闸内（已知盲区，扩闸要先裁决存量怎么进基线）：`std::make_unique` /
`std::make_shared` 与栈构造——src/ui 现有 11 处。
"""
import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASELINE = ROOT / "tools/composition-root-baseline.txt"
PATTERN = re.compile(
    r"\bnew\s+((?:[A-Za-z_][A-Za-z0-9_]*::)*[A-Za-z_][A-Za-z0-9_]*"
    r"(?:Workflow|Service|Controller|Store))(?!::)\b")
# 注释与字符串整体抹成空白（保留换行，行号不漂移）：说明文字里的 "new XService" 不算构造。
_CODE_ONLY_RE = re.compile(
    r'"(?:\\.|[^"\\])*"|\'(?:\\.|[^\'\\])*\'|//[^\n]*|/\*.*?\*/', re.S)


def collect(root=ROOT):
    found = []
    for path in sorted((root / "src/ui").rglob("*.cpp")):
        raw = path.read_text(encoding="utf-8", errors="replace")
        text = _CODE_ONLY_RE.sub(lambda m: re.sub(r"[^\n]", " ", m.group()), raw)
        for number, line in enumerate(text.splitlines(), 1):
            for match in PATTERN.finditer(line):
                # 基线第三栏记叶子类名：限定名写法（ns::XService）与无限定名同一口径。
                found.append(
                    f"{path.relative_to(root).as_posix()}:{number}:"
                    f"{match.group(1).rsplit('::', 1)[-1]}")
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
    """合成树：限定名与无限定名的业务对象构造都必须被收；注释/字符串里的字样、
    嵌套类型、非业务后缀都不算。再对 run() 验证「新增即红 / 可收缩即红 / 相等即绿」。"""
    import tempfile

    with tempfile.TemporaryDirectory() as tmp:
        root = Path(tmp)
        ui = root / "src" / "ui" / "pages"
        ui.mkdir(parents=True)
        (root / "src" / "app").mkdir()
        (root / "src" / "app" / "main.cpp").write_text(
            "auto *x = new AppWorkflow(parent);\n", encoding="utf-8")
        (ui / "x.cpp").write_text(
            "auto *panel = new SomePanel(parent);\n"
            "auto value = std::make_unique<int>(1);\n"
            "auto *a = new FolderImportWorkflow(parent);\n"
            "auto *b = new seismic::SeismicTaskService(svc, 256, this);\n"
            "auto *c = new paleo::petrophys::PetroPhysTaskService(svc, store, this);\n"
            "// 说明文字：这里不再 new seismic::SeismicTaskService(svc, 256, this)\n"
            "auto note = QStringLiteral(\"was new FolderImportWorkflow(parent)\");\n"
            "auto guard = new FolderImportWorkflow::CancelImport();\n"
            "auto *next = new FolderImportWorkflow::CancelImport(), *d = new ReleaseStore(p);\n",
            encoding="utf-8")
        found = collect(root)
        if [item.rsplit(":", 1)[-1] for item in found] != [
                "FolderImportWorkflow", "SeismicTaskService", "PetroPhysTaskService",
                "ReleaseStore"]:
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
            "auto *d = new seismic::SeismicTaskService(svc, 256, this);\n", encoding="utf-8")
        if run(root, baseline) != 1:
            print("FAIL composition-root selftest：限定名构造新增必须红")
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
