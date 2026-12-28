#!/usr/bin/env python3
"""Header transitive TU fan-out ratchet gate (PR-1.1).

Measures direct and transitive src/ translation-unit (.cpp/.cc/.cxx) fan-out
for tracked high-fan-out headers under src/. Ratchet-only: tracked headers may
shrink freely, but growing above tools/header-fanout-baseline.json fails.

Usage:
  python3 tools/check_header_fanout.py             # compare against baseline
  python3 tools/check_header_fanout.py --strict    # same (explicit CI flag)
  python3 tools/check_header_fanout.py --update    # refresh baseline to current
  python3 tools/check_header_fanout.py --selftest  # run internal self-tests
"""

from __future__ import annotations

import argparse
import json
import os
import re
import sys
import tempfile
from collections import defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
BASELINE_PATH = ROOT / "tools" / "header-fanout-baseline.json"
INCLUDE_RE = re.compile(r'^\s*#\s*include\s*"([^"]+)"', re.MULTILINE)
TU_SUFFIXES = (".cpp", ".cc", ".cxx")
ALL_SUFFIXES = (".h", ".hpp", ".cpp", ".cc", ".cxx")

DEFAULT_TRACKED = (
    "catalog/catalogindex.h",
    "catalog/datacatalog.h",
    "catalog/datacatalog_types.h",
    "catalog/icatalogreader.h",
    "catalog/icatalogwriter.h",
    "catalog/catalog_ids.h",
    "catalog/well_catalog_types.h",
    "catalog/seismic_catalog_types.h",
    "catalog/mapping_catalog_types.h",
    "catalog/datacatalog_read.h",
    "catalog/catalogquery.h",
    "ui/paleotheme.h",
    "services/paleotaskservice.h",
)


def compute_fanout(src_dir: Path) -> tuple[int, dict[str, int], dict[str, int]]:
    all_files: dict[str, Path] = {}
    for p in src_dir.rglob("*"):
        if p.is_file() and p.suffix in ALL_SUFFIXES:
            rel = p.relative_to(src_dir).as_posix()
            all_files[rel] = p

    def resolve(from_rel: str, inc: str) -> str | None:
        cand = os.path.normpath((Path(from_rel).parent / inc).as_posix()).replace("\\", "/")
        if cand in all_files:
            return cand
        cand2 = os.path.normpath(inc).replace("\\", "/")
        if cand2 in all_files:
            return cand2
        return None

    direct_deps: dict[str, set[str]] = {}
    for rel, path in all_files.items():
        text = path.read_text(encoding="utf-8", errors="replace")
        deps: set[str] = set()
        for m in INCLUDE_RE.finditer(text):
            resolved = resolve(rel, m.group(1))
            if resolved:
                deps.add(resolved)
        direct_deps[rel] = deps

    tus = [r for r in all_files if r.endswith(TU_SUFFIXES)]
    direct_in: dict[str, int] = defaultdict(int)
    trans_in: dict[str, int] = defaultdict(int)

    for tu in tus:
        for dep in direct_deps[tu]:
            direct_in[dep] += 1
        seen: set[str] = set()
        stack = list(direct_deps[tu])
        while stack:
            cur = stack.pop()
            if cur in seen:
                continue
            seen.add(cur)
            for nxt in direct_deps.get(cur, ()):
                if nxt not in seen:
                    stack.append(nxt)
        for header in seen:
            trans_in[header] += 1

    return len(tus), dict(direct_in), dict(trans_in)


def build_baseline(src_dir: Path, tracked: tuple[str, ...] = DEFAULT_TRACKED) -> dict:
    total_tus, direct_in, trans_in = compute_fanout(src_dir)
    headers = {}
    for h in tracked:
        headers[h] = {
            "direct_tus": direct_in.get(h, 0),
            "transitive_tus": trans_in.get(h, 0),
        }
    return {
        "version": 1,
        "policy": "ratchet-only: tracked header transitive_tus must not exceed baseline",
        "total_src_tus": total_tus,
        "headers": headers,
    }


def check_against_baseline(src_dir: Path, baseline: dict) -> list[str]:
    _, direct_in, trans_in = compute_fanout(src_dir)
    violations: list[str] = []
    for h, limits in sorted(baseline.get("headers", {}).items()):
        max_trans = int(limits["transitive_tus"])
        cur_trans = trans_in.get(h, 0)
        if cur_trans > max_trans:
            violations.append(
                f"{h}: transitive_tus={cur_trans} exceeds baseline={max_trans} "
                f"(direct_tus={direct_in.get(h, 0)})"
            )
    return violations


def selftest() -> int:
    with tempfile.TemporaryDirectory() as td:
        s = Path(td)
        (s / "a.h").write_text("#pragma once\n", encoding="utf-8")
        (s / "b.h").write_text('#pragma once\n#include "a.h"\n', encoding="utf-8")
        (s / "u1.cpp").write_text('#include "b.h"\n', encoding="utf-8")
        (s / "u2.cpp").write_text('#include "a.h"\n', encoding="utf-8")
        total, d_in, t_in = compute_fanout(s)
        assert total == 2, f"expected 2 TUs, got {total}"
        assert d_in.get("a.h") == 1 and t_in.get("a.h") == 2
        assert d_in.get("b.h") == 1 and t_in.get("b.h") == 1
        base = build_baseline(s, ("a.h", "b.h"))
        assert check_against_baseline(s, base) == []
        (s / "u3.cpp").write_text('#include "b.h"\n', encoding="utf-8")
        v = check_against_baseline(s, base)
        assert len(v) == 2, f"expected 2 ratchet violations, got {v}"
    print("header-fanout selftest: PASS")
    return 0


def main(argv: list[str]) -> int:
    parser = argparse.ArgumentParser(description="Check src/ header transitive TU fan-out ratchet.")
    parser.add_argument("--strict", action="store_true", help="Strict CI mode (default behavior).")
    parser.add_argument("--update", action="store_true", help="Write current counts to baseline JSON.")
    parser.add_argument("--selftest", action="store_true", help="Run internal self-tests.")
    parser.add_argument("--baseline", type=Path, default=BASELINE_PATH)
    args = parser.parse_args(argv)

    if args.selftest:
        return selftest()

    src_dir = ROOT / "src"
    if args.update:
        data = build_baseline(src_dir)
        args.baseline.write_text(json.dumps(data, indent=2, sort_keys=False) + "\n", encoding="utf-8")
        print(f"Updated {args.baseline} ({data['total_src_tus']} src TUs)")
        return 0

    if not args.baseline.exists():
        print(f"FAIL missing baseline: {args.baseline}", file=sys.stderr)
        return 1

    baseline = json.loads(args.baseline.read_text(encoding="utf-8"))
    total_tus, direct_in, trans_in = compute_fanout(src_dir)
    violations = check_against_baseline(src_dir, baseline)
    if violations:
        print(f"FAIL header-fanout ratchet ({len(violations)} regression(s), {total_tus} src TUs):")
        for item in violations:
            print("  -", item)
        return 1

    print(f"header-fanout: PASS ({len(baseline.get('headers', {}))} tracked headers within ratchet, {total_tus} src TUs)")
    for h, limits in baseline.get("headers", {}).items():
        cur_t = trans_in.get(h, 0)
        cur_d = direct_in.get(h, 0)
        print(f"  {h}: direct={cur_d}, transitive={cur_t} (baseline<={limits['transitive_tus']})")
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv[1:]))
