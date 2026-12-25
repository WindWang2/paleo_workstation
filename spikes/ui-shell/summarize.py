#!/usr/bin/env python3
"""汇总 P0 探针的原始 JSON。用法：summarize.py probe-*.json（同一引擎的多次运行合并统计）。

只做计数和分位数，不套通过线；通过线见 docs/designs/WORKBENCH_SHELL_PLAN.md §7。
"""
import json
import statistics
import sys
from collections import defaultdict
from pathlib import Path

HIT = {2: "CAPTION", 9: "MAXBUTTON", 10: "LEFT", 11: "RIGHT", 12: "TOP", 15: "BOTTOM", 17: "BOTTOMRIGHT", 1: "CLIENT"}


def pct(values, q):
    values = sorted(values)
    return values[min(len(values) - 1, int(round(q * (len(values) - 1))))]


def web(state):
    token, _, scroll = state["webState"].partition("|")
    return token, scroll


def state_losses(rows):
    """一组操作里，各类状态丢了几次。"""
    out = defaultdict(int)
    for r in rows:
        b, a = r["before"], r["after"]
        out["n"] += 1
        out["camera_lost"] += not a["cameraKept"]
        out["gl_rebuilds"] += a["glGeneration"] - b["glGeneration"]
        out["gl_not_ready"] += not a["glReady"]
        if "timeout" in (web(a)[0], web(b)[0]):
            out["web_no_answer"] += 1
        else:
            out["web_reloaded"] += web(a)[0] != web(b)[0]
            out["web_scroll_lost"] += web(a)[1] != web(b)[1]
        out["web_crashes"] += a["webCrashes"] - b["webCrashes"]
        out["map_renders"] += a["mapRenders"] - b["mapRenders"]
        out["map_extent_changed"] += a["mapExtent"] != b["mapExtent"]
        out["main_hwnd_changed"] += a["mainHwnd"] != b["mainHwnd"]
        out["view_reparents"] += sum(v for k, v in r["events"].items() if k.endswith(".parentChange"))
    return dict(out)


def visual(rows):
    settled = [r["settledMs"] for r in rows if r["settledMs"] >= 0]
    blank = [r for r in rows if r["blankFrames"]]
    out = {
        "n": len(rows),
        "never_settled": len(rows) - len(settled),
        "with_blank": len(blank),
        "blank_ms_max": round(max((r["blankMs"] for r in rows), default=0), 1),
        "blank_colors": sorted({tuple(c) for r in blank for c in r["blankColors"]})[:4],
        "op_ms_median": round(statistics.median(r["opMs"] for r in rows), 1),
        "sample_gap_ms_p95": round(pct([r["maxSampleGapMs"] for r in rows], 0.95), 1),
    }
    if settled:
        out.update(settled_ms_median=round(statistics.median(settled), 1), settled_ms_p95=round(pct(settled, 0.95), 1),
                   settled_ms_max=round(max(settled), 1))
    return out


def layout_mismatch(saved, restored, tol=2):
    bad = []
    for key, want in saved.items():
        got = restored[key]
        if key == "leftPanel":
            if want != got:
                bad.append(f"leftPanel {want}->{got}")
            continue
        for flag in ("floating", "visible"):
            if want[flag] != got[flag]:
                bad.append(f"{key}.{flag} {want[flag]}->{got[flag]}")
        if want["rect"] and got["rect"] and any(abs(a - b) > tol for a, b in zip(want["rect"], got["rect"])):
            bad.append(f"{key}.rect {want['rect']}->{got['rect']}")
    return bad


def show(title, data):
    print(f"  {title}: " + ", ".join(f"{k}={v}" for k, v in data.items()))


def main(paths):
    runs = defaultdict(list)
    for p in paths:
        d = json.loads(Path(p).read_text(encoding="utf-8"))
        runs[d["engine"]].append((Path(p).name, d))
    for engine, items in sorted(runs.items()):
        print(f"\n== {engine}  runs={len(items)}")
        for name, d in items:
            print(f"  [{name}] dpr={d['dpr']} style={d['style']} glShared={d.get('glShared')}"
                  f" separationMin={min(d['separation'].values()):.1f} aborted={d.get('aborted')}")
        rows = [r for _, d in items for r in d["transitions"]]
        for phase in ("switch", "split", "unsplit", "float", "redock"):
            sel = [r for r in rows if r["phase"] == phase]
            if not sel:
                continue
            show(f"{phase} state", state_losses(sel))
            if phase in ("switch", "redock"):
                for target in sorted({r["to"] for r in sel}):
                    show(f"{phase} -> {target}", visual([r for r in sel if r["to"] == target]))
        for name, d in items:
            print(f"  [{name}] hidden tabs: " + json.dumps(d["hiddenTabs"]))
            for when in ("hitTestStart", "hitTestEnd"):
                h = d.get(when, {})
                print(f"  [{name}] {when}: " + ", ".join(
                    f"{k}={HIT.get(v, v)}" for k, v in h.items() if k not in ("customFrame", "style")) + f" style={h.get('style')}")
            print(f"  [{name}] hwnd {d.get('mainHwndStart')} -> {d['mainHwndEnd']},"
                  f" private MB {d.get('privateBytesStart', 0) / 2**20:.0f} -> {d['privateBytesEnd'] / 2**20:.0f}")
            lay = d.get("layout")
            if lay:
                loss = state_losses([{"before": lay["before"], "after": lay["after"], "events": {}}])
                print(f"  [{name}] layout ok={lay['ok']} restoreMs={lay['restoreMs']:.0f}"
                      f" mismatch={layout_mismatch(lay['saved'], lay['restored']) or 'none'}"
                      f" cameraLost={loss['camera_lost']} webReloaded={loss.get('web_reloaded')}")


if __name__ == "__main__":
    if len(sys.argv) < 2:
        sys.exit(__doc__)
    main(sys.argv[1:])
