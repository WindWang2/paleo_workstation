#!/usr/bin/env python3
# 层：测试壳
"""Generate frozen numeric goldens from the independent stratigraphy Web project."""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import sys
import tempfile

import numpy as np
import scipy
from scipy.interpolate import PchipInterpolator
from scipy.signal import find_peaks

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent
SCHEMA = "paleo.stratigraphy-web.numeric-golden.v1"


def sha256(path: Path) -> str:
    return hashlib.sha256(path.read_bytes()).hexdigest()


def clean(value):
    if isinstance(value, np.ndarray):
        return clean(value.tolist())
    if isinstance(value, (np.bool_, bool)):
        return bool(value)
    if isinstance(value, (np.floating, float)):
        number = float(value)
        return number if math.isfinite(number) else None
    if isinstance(value, (np.integer, int)):
        return int(value)
    if isinstance(value, dict):
        return {str(key): clean(item) for key, item in value.items()}
    if isinstance(value, (list, tuple)):
        return [clean(item) for item in value]
    return value


def verify_sources(reference: Path, manifest: dict) -> list[dict]:
    rows = []
    for relative, expected in manifest["sources"].items():
        path = reference / relative
        if not path.is_file():
            raise FileNotFoundError(path)
        actual = sha256(path)
        if actual != expected:
            raise ValueError(f"SHA mismatch for {relative}: {actual} != {expected}")
        rows.append({"path": relative, "sha256": actual})
    return rows


def load_modules(reference: Path):
    sys.path.insert(0, str(reference))
    import algorithms
    import interpretation_workspace.internal_events as events
    import interpretation_workspace.partition as partition
    import blind_correlation.formation_locator as locator
    import blind_correlation.pace_direction as pace_direction
    import blind_correlation.workflow.crosswell as crosswell
    import blind_correlation.workflow.features as features
    import validation.dev0accuracy_wavelet_core as wavelet_core
    from blind_correlation.contracts import (
        BlindTargetWell, ConstrainedCorrelationInput, CurveSeries,
        FormationBoundaryConstraint, ManualCycleTemplate, ReferenceWellTemplate,
    )
    from blind_correlation.internal_sequence import InternalSequenceConfig, InternalSequenceCorrelator
    return algorithms, events, partition, locator, pace_direction, crosswell, features, wavelet_core


def build_cases(reference: Path) -> list[dict]:
    algorithms, events, partition, locator, pace_direction, crosswell, features, wavelet_core = load_modules(reference)
    from blind_correlation.contracts import (
        BlindTargetWell, ConstrainedCorrelationInput, CurveSeries,
        FormationBoundaryConstraint, ManualCycleTemplate, ReferenceWellTemplate,
    )
    from blind_correlation.internal_sequence import InternalSequenceConfig, InternalSequenceCorrelator
    cases: list[dict] = []

    def add(name: str, kind: str, inputs: dict, expected: dict, tolerance: float = 1e-9):
        cases.append({"name": name, "kind": kind, "inputs": clean(inputs),
                      "expected": clean(expected), "tolerance": tolerance})

    depth = np.array([0., 1., 2., 3., 10., 11., 12., 13.])
    values = np.array([0., 1., 2., 3., 10., 11., 12., 13.])
    grid = np.array([0., 1., 2., 3., 4., 10., 11., 12., 13.])
    add("resample_gap", "array", {"depth": depth, "values": values, "grid": grid, "maxGap": 2.0},
        {"values": events.sample(depth, values, grid)})

    segmented = np.array([0., 1., 2., np.nan, np.nan, 10., 11., 12.])
    add("gaussian_segmented", "array", {"values": segmented, "sigma": 1.0},
        {"values": events.smooth(segmented, 1.0)})

    signal = np.array([0., 1., 0., 2., 0., 1., 0., 3., 0.])
    peaks, properties = find_peaks(signal, distance=2, prominence=.5)
    add("find_peaks", "indices", {"values": signal, "distance": 2, "prominence": .5},
        {"indices": peaks, "prominences": properties["prominences"]}, 0.0)

    x = np.array([0., 1., 2., 3.])
    y = np.array([0., 1., 4., 2.])
    query = np.array([0., .5, 1.5, 2.5, 3.])
    add("pchip", "array", {"x": x, "y": y, "query": query},
        {"values": PchipInterpolator(x, y)(query)})

    left = np.array([0., 1., 2., 3., 2., 1., 0.])
    right = np.array([0., 1., 2., 3., 4., 3., 2., 1., 0.])
    add("dtw_similarity", "scalar", {"left": left, "right": right, "bandFraction": .18},
        {"value": locator._dtw_similarity(left, right, .18)})

    pace_input = 50. + 10. * np.sin(np.arange(40) / 3.) + 2. * np.cos(np.arange(40) / 1.7)
    add("burg_pace_reverse", "array", {"values": pace_input, "order": 5, "direction": "reverse"},
        {"values": algorithms.InpefaCalculator.calculate_global_inpefa(
            pace_input, ar_order=5, direction="reverse")})

    direction_depth = np.arange(100, dtype=float)
    direction_values = 50. + .08 * direction_depth + 3. * np.sin(direction_depth / 7.)
    add("pace_interval_direction", "object",
        {"depth": direction_depth, "values": direction_values, "top": 20., "bottom": 80.},
        pace_direction.pace_interval_direction(direction_depth, direction_values, 20., 80.))

    add("robust_zscore", "array", {"values": np.array([1., 2., 3., 4., 100.])},
        {"values": features.zscore(np.array([1., 2., 3., 4., 100.]))})

    class Bank:
        def interval(self, top, bottom):
            start = int(top)
            stop = int(bottom)
            return np.sin(np.arange(start, stop) / 2.)

    bank = Bank()
    left_intervals = [{"topMd": 0., "bottomMd": 10.}, {"topMd": 10., "bottomMd": 20.}]
    right_intervals = [{"topMd": 0., "bottomMd": 10.}, {"topMd": 10., "bottomMd": 20.},
                       {"topMd": 20., "bottomMd": 30.}]
    matches, skipped_left, skipped_right = crosswell.ordered_interval_matches(
        left_intervals, right_intervals, bank, bank)
    add("needleman_wunsch", "object", {"left": left_intervals, "right": right_intervals},
        {"matches": matches, "skippedLeft": skipped_left, "skippedRight": skipped_right}, 0.0)

    manual_left = {"sequence": [
        {"relative_thickness": .4, "thickness_m": 40., "sign": 1, "top_rel": 0.},
        {"relative_thickness": .6, "thickness_m": 60., "sign": -1, "top_rel": .4}],
        "formation_thickness_m": 100.}
    manual_right = {"sequence": [
        {"relative_thickness": .5, "thickness_m": 50., "sign": 1, "top_rel": 0.},
        {"relative_thickness": .5, "thickness_m": 50., "sign": -1, "top_rel": .5}],
        "formation_thickness_m": 100.}
    add("manual_distance", "scalar", {"left": manual_left, "right": manual_right},
        {"value": partition.manual_distance(manual_left, manual_right)})

    matrix = np.full((6, 6), 2.)
    matrix[:3, :3] = 0.
    matrix[3:, 3:] = 0.
    add("cluster_average", "labels", {"matrix": matrix, "count": 0, "sensitivity": 55},
        {"labels": partition.cluster(matrix, 0, 55)}, 0.0)
    add("cluster_count", "labels", {"matrix": matrix, "count": 3, "sensitivity": 55},
        {"labels": partition.cluster(matrix, 3, 55)}, 0.0)

    def reference_signal(depth: float) -> float:
        base = 50. + 10. * math.sin(depth / 27.) + 5. * math.sin(depth / 8.)
        if depth >= 320.:
            base += 16.
        if depth >= 470.:
            base -= 24.
        if depth >= 620.:
            base += 20.
        return base

    reference_depth = tuple(float(value) for value in range(0, 1001, 2))
    target_depth = tuple(float(value) for value in range(0, 1101, 2))
    reference_curve = CurveSeries(reference_depth, {"GR": tuple(reference_signal(value) for value in reference_depth)})
    target_curve = CurveSeries(target_depth, {"GR": tuple(1.6 * reference_signal((value - 50.) / 1.1) + 7. for value in target_depth)})
    cycles = (
        ManualCycleTemplate("sq4", 200., 320., "正旋回", 1),
        ManualCycleTemplate("sq3", 320., 470., "反旋回", -1),
        ManualCycleTemplate("sq2", 470., 620., "正旋回", 1),
        ManualCycleTemplate("sq1", 620., 800., "反旋回", -1),
    )
    reference = ReferenceWellTemplate(
        well_id="REF-1", curve=reference_curve, source_log="ref.csv", source_sha256="ref",
        formation_top=200., formation_bottom=800., manual_cycles=cycles, x=0., y=0.)
    target = BlindTargetWell(
        well_id="TARGET-1", curve=target_curve, source_log="target.csv", source_sha256="target",
        x=100., y=0.)
    algorithm_input = ConstrainedCorrelationInput(
        target=target, references=(reference,),
        boundary_constraint=FormationBoundaryConstraint(
            mode="hard", top_md=270., bottom_md=930., source="manual_review"))
    prediction = InternalSequenceCorrelator(
        InternalSequenceConfig(allow_partial_sequence=True, use_lithology_score=False)
    ).predict(algorithm_input)
    hypotheses = [
        {"depthsMd": [float(depth) for depth in row["depthsMd"]],
         "finalScore": float(row["finalScore"])}
        for row in prediction.diagnostics.get("pathHypotheses", [])
    ]
    add("internal_sequence_default", "object",
        {"referenceDepth": reference_depth, "targetDepth": target_depth,
         "referenceValues": reference_curve.channels["GR"], "targetValues": target_curve.channels["GR"],
         "cycles": [cycle.to_dict() for cycle in cycles], "top": 270., "bottom": 930.},
        {"boundaries": [boundary.depth_md for boundary in prediction.boundaries],
         "sequenceIds": [sequence.sequence_id for sequence in prediction.sequences],
         "sequenceTops": [sequence.top_md for sequence in prediction.sequences],
         "sequenceBottoms": [sequence.bottom_md for sequence in prediction.sequences],
         "confidence": prediction.confidence, "method": prediction.method,
         "censoringActive": bool(prediction.diagnostics.get("censoringActive")),
         "pathHypotheses": hypotheses}, 1e-6)

    from blind_correlation.workflow.regional import refine_internal_path, PredictionConfig
    refined, selector = refine_internal_path(prediction, target, PredictionConfig())
    add("internal_sequence_refine", "object",
        {"targetDepth": target_depth, "targetValues": target_curve.channels["GR"],
         "baseline": [boundary.depth_md for boundary in prediction.boundaries],
         "censoringActive": bool(prediction.diagnostics.get("censoringActive")),
         "pathHypotheses": hypotheses, "waveletWeight": 0.25},
        {"depths": [float(value) for value in refined],
         "changed": bool(selector.get("changed")),
         "selected": selector.get("selected"),
         "pathCount": int(selector.get("pathCount", 0))}, 1e-6)

    # anchored segmentation: replicate adapters.internal_cycles orchestration —
    # hard-constrained per-segment predict + refine, concatenated paths.
    from dataclasses import replace as dc_replace
    anchor_positions = [0, 2, len(cycles)]
    anchor_depths = {0: 270.0, 2: 500.0, len(cycles): 930.0}
    merged_path = []
    merged_signs = []
    segment_rows = []
    sorted_templates = sorted(cycles, key=lambda c: c.top)
    for left, right in zip(anchor_positions, anchor_positions[1:]):
        subset = sorted_templates[left:right]
        rtop = reference.formation_top if left == 0 else subset[0].top
        rbottom = reference.formation_bottom if right == len(cycles) else subset[-1].bottom
        subref = dc_replace(reference, formation_top=rtop, formation_bottom=rbottom,
                            manual_cycles=tuple(subset))
        constraint = FormationBoundaryConstraint(
            "hard", anchor_depths[left], anchor_depths[right],
            source="workspace_manual_framework", confirmed=False,
            bottom_is_observed_limit=False)
        seg_pred = InternalSequenceCorrelator(
            InternalSequenceConfig(allow_partial_sequence=True, use_lithology_score=False)
        ).predict(ConstrainedCorrelationInput(target, (subref,), constraint))
        seg_selected, seg_selector = refine_internal_path(seg_pred, target, PredictionConfig())
        merged_path.extend(seg_selected if not merged_path else seg_selected[1:])
        merged_signs.extend(c.sign for c in subset[:len(seg_selected) - 1])
        segment_rows.append({"top": anchor_depths[left], "bottom": anchor_depths[right],
                             "depths": [float(v) for v in seg_selected],
                             "referenceCycles": len(subset)})
    add("internal_sequence_anchored", "object",
        {"referenceDepth": reference_depth, "targetDepth": target_depth,
         "referenceValues": reference_curve.channels["GR"], "targetValues": target_curve.channels["GR"],
         "cycles": [cycle.to_dict() for cycle in cycles],
         "formationTop": reference.formation_top, "formationBottom": reference.formation_bottom,
         "anchors": [{"templateIndex": pos, "depth": anchor_depths[pos]} for pos in anchor_positions],
         "bottomIsObservedLimit": False, "waveletWeight": 0.25},
        {"depths": [float(v) for v in merged_path], "signs": [int(v) for v in merged_signs],
         "segments": segment_rows}, 1e-6)

    wavelet_depth = np.arange(200.0, 300.5, 0.5)
    wavelet_gr = 50.0 + 12.0 * np.sin(wavelet_depth / 9.0) + 5.0 * np.cos(wavelet_depth / 2.7)
    gap = int(np.searchsorted(wavelet_depth, 245.0))
    wavelet_depth = np.concatenate([wavelet_depth[:gap], wavelet_depth[gap:] + 4.0])
    evidence = wavelet_core.multiscale(wavelet_depth, wavelet_gr, 210.0, 290.0)
    # input normalization: data.py row semantics on a shuffled GR series with
    # sentinels, non-finite values, duplicates and reversed order.
    rng = np.random.default_rng(7)
    base_depth = np.arange(100.0, 220.0, 0.5)
    base_gr = 60.0 + 10.0 * np.sin(base_depth / 8.0)
    rows = list(zip(base_depth.tolist(), base_gr.tolist()))
    rows.append((150.0, -999.25))      # sentinel value row, dropped
    rows.append((-999.0, 80.0))        # sentinel depth row, dropped
    rows.append((160.0, float("nan"))) # non-finite value row, dropped
    rows.append((170.0, 600.0))        # outside GR range, dropped
    rows.append((180.0, 65.0))         # duplicate of 180.0 replaced by later row
    rows.append((180.0, 66.5))
    rows.append((-5.0, 70.0))          # negative depth, dropped
    rng.shuffle(rows)
    samples = sorted(
        (d, v) for d, v in rows
        if np.isfinite(d) and np.isfinite(v) and d >= 0.0
        and not any(abs(d - s_) < 1e-6 for s_ in (-999.0, -999.25, -9999.0, -99999.0))
        and not any(abs(v - s_) < 1e-6 for s_ in (-999.0, -999.25, -9999.0, -99999.0))
        and -20.0 < v <= 500.0
    )
    deduped = []
    for sample in samples:
        if deduped and abs(sample[0] - deduped[-1][0]) < 1e-8:
            deduped[-1] = sample
        else:
            deduped.append(sample)
    def encode(value):
        if isinstance(value, float) and not np.isfinite(value):
            return "nan" if np.isnan(value) else ("inf" if value > 0 else "-inf")
        return value

    add("normalize_gr_curve", "object",
        {"depth": [encode(row[0]) for row in rows], "values": [encode(row[1]) for row in rows],
         "validLower": -20.0, "validUpper": 500.0, "maxPoints": 8000},
        {"depth": [row[0] for row in deduped], "values": [row[1] for row in deduped],
         "originalSampleCount": len(deduped)}, 1e-9)

    # decimation above 8000 points uses round-half-even uniform indices.
    big_depth = (100.0 + np.arange(12000) * 0.125).tolist()
    big_gr = (70.0 + 5.0 * np.sin(np.arange(12000) / 40.0)).tolist()
    count = len(big_depth)
    step = (count - 1) / (8000 - 1)
    selected = sorted({round(index * step) for index in range(8000)})
    add("normalize_decimate", "object",
        {"depth": big_depth, "gr": big_gr, "validLower": -20.0, "validUpper": 500.0,
         "maxPoints": 8000},
        {"depth": [big_depth[i] for i in selected], "values": [big_gr[i] for i in selected],
         "originalSampleCount": count}, 1e-9)

    add("wavelet_multiscale", "object",
        {"depth": wavelet_depth, "gr": wavelet_gr, "top": 210.0, "bottom": 290.0},
        {"depth": evidence["depth"], "feature": evidence["feature"],
         "validScaleCount": evidence["validScaleCount"].astype(int),
         "qc": evidence["qc"]}, 1e-9)
    return cases


def generate(reference: Path, manifest_path: Path) -> tuple[dict, dict]:
    manifest = json.loads(manifest_path.read_text(encoding="utf-8"))
    sources = verify_sources(reference, manifest)
    cases = build_cases(reference)
    payload = {
        "schema": SCHEMA,
        "reference": manifest["reference"],
        "sources": sources,
        "packages": {"python": platform.python_version(), "numpy": np.__version__,
                     "scipy": scipy.__version__},
        "cases": cases,
    }
    provenance = {
        "schema": "paleo.stratigraphy-web.reference-run.v1",
        "reference": manifest["reference"],
        "packages": payload["packages"],
        "sources": sources,
    }
    return payload, provenance


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--out", required=True, type=Path)
    parser.add_argument("--manifest", type=Path, default=HERE / "reference_manifest.json")
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    payload, provenance = generate(args.reference.resolve(), args.manifest)
    encoded = (json.dumps(payload, ensure_ascii=False, indent=2, sort_keys=True,
                          allow_nan=False) + "\n").encode("utf-8")
    if args.check:
        if not args.out.is_file():
            print(f"FAIL missing {args.out}")
            return 1
        if args.out.read_bytes() != encoded:
            print(f"FAIL golden differs: {args.out}")
            return 1
        print(f"PASS {len(payload['cases'])} cases match byte-for-byte")
        return 0
    args.out.parent.mkdir(parents=True, exist_ok=True)
    args.out.write_bytes(encoded)
    provenance["golden"] = str(args.out)
    provenance["goldenSha256"] = hashlib.sha256(encoded).hexdigest()
    (HERE / "last_run.json").write_text(
        json.dumps(provenance, ensure_ascii=False, indent=2, sort_keys=True) + "\n",
        encoding="utf-8")
    print(f"WROTE {args.out} ({len(payload['cases'])} cases)")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
