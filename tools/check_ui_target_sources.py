#!/usr/bin/env python3
"""Gate G1：新增 src/ui/** 源的 target 归属（警告档）。

规则（docs/build-gate.md#g1）：
  - 新增 src/ui/**/*.{cpp,h} 鼓励挂进具名域子库 paleo_ui_<domain>；
  - 过渡期允许挂裸 paleo_ui，但须在 PR 描述「target 归属」栏写明理由，或在
    cmake 源行/紧邻上方注释写 `# paleo_ui_source_reason: <理由>`；
  - 地震路径 src/ui/seismic3d/** 与 src/ui/seismicsection/**：C2a（paleo_ui_seismic）
    合并后必须归 paleo_ui_seismic。C2a 前只对「新增」报告；`--seismic-enforce`
    打开后对**全部**地震路径断言 owner == paleo_ui_seismic（存量也查）。

「新增」= 相对基线：基线默认 git merge-base(origin/master, HEAD)（含工作区与
untracked 新文件）；git 基线不可用时回落 tools/build-gate-baseline.json。
存量不报，所以干净 master 上 warn 档恒 exit 0。

用法：
  python tools/check_ui_target_sources.py                     # warn 档（默认）
  python tools/check_ui_target_sources.py --level error       # 违规 exit 1
  python tools/check_ui_target_sources.py --base origin/master
  python tools/check_ui_target_sources.py --baseline-mode file   # 只用 baseline 文件
  python tools/check_ui_target_sources.py --seismic-enforce   # C2a 后：地震路径存量也断言
  python tools/check_ui_target_sources.py --inventory         # 列出地震路径当前归属（C2a 对账）
  python tools/check_ui_target_sources.py --write-baseline    # 刷新 tools/build-gate-baseline.json
  python tools/check_ui_target_sources.py --selftest
退出码：0 = 无违规或仅 NOTE（warn 档）；1 = error 档有违规；2 = 基线不可解析/用法错误。
"""
import argparse
import json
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


def expected_target(src, targets):
    if g.SEISMIC_RE.match(src):
        if g.SEISMIC_TARGET in targets:
            return g.SEISMIC_TARGET
        return f"{g.SEISMIC_TARGET}（C2a 引入；C2a 前过渡允许 paleo_ui，PR 须写理由）"
    parts = src.split("/")
    if len(parts) >= 4:
        cand = "paleo_ui_" + parts[2].replace("-", "_")
        if cand in targets:
            return cand
        return f"paleo_ui_<domain>（具名域子库；{parts[2]}/ 目录目前没有 {cand}）"
    return "paleo_ui_<domain>（具名域子库）"


def owner_names(entries):
    return sorted({e["target"] for e in entries})


def where(entries):
    return ", ".join(sorted({f"{e['cmake']}:{e['line']}" for e in entries}))


def reasons_of(entries, key):
    for e in entries:
        if key in e.get("reasons", {}):
            return e["reasons"][key]
    return None


def analyze(cur, base, seismic_enforce=False):
    """返回 (findings, stats)。finding: dict(kind, severity_class, src, ...)"""
    findings = []
    base_files = set(base.get("ui_files", []))
    base_owners = base.get("owners", {})
    new_files = sorted(cur.ui_files - base_files)
    new_regs = sorted(s for s in cur.owners if s not in base_owners)
    moved_to_bare = sorted(
        s for s, v in cur.owners.items()
        if s in base_owners and g.BARE_UI in owner_names(v) and g.BARE_UI not in base_owners[s])
    candidates = []
    for s in new_files + new_regs + moved_to_bare:
        if s not in candidates:
            candidates.append(s)

    for s in candidates:
        entries = cur.owners.get(s, [])
        owners = owner_names(entries)
        seismic = bool(g.SEISMIC_RE.match(s))
        if not entries:
            if g.is_cpp(s):
                findings.append({"rule": "G1", "kind": "unregistered", "src": s,
                                 "owners": [], "seismic": seismic})
            continue  # 未登记的头文件不闸（多数头文件不进 target_sources）
        if g.BARE_UI in owners:
            reason = reasons_of(entries, "paleo_ui_source_reason")
            kind = "moved_to_bare_ui" if s in moved_to_bare and s not in new_files \
                and s not in new_regs else ("seismic_new_bare_ui" if seismic else "new_bare_ui")
            findings.append({"rule": "G1", "kind": kind, "src": s, "owners": owners,
                             "where": where(entries), "seismic": seismic, "exempt": reason})
        elif seismic and g.SEISMIC_TARGET not in owners and f"{g.SEISMIC_TARGET}_obj" not in owners:
            findings.append({"rule": "G1", "kind": "seismic_new_other", "src": s,
                             "owners": owners, "where": where(entries), "seismic": True,
                             "exempt": None})

    seismic_all = sorted(s for s in cur.owners if g.SEISMIC_RE.match(s))
    seismic_bare = [s for s in seismic_all
                    if g.BARE_UI in owner_names(cur.owners[s])]
    if seismic_enforce:
        flagged = {f["src"] for f in findings}
        for s in seismic_all:
            owners = owner_names(cur.owners[s])
            if (g.SEISMIC_TARGET in owners or f"{g.SEISMIC_TARGET}_obj" in owners) and g.BARE_UI not in owners:
                continue
            if s in flagged:
                for f in findings:
                    if f["src"] == s:
                        f["enforce"] = True
                continue
            findings.append({"rule": "G1", "kind": "seismic_stock_not_seismic_target", "src": s,
                             "owners": owners, "where": where(cur.owners[s]), "seismic": True,
                             "exempt": reasons_of(cur.owners[s], "paleo_ui_source_reason"),
                             "enforce": True})
    stats = {
        "ui_files": len(cur.ui_files),
        "registered": len(cur.owners),
        "new_candidates": len(candidates),
        "seismic_registered": len(seismic_all),
        "seismic_bare_ui": len(seismic_bare),
        "seismic_in_target": sum(1 for s in seismic_all
                                 if g.SEISMIC_TARGET in owner_names(cur.owners[s])
                                 or f"{g.SEISMIC_TARGET}_obj" in owner_names(cur.owners[s])),
        "has_seismic_target": g.SEISMIC_TARGET in cur.targets,
    }
    return findings, stats


def render(f, cur):
    exp = expected_target(f["src"], cur.targets)
    lines = []
    kind = f["kind"]
    tag = "NOTE"
    if kind == "unregistered":
        lines.append(f"{tag} [G1] 新增 ui 源未登记到任何 target（add_library/target_sources）")
        lines.append(f"  文件：{f['src']}")
        lines.append("  当前 owner：（无）")
        lines.append(f"  期望 target：{exp}")
        lines.append("  下一步：在 cmake/extra-<方向>.cmake 追加一行，挂到具名域子库：")
        lines.append(f"    target_sources(<paleo_ui_domain> PRIVATE {f['src']})")
        lines.append(f"  过渡期若只能挂 paleo_ui：行尾加 `# paleo_ui_source_reason: <理由>`，并在 PR 模板「target 归属」栏说明")
    else:
        heads = {
            "new_bare_ui": "新增 ui 源挂到裸 paleo_ui（过渡允许，PR 须说明理由）",
            "moved_to_bare_ui": "既有 ui 源被改挂到裸 paleo_ui（过渡允许，PR 须说明理由）",
            "seismic_new_bare_ui": "新增地震 ui 源挂到裸 paleo_ui（C2a 后必须 paleo_ui_seismic）",
            "seismic_new_other": "新增地震 ui 源未归 paleo_ui_seismic",
            "seismic_stock_not_seismic_target": "地震 ui 源未归 paleo_ui_seismic（--seismic-enforce）",
        }
        lines.append(f"{tag} [G1] {heads.get(kind, kind)}")
        lines.append(f"  文件：{f['src']}")
        lines.append(f"  当前 owner：{', '.join(f['owners'])}（{f.get('where', '')}）")
        lines.append(f"  期望 target：{exp}")
        if f.get("exempt"):
            lines.append(f"  已豁免：paleo_ui_source_reason: {f['exempt']}")
        else:
            tgt = g.SEISMIC_TARGET if f["seismic"] else "<paleo_ui_domain>"
            lines.append(f"  下一步：把该行改挂 `target_sources({tgt} PRIVATE {f['src']})`；")
            lines.append("    若确须留在 paleo_ui：在该源行尾或紧邻上方注释写 "
                         "`# paleo_ui_source_reason: <为何不能进子包>`，")
            lines.append("    并在 PR 模板「target 归属」栏填写同样理由")
    lines.append(f"  文档：{g.DOC}#g1-新-ui-源归属")
    return "\n".join(lines)


def is_violation(f):
    return not f.get("exempt")


def run(root=ROOT, level="warn", base="origin/master", baseline_file=None,
        baseline_mode="auto", seismic_enforce=False, inventory=False):
    cur = g.snapshot_from_worktree(root)
    if inventory:
        return inventory_report(cur)
    try:
        b, desc = g.resolve_baseline(root, base, baseline_file, baseline_mode)
    except g.BaselineError as e:
        print(f"NOTE [G1] 无法解析基线：{e}")
        print("  下一步：git fetch origin master 后重跑；或 --baseline-mode file 使用 "
              f"{g.BASELINE_REL}；或 python tools/check_ui_target_sources.py --write-baseline 生成")
        return 2
    findings, st = analyze(cur, b, seismic_enforce)
    print(f"Gate G1（ui 源归属，{'error' if level == 'error' else 'warn'} 档）：基线 = {desc}")
    if desc.startswith("baseline 文件"):
        stale = g.stale_baseline_entries(cur, b)
        stale_total = len(stale["owners"]) + len(stale["ui_files"]) + len(stale["tests"])
        if stale_total:
            print(f"NOTE [G1] 回落基线含 {stale_total} 条已迁出/删除的僵尸条目"
                  f"（owners {len(stale['owners'])} / ui_files {len(stale['ui_files'])} / tests {len(stale['tests'])}）；"
                  "刷新：python tools/check_ui_target_sources.py --write-baseline")
    print(f"  扫描 cmake {len(cur.cmake_scanned)} 个（含 cmake/paleo-modules-ui.cmake 与 extra-*.cmake）；"
          f"src/ui 源文件 {st['ui_files']}，已登记归属 {st['registered']}")
    print(f"  相对基线新增/改挂 ui 源 {st['new_candidates']} 个")
    seis_state = "已存在" if st["has_seismic_target"] else "尚未引入（C2a 前）"
    print(f"  地震路径 src/ui/seismic3d|seismicsection 已登记 {st['seismic_registered']}："
          f"owner 含裸 paleo_ui {st['seismic_bare_ui']}，归 {g.SEISMIC_TARGET} {st['seismic_in_target']}"
          f"；{g.SEISMIC_TARGET} {seis_state}"
          + ("；--seismic-enforce 已打开" if seismic_enforce else "；--seismic-enforce 关闭（存量不闸）"))
    violations = 0
    for f in findings:
        sev_error = (level == "error") or bool(f.get("enforce"))
        text = render(f, cur)
        if is_violation(f) and sev_error:
            text = text.replace("NOTE [G1]", "FAIL [G1]", 1)
            violations += 1
        print(text)
    n_ex = sum(1 for f in findings if f.get("exempt"))
    n_bad = sum(1 for f in findings if is_violation(f))
    if not findings:
        print("Gate G1：无新增违规（存量不在本闸范围）")
    else:
        print(f"Gate G1：报告 {len(findings)} 条（违规 {n_bad}，已豁免 {n_ex}）；"
              + (f"error 级 {violations} 条 → exit 1" if violations
                 else ("error 档无未豁免违规，exit 0" if level == "error" else
                       "warn 档只 NOTE，exit 0（升 error：--level error 或环境变量 PALEO_BUILD_GATE_LEVEL=error）")))
    return 1 if violations else 0


def inventory_report(cur):
    rows = sorted(s for s in cur.ui_files
                  if g.SEISMIC_RE.match(s))
    print(f"地震路径清单（src/ui/seismic3d|seismicsection）：{len(rows)} 个文件")
    for s in rows:
        entries = cur.owners.get(s, [])
        own = ", ".join(owner_names(entries)) if entries else "（未登记）"
        loc = f"（{where(entries)}）" if entries else ""
        print(f"  {s} -> {own}{loc}")
    print(f"  期望（C2a 后）：{g.SEISMIC_TARGET}；断言开关：--seismic-enforce")
    return 0


def write_baseline(root=ROOT, path=None):
    cur = g.snapshot_from_worktree(root)
    data = cur.to_baseline()
    import subprocess
    rev = subprocess.run(["git", "-C", str(root), "rev-parse", "--short=12", "HEAD"],
                         capture_output=True, text=True).stdout.strip()
    out = {"version": 1,
           "generated_from": rev,
           "note": "Gate 回落基线（git merge-base 不可用时使用）。刷新：python tools/check_ui_target_sources.py --write-baseline",
           **data}
    p = Path(path) if path else Path(root) / g.BASELINE_REL
    p.parent.mkdir(parents=True, exist_ok=True)
    p.write_text(json.dumps(out, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
    print(f"Gate：已写入 {p}（ui 源归属 {len(data['owners'])}，ui 文件 {len(data['ui_files'])}，测试 {len(data['tests'])}）")
    return 0


def main(argv=None):
    import os
    ap = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    ap.add_argument("--root", default=str(ROOT))
    ap.add_argument("--level", choices=["warn", "error"],
                    default=os.environ.get("PALEO_BUILD_GATE_LEVEL", "warn"))
    ap.add_argument("--base", default="origin/master", help="git 基线 ref（默认 origin/master）")
    ap.add_argument("--baseline", default=None, help=f"回落 baseline 文件（默认 {g.BASELINE_REL}）")
    ap.add_argument("--baseline-mode", choices=["auto", "git", "file"], default="auto")
    ap.add_argument("--seismic-enforce", action="store_true",
                    help="C2a 后打开：全部地震路径断言 owner == paleo_ui_seismic（error 级）")
    ap.add_argument("--inventory", action="store_true")
    ap.add_argument("--write-baseline", action="store_true")
    ap.add_argument("--selftest", action="store_true")
    a = ap.parse_args(argv)
    if a.selftest:
        import build_gate_selftest
        return build_gate_selftest.selftest_g1()
    if a.write_baseline:
        return write_baseline(Path(a.root), a.baseline)
    return run(Path(a.root), a.level, a.base, a.baseline, a.baseline_mode,
               a.seismic_enforce, a.inventory)


if __name__ == "__main__":
    sys.exit(main())
