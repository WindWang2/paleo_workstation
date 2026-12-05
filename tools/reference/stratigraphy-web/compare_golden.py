#!/usr/bin/env python3
# 层：测试壳
"""Compare a candidate JSON document against a frozen stratigraphy Web golden."""
from __future__ import annotations

import argparse
import json
import math
from pathlib import Path
import sys


def compare_values(expected, actual, path: str, tolerance: float, failures: list[str]) -> None:
    if expected is None or actual is None:
        if expected is not actual:
            failures.append(f"{path}: null mismatch expected={expected!r} actual={actual!r}")
        return
    if isinstance(expected, bool):
        if actual is not expected:
            failures.append(f"{path}: bool mismatch expected={expected!r} actual={actual!r}")
        return
    if isinstance(expected, (int, float)) and isinstance(actual, (int, float)):
        if not math.isfinite(float(actual)):
            failures.append(f"{path}: non-finite actual {actual!r}")
            return
        if abs(float(expected) - float(actual)) > tolerance:
            failures.append(f"{path}: expected={expected!r} actual={actual!r} tol={tolerance}")
        return
    if isinstance(expected, list):
        if not isinstance(actual, list) or len(expected) != len(actual):
            failures.append(f"{path}: list length mismatch expected={len(expected)} actual={len(actual) if isinstance(actual, list) else type(actual).__name__}")
            return
        for index, (left, right) in enumerate(zip(expected, actual)):
            compare_values(left, right, f"{path}[{index}]", tolerance, failures)
        return
    if isinstance(expected, dict):
        if not isinstance(actual, dict):
            failures.append(f"{path}: expected object actual={type(actual).__name__}")
            return
        if set(expected) != set(actual):
            failures.append(f"{path}: keys mismatch expected={sorted(expected)} actual={sorted(actual)}")
            return
        for key in expected:
            compare_values(expected[key], actual[key], f"{path}.{key}", tolerance, failures)
        return
    if expected != actual:
        failures.append(f"{path}: expected={expected!r} actual={actual!r}")


def compare(golden: dict, candidate: dict) -> list[str]:
    failures: list[str] = []
    if golden.get("schema") != candidate.get("schema"):
        failures.append(f"schema mismatch expected={golden.get('schema')!r} actual={candidate.get('schema')!r}")
    expected_cases = {case["name"]: case for case in golden.get("cases", [])}
    actual_cases = {case["name"]: case for case in candidate.get("cases", [])}
    if set(expected_cases) != set(actual_cases):
        failures.append(f"case set mismatch missing={sorted(set(expected_cases)-set(actual_cases))} extra={sorted(set(actual_cases)-set(expected_cases))}")
    for name, expected in expected_cases.items():
        actual = actual_cases.get(name)
        if actual is None:
            continue
        tolerance = float(expected.get("tolerance", 1e-9))
        compare_values(expected.get("expected"), actual.get("expected"), f"{name}.expected", tolerance, failures)
    return failures


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("golden", type=Path)
    parser.add_argument("candidate", type=Path)
    args = parser.parse_args()
    golden = json.loads(args.golden.read_text(encoding="utf-8"))
    candidate = json.loads(args.candidate.read_text(encoding="utf-8"))
    failures = compare(golden, candidate)
    if failures:
        print("FAIL")
        for line in failures[:100]:
            print(line)
        if len(failures) > 100:
            print(f"... {len(failures)-100} more failures")
        return 1
    print(f"PASS {len(golden.get('cases', []))} cases")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
