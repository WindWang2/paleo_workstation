#!/usr/bin/env python3
"""巨库源冻结闸（模块化 P0）：禁止新源文件挂进 paleo_ui_shell / paleo_workflow_session / paleo_services_core。

口径（AGENTS.md「初冻基线」）：
  - 基线 = tools/giant-lib-sources-baseline.json，记录三巨库当前已登记源集合；
  - 扫描侧复用 tools/check_module_sources.py 的生产构建图解析（与 module-sources
    清单同源），避免两套 CMake 文法；
  - **新增**（当前有、基线无）→ 红：新功能源须进 paleo_*_<feature> 子库，
    不得再 target_sources 追加进裸巨库；
  - **可收缩**（基线有、当前无）→ 非 strict 仅提示，--strict 红（逼基线删行）；
  - 基线 **只缩不涨**：--write-baseline 拒绝写入比旧基线更大的集合
    （首次生成除外）。

用法：
  python tools/check_giant_lib_sources.py
  python tools/check_giant_lib_sources.py --strict
  python tools/check_giant_lib_sources.py --write-baseline
  python tools/check_giant_lib_sources.py --selftest
退出码：0 绿；1 有新增或（--strict 下）可收缩未收敛；2 用法/基线损坏。
"""
from __future__ import annotations

import argparse
import json
import sys
import tempfile
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import check_module_sources as ms  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]
BASELINE_REL = "tools/giant-lib-sources-baseline.json"
GIANT_TARGETS = ("paleo_ui_shell", "paleo_workflow_session", "paleo_services_core")
# P3i：paleo_workflow 已变为 INTERFACE 伞；巨库冻结跟踪 session 壳
DOC = "docs/build-gate.md#巨库源冻结"

if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")


def current_giant_sources(root: Path) -> dict[str, list[str]]:
    inventory, errors = ms.scan_inventory(root)
    if errors:
        raise RuntimeError("module_sources 扫描失败：\n" + "\n".join(errors))
    out: dict[str, list[str]] = {}
    modules = inventory.get("modules", {})
    for target in GIANT_TARGETS:
        entry = modules.get(target) or modules.get(f"{target}_obj")
        if entry is None:
            raise RuntimeError(f"扫描结果缺少巨库 target：{target}")
        out[target] = list(entry.get("sources", []))
    return out


def load_baseline(path: Path) -> dict:
    data = json.loads(path.read_text(encoding="utf-8"))
    if not isinstance(data, dict) or "targets" not in data:
        raise ValueError(f"基线缺少 targets：{path}")
    targets = data["targets"]
    if not isinstance(targets, dict):
        raise ValueError(f"基线 targets 不是对象：{path}")
    for t in GIANT_TARGETS:
        if t not in targets or not isinstance(targets[t], list):
            raise ValueError(f"基线缺少列表 {t}：{path}")
        if len(targets[t]) != len(set(targets[t])):
            raise ValueError(f"基线列表 {t} 含重复项：{path}")
    return data


def compare(current: dict[str, list[str]], baseline_targets: dict) -> tuple[dict, dict]:
    added: dict[str, list[str]] = {}
    removed: dict[str, list[str]] = {}
    for t in GIANT_TARGETS:
        cur = set(current[t])
        base = set(baseline_targets[t])
        a = sorted(cur - base)
        r = sorted(base - cur)
        if a:
            added[t] = a
        if r:
            removed[t] = r
    return added, removed


def git_head(root: Path) -> str:
    import subprocess
    try:
        out = subprocess.run(
            ["git", "-C", str(root), "rev-parse", "--short=12", "HEAD"],
            capture_output=True, check=True, text=True,
        )
        return out.stdout.strip()
    except (OSError, subprocess.CalledProcessError):
        return "unknown"


def write_baseline(root: Path, path: Path, current: dict[str, list[str]], force_grow: bool = False) -> None:
    if path.is_file():
        old = load_baseline(path)
        for t in GIANT_TARGETS:
            old_set = set(old["targets"][t])
            new_set = set(current[t])
            grew = sorted(new_set - old_set)
            if grew and not force_grow:
                raise SystemExit(
                    f"拒绝写入：{t} 相对旧基线新增 {len(grew)} 个源（基线只缩不涨）。\n"
                    f"  例：{', '.join(grew[:5])}\n"
                    f"  新功能请挂 paleo_*_<feature>；若确需改基线口径，先把源迁出巨库。"
                )
    payload = {
        "version": 1,
        "generated_from": git_head(root),
        "note": (
            "巨库源初冻基线（paleo_ui_shell / paleo_workflow_session / paleo_services_core）。"
            "只缩不涨；刷新：python tools/check_giant_lib_sources.py --write-baseline。"
            "规则见 docs/build-gate.md。"
        ),
        "targets": {t: list(current[t]) for t in GIANT_TARGETS},
    }
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(payload, ensure_ascii=False, indent=2) + "\n", encoding="utf-8")
    total = sum(len(v) for v in payload["targets"].values())
    print(f"已写 {path.relative_to(root)}（{total} 个源；from {payload['generated_from']}）")


def report(current: dict[str, list[str]], added: dict, removed: dict, strict: bool) -> int:
    for t in GIANT_TARGETS:
        print(f"  {t}: 当前 {len(current[t])} 个源")
    rc = 0
    if added:
        rc = 1
        print(f"FAIL [巨库源冻结] 相对基线新增源文件（须挂 paleo_*_<feature>，见 {DOC}）：")
        for t, files in added.items():
            for f in files:
                print(f"  + {t} <- {f}")
    if removed:
        if strict:
            rc = 1
            print("FAIL [巨库源冻结] 基线可收缩（源已迁出巨库；请 --write-baseline 删行）：")
        else:
            print("NOTE [巨库源冻结] 基线可收缩（非 strict 不红；收敛后请 --write-baseline）：")
        for t, files in removed.items():
            for f in files:
                print(f"  - {t} </- {f}")
    if rc == 0 and not removed:
        print("巨库源冻结：与基线一致，无新增")
    elif rc == 0:
        print("巨库源冻结：无新增（存在可收缩项，见上）")
    return rc


def selftest() -> int:
    with tempfile.TemporaryDirectory() as td:
        root = Path(td)
        (root / "cmake").mkdir()
        (root / "tools").mkdir()

        def touch(rel: str) -> None:
            p = root / rel
            p.parent.mkdir(parents=True, exist_ok=True)
            p.write_text("// fixture\n", encoding="utf-8")

        for rel in ["src/ui/a.cpp", "src/ui/b.cpp", "src/workflow/w1.cpp", "src/services/s1.cpp"]:
            touch(rel)
        (root / "cmake/paleo-modules-ui.cmake").write_text(
            "add_library(paleo_ui_shell STATIC src/ui/a.cpp src/ui/b.cpp)\n"
            "add_library(paleo_workflow_session STATIC src/workflow/w1.cpp)\n"
            "add_library(paleo_services_core STATIC src/services/s1.cpp)\n",
            encoding="utf-8",
        )
        cur = current_giant_sources(root)
        assert cur["paleo_ui_shell"] == ["src/ui/a.cpp", "src/ui/b.cpp"], cur
        base_path = root / BASELINE_REL
        write_baseline(root, base_path, cur)

        # 基线列表不得含重复项（set 比较会掩盖重复，--write-baseline 也应拒绝坏基线）
        dup = load_baseline(base_path)
        dup["targets"]["paleo_ui_shell"].append("src/ui/a.cpp")
        dup_path = root / "tools/dup-baseline.json"
        dup_path.write_text(json.dumps(dup), encoding="utf-8")
        try:
            load_baseline(dup_path)
            raise AssertionError("expected load_baseline to reject duplicate entries")
        except ValueError:
            pass

        # 正向：与基线一致 → 0
        added, removed = compare(cur, load_baseline(base_path)["targets"])
        assert not added and not removed

        # 反向：巨库追加新源 → 红（文件与 target_sources 同时出现，避免 orphan 扫描红）
        touch("src/ui/feat/c.cpp")
        (root / "cmake/extra-grow.cmake").write_text(
            "target_sources(paleo_ui_shell PRIVATE src/ui/feat/c.cpp)\n",
            encoding="utf-8",
        )
        cur2 = current_giant_sources(root)
        added, removed = compare(cur2, load_baseline(base_path)["targets"])
        assert added.get("paleo_ui_shell") == ["src/ui/feat/c.cpp"], added
        assert report(cur2, added, removed, strict=False) == 1

        # 迁出后可收缩；strict 红
        (root / "cmake/extra-grow.cmake").unlink()
        (root / "src/ui/feat/c.cpp").unlink()
        (root / "cmake/paleo-modules-ui.cmake").write_text(
            "add_library(paleo_ui_shell STATIC src/ui/a.cpp)\n"
            "add_library(paleo_ui_feat STATIC src/ui/b.cpp)\n"
            "add_library(paleo_workflow_session STATIC src/workflow/w1.cpp)\n"
            "add_library(paleo_services_core STATIC src/services/s1.cpp)\n",
            encoding="utf-8",
        )
        cur3 = current_giant_sources(root)
        added, removed = compare(cur3, load_baseline(base_path)["targets"])
        assert not added and removed.get("paleo_ui_shell") == ["src/ui/b.cpp"], removed
        assert report(cur3, added, removed, strict=False) == 0
        assert report(cur3, added, removed, strict=True) == 1

        # write-baseline 拒绝上涨
        (root / "cmake/paleo-modules-ui.cmake").write_text(
            "add_library(paleo_ui_shell STATIC src/ui/a.cpp src/ui/b.cpp)\n"
            "add_library(paleo_workflow_session STATIC src/workflow/w1.cpp)\n"
            "add_library(paleo_services_core STATIC src/services/s1.cpp)\n",
            encoding="utf-8",
        )
        touch("src/ui/feat/c.cpp")
        (root / "cmake/extra-grow.cmake").write_text(
            "target_sources(paleo_ui_shell PRIVATE src/ui/feat/c.cpp)\n",
            encoding="utf-8",
        )
        grew = False
        try:
            write_baseline(root, base_path, current_giant_sources(root))
        except SystemExit:
            grew = True
        assert grew, "expected write-baseline to reject growth"
    print("check_giant_lib_sources selftest: OK")
    return 0


def main(argv=None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--root", default=str(ROOT))
    parser.add_argument("--baseline", default=None, help="基线 JSON（默认 tools/giant-lib-sources-baseline.json）")
    parser.add_argument("--strict", action="store_true", help="可收缩未删行也红")
    parser.add_argument("--write-baseline", action="store_true")
    parser.add_argument("--selftest", action="store_true")
    args = parser.parse_args(argv)
    if args.selftest:
        return selftest()

    root = Path(args.root).resolve()
    baseline_path = Path(args.baseline) if args.baseline else root / BASELINE_REL
    try:
        current = current_giant_sources(root)
    except RuntimeError as e:
        print(f"FAIL [巨库源冻结] {e}", file=sys.stderr)
        return 2

    if args.write_baseline:
        try:
            write_baseline(root, baseline_path, current)
        except SystemExit as e:
            print(str(e), file=sys.stderr)
            return 1
        return 0

    if not baseline_path.is_file():
        print(f"FAIL [巨库源冻结] 缺少基线 {baseline_path}；先 --write-baseline", file=sys.stderr)
        return 2
    try:
        baseline = load_baseline(baseline_path)
    except (OSError, ValueError, json.JSONDecodeError) as e:
        print(f"FAIL [巨库源冻结] 基线不可用：{e}", file=sys.stderr)
        return 2

    print(f"巨库源冻结：基线 {baseline_path.relative_to(root)} (from {baseline.get('generated_from', '?')})")
    added, removed = compare(current, baseline["targets"])
    return report(current, added, removed, strict=args.strict)


if __name__ == "__main__":
    sys.exit(main())
