#!/usr/bin/env python3
"""Gate G2：新增 add_paleo_test 的链接策略（PR-4.4 起阻断档，默认 error）。

规则（docs/build-gate.md#g2）：
  - 相对基线**新增**的 add_paleo_test，或既有测试**新加上**的重库链接，若 LIBS 含
    裸 `paleo_ui` 或 `paleo_core`（含省略 LIBS 回落 paleo_core 的旧式单参调用）→ NOTE；
  - 豁免：在 add_paleo_test 同行尾、调用体内或紧邻上方注释写
      `# paleo_ui_link_reason: <为何必须链 paleo_ui>`
      `# paleo_core_link_reason: <为何必须链 paleo_core>`
  - 口径（G3）：`\\bpaleo_ui\\b` 精确匹配，排除 paleo_ui_*——`paleo_ui_deps`、
    `paleo_ui_seismic` 不算重链（不计入 LIBS paleo_ui = 155）。

基线默认 git merge-base(origin/master, HEAD)；不可用时回落 tools/build-gate-baseline.json。

用法：
  python tools/check_test_link_policy.py                  # error 档（默认，PR-4.4 起阻断）
  python tools/check_test_link_policy.py --level error    # 违规 exit 1
  python tools/check_test_link_policy.py --base <ref>
  python tools/check_test_link_policy.py --baseline-mode file
  python tools/check_test_link_policy.py --inventory      # 存量重链计数（155 口径）
  python tools/check_test_link_policy.py --selftest
退出码：0 = 无违规或仅 NOTE（warn 档）；1 = error 档有违规；2 = 基线不可解析/用法错误。
"""
import argparse
import os
import sys
from pathlib import Path

sys.path.insert(0, str(Path(__file__).resolve().parent))
import build_gate_common as g  # noqa: E402

ROOT = Path(__file__).resolve().parents[1]

# Windows 裸跑时控制台可能是 cp1252：中文报告行直接 UnicodeEncodeError 假红
# （与 check_layering.py / check_docs_drift.py 同款守卫）。
if hasattr(sys.stdout, "reconfigure"):
    sys.stdout.reconfigure(encoding="utf-8", errors="replace")
    sys.stderr.reconfigure(encoding="utf-8", errors="replace")

PREFERRED = "paleo_algorithms / paleo_services / paleo_workflow_* / paleo_ui_seismic（C2a 后）"


def entry_libs(e):
    libs = set(e["libs"])
    if e["implicit_core"]:
        libs.add("paleo_core")
    return libs


def test_libs(entries):
    libs = set()
    for e in entries:
        libs |= entry_libs(e)
    return libs


def reasons(entries, key):
    for e in entries:
        if key in e.get("reasons", {}):
            return e["reasons"][key]
    return None


def where(entries):
    return ", ".join(sorted({f"{e['cmake']}:{e['line']}" for e in entries}))


def analyze(cur, base):
    base_tests = base.get("tests", {})
    findings = []
    for name, entries in sorted(cur.tests.items()):
        libs = test_libs(entries)
        hits = [l for l in g.HEAVY_LIBS if l in libs]
        if not hits:
            continue
        is_new = name not in base_tests
        prev = set(base_tests.get(name, []))
        new_hits = hits if is_new else [h for h in hits if h not in prev]
        if not new_hits:
            continue
        implicit = any(e["implicit_core"] for e in entries)
        for h in new_hits:
            key = "paleo_ui_link_reason" if h == "paleo_ui" else "paleo_core_link_reason"
            findings.append({
                "rule": "G2", "test": name, "lib": h,
                "kind": "new_test" if is_new else "existing_test_added_heavy_lib",
                "libs": sorted(libs), "implicit_core": implicit and h == "paleo_core",
                "where": where(entries), "exempt": reasons(entries, key),
            })
    stock_ui = sum(1 for v in cur.tests.values() if "paleo_ui" in test_libs(v))
    stock_core = sum(1 for v in cur.tests.values() if "paleo_core" in test_libs(v))
    stats = {"tests": len(cur.tests), "stock_ui": stock_ui, "stock_core": stock_core,
             "new_tests": sum(1 for n in cur.tests if n not in base_tests)}
    return findings, stats


def render(f):
    key = "paleo_ui_link_reason" if f["lib"] == "paleo_ui" else "paleo_core_link_reason"
    head = ("新增测试链接重库 " if f["kind"] == "new_test" else "既有测试新加上重库 ") + f["lib"]
    lines = [f"NOTE [G2] {head}",
             f"  测试：{f['test']}（{f['where']}）"]
    libs = " ".join(f["libs"]) if f["libs"] else "（无）"
    if f["implicit_core"]:
        libs += "（省略 LIBS → add_paleo_test 默认 paleo_core）"
    lines.append(f"  当前 LIBS：{libs}")
    lines.append(f"  期望：最小闭包，优先 {PREFERRED}；paleo_core 几乎不应出现在新测试")
    if f["exempt"]:
        lines.append(f"  已豁免：{key}: {f['exempt']}")
    else:
        lines.append(f"  下一步：把 LIBS 收窄到上面的最小集；确须链 {f['lib']} 时在该 add_paleo_test 同行尾或紧邻上方注释写：")
        lines.append(f"    # {key}: <原因，例如 needs Widgets shell for SeismicSectionDockWidget>")
        lines.append("    并在 PR 模板「测试链接」栏填写同样理由")
    lines.append(f"  文档：{g.DOC}#g2-新测试链接策略")
    return "\n".join(lines)


def run(root=ROOT, level="warn", base="origin/master", baseline_file=None,
        baseline_mode="auto", inventory=False):
    cur = g.snapshot_from_worktree(root)
    if inventory:
        ui = sorted(n for n, v in cur.tests.items() if "paleo_ui" in test_libs(v))
        core = sorted(n for n, v in cur.tests.items() if "paleo_core" in test_libs(v))
        deps = sorted(n for n, v in cur.tests.items() if "paleo_ui_deps" in test_libs(v))
        print(f"测试链接存量（G3 口径：\\bpaleo_ui\\b 精确匹配，排除 paleo_ui_*）")
        print(f"  逻辑测试注册共 {len(cur.tests)} 个（add_paleo_test + batch TESTS）")
        print(f"  LIBS 含裸 paleo_ui：{len(ui)}")
        print(f"  LIBS 含 paleo_core（含省略 LIBS 默认）：{len(core)}")
        print(f"  LIBS 含 paleo_ui_deps（不计入上面 paleo_ui）：{len(deps)}")
        return 0
    try:
        b, desc = g.resolve_baseline(root, base, baseline_file, baseline_mode)
    except g.BaselineError as e:
        print(f"NOTE [G2] 无法解析基线：{e}")
        print("  下一步：git fetch origin master 后重跑；或 --baseline-mode file 使用 "
              f"{g.BASELINE_REL}；或 python tools/check_ui_target_sources.py --write-baseline 生成")
        return 2
    findings, st = analyze(cur, b)
    print(f"Gate G2（新测试链接，{'error' if level == 'error' else 'warn'} 档）：基线 = {desc}")
    print(f"  逻辑测试注册共 {st['tests']} 个（add_paleo_test + batch TESTS）；存量 LIBS 含裸 paleo_ui {st['stock_ui']}"
          f"（155 口径，paleo_ui_deps 不计），含 paleo_core {st['stock_core']}；相对基线新增测试 {st['new_tests']} 个")
    violations = 0
    for f in findings:
        text = render(f)
        if not f["exempt"] and level == "error":
            text = text.replace("NOTE [G2]", "FAIL [G2]", 1)
            violations += 1
        print(text)
    n_ex = sum(1 for f in findings if f["exempt"])
    n_bad = len(findings) - n_ex
    if not findings:
        print("Gate G2：无新增重链（存量不在本闸范围）")
    else:
        print(f"Gate G2：报告 {len(findings)} 条（违规 {n_bad}，已豁免 {n_ex}）；"
              + (f"error 级 {violations} 条 → exit 1" if violations
                 else ("error 档无未豁免违规，exit 0" if level == "error" else
                       "warn 档只 NOTE，exit 0（升 error：--level error 或环境变量 PALEO_BUILD_GATE_LEVEL=error）")))
    return 1 if violations else 0


def main(argv=None):
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--level", choices=["warn", "error"],
                    default="error",
                    help="PR-4.4 起默认 error（阻断档）；--level warn 仅供本地诊断，CI/ctest 不使用")
    ap.add_argument("--base", default="origin/master")
    ap.add_argument("--baseline", default=None)
    ap.add_argument("--baseline-mode", choices=["auto", "git", "file"], default="auto")
    ap.add_argument("--inventory", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        import build_gate_selftest
        return build_gate_selftest.selftest_g2()
    return run(Path(a.root), a.level, a.base, a.baseline, a.baseline_mode, a.inventory)


if __name__ == "__main__":
    sys.exit(main())
