#!/usr/bin/env python3
"""P5 前哨：冻结 LINK_GROUP:RESCAN 配对，只缩不涨。

真正去掉 RESCAN 需要工厂/插件式注册并在完整链接（含 GNU ld）上验证。
本闸仅防止新的 ui⇄子库 RESCAN 配对在无验证情况下继续增生。
"""
from __future__ import annotations

import argparse
import json
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
RESCAN_RE = re.compile(
    r"LINK_GROUP:RESCAN,\$<TARGET_FILE:([A-Za-z0-9_]+)>,\$<TARGET_FILE:([A-Za-z0-9_]+)>>"
)
DEFAULT_BASELINE = ROOT / "tools" / "ui-rescan-baseline.json"


def collect(root: Path) -> list[dict]:
    rows: list[dict] = []
    for path in sorted((root / "cmake").glob("*.cmake")):
        text = path.read_text(encoding="utf-8", errors="replace")
        for i, line in enumerate(text.splitlines(), 1):
            for m in RESCAN_RE.finditer(line):
                a, b = m.group(1), m.group(2)
                pair = tuple(sorted((a, b)))
                rows.append(
                    {
                        "file": str(path.relative_to(root)).replace("\\", "/"),
                        "line": i,
                        "a": pair[0],
                        "b": pair[1],
                    }
                )
    rows.sort(key=lambda r: (r["a"], r["b"], r["file"], r["line"]))
    return rows


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--root", type=Path, default=ROOT)
    ap.add_argument("--baseline", type=Path, default=DEFAULT_BASELINE)
    ap.add_argument("--write-baseline", action="store_true")
    args = ap.parse_args()
    rows = collect(args.root)
    if args.write_baseline:
        payload = {
            "version": 1,
            "note": "UI LINK_GROUP:RESCAN 初冻基线（P5 前哨）。只缩不涨；删除 RESCAN 须完整链接验证。",
            "pairs": rows,
        }
        args.baseline.write_text(json.dumps(payload, indent=2, ensure_ascii=False) + "\n", encoding="utf-8")
        print(f"已写 {args.baseline}（{len(rows)} 对）")
        return 0
    if not args.baseline.exists():
        print(f"缺少基线：{args.baseline}（先 --write-baseline）")
        return 2
    base = json.loads(args.baseline.read_text(encoding="utf-8"))
    base_keys = {(p["a"], p["b"], p["file"]) for p in base.get("pairs", [])}
    cur_keys = {(p["a"], p["b"], p["file"]) for p in rows}
    added = sorted(cur_keys - base_keys)
    removed = sorted(base_keys - cur_keys)
    print(f"UI RESCAN 冻结：基线 {len(base_keys)} 对，当前 {len(cur_keys)} 对")
    if added:
        print("新增 RESCAN 配对（禁止，除非完成 P5 破环并刷新基线）：")
        for a, b, f in added:
            print(f"  + {a} ⇄ {b}  ({f})")
        return 1
    if removed:
        print(f"可收缩 {len(removed)} 对（已删除 RESCAN，保持基线或 --write-baseline 收缩）")
        for a, b, f in removed:
            print(f"  - {a} ⇄ {b}  ({f})")
    else:
        print("与基线一致，无新增")
    return 0


if __name__ == "__main__":
    sys.exit(main())
