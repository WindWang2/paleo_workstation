#!/usr/bin/env python3
# 层：测试壳
"""Generate the external 28-well acceptance packet and Web golden.

The packet uses the Web workspace's frozen real-well curve snapshot from
``web_prototype/data/well_correlation_input.json``. Raw CSV files remain outside
the repository; their paths and SHA-256 values are recorded for provenance.
"""
from __future__ import annotations

import argparse
import hashlib
import json
import math
import os
from pathlib import Path
import platform
import sys
import time

import numpy as np
import scipy

ROOT = Path(__file__).resolve().parents[3]
HERE = Path(__file__).resolve().parent


def sha256(path: Path) -> str:
    digest = hashlib.sha256()
    with path.open("rb") as handle:
        for block in iter(lambda: handle.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def clean(value):
    if isinstance(value, np.ndarray):
        return clean(value.tolist())
    if isinstance(value, (np.floating, float)):
        number = float(value)
        return number if math.isfinite(number) else None
    if isinstance(value, (bool, np.bool_)):
        return bool(value)
    if isinstance(value, (np.integer, int)):
        return int(value)
    if isinstance(value, dict):
        return {str(key): clean(item) for key, item in value.items()}
    if isinstance(value, (list, tuple)):
        return [clean(item) for item in value]
    return value


def load_modules(reference: Path):
    sys.path.insert(0, str(reference))
    import interpretation_workspace.partition as partition
    from blind_correlation.contracts import (
        BlindTargetWell, ConstrainedCorrelationInput, CurveSeries,
        FormationBoundaryConstraint, ManualCycleTemplate, ReferenceWellTemplate,
    )
    from blind_correlation.internal_sequence import InternalSequenceConfig, InternalSequenceCorrelator
    from blind_correlation.pace_direction import gap_safe_pace_fischer
    from blind_correlation.workflow.crosswell import ordered_interval_matches
    from blind_correlation.workflow.features import FeatureBank
    from interpretation_workspace.correlation_routing import crossing
    return partition, BlindTargetWell, ConstrainedCorrelationInput, CurveSeries, FormationBoundaryConstraint, ManualCycleTemplate, ReferenceWellTemplate, InternalSequenceConfig, InternalSequenceCorrelator, gap_safe_pace_fischer, ordered_interval_matches, FeatureBank, crossing


def pace_profiles(depth, gr, top, bottom, gap_safe_pace_fischer, partition):
    depth = np.asarray(depth, float)
    gr = np.asarray(gr, float)
    good = np.isfinite(depth) & np.isfinite(gr)
    depth, gr = depth[good], gr[good]
    if len(depth) < 8:
        return None, None, {}
    grid = np.arange(math.ceil(top - 120.0), math.floor(bottom + 120.0) + 0.1, 1.0)
    if grid.size < 8:
        return None, None, {}
    values = np.interp(grid, depth, gr, left=np.nan, right=np.nan)
    right = np.searchsorted(depth, grid)
    left = np.clip(right - 1, 0, len(depth) - 1)
    right = np.clip(right, 0, len(depth) - 1)
    values[depth[right] - depth[left] > 5.0] = np.nan
    derived = gap_safe_pace_fischer(grid, values, ar_orders=(24, 60, 120), maximum_gap_m=5.0)
    axis = np.asarray(derived.get("depthMd"), float)
    display = (axis >= top) & (axis <= bottom)
    profiles = {}
    for order in (24, 60, 120):
        values = derived.get("paceByOrder", {}).get(order)
        if values is None:
            continue
        values = np.asarray(values, float)
        if values.size == axis.size and display.any():
            profiles[f"PACE{order}"] = partition.profile(axis[display], values[display], top, bottom)
    return axis[display], None, profiles


def simplified_routes(matches, intervals_by_well, well_ids, crossing):
    routes = []
    for pair_index, pair_matches in enumerate(matches):
        left_id = well_ids[pair_index]
        right_id = well_ids[pair_index + 1]
        for left, right, score in pair_matches:
            identifier = f"link-{pair_index}-{left}-{right}"
            left_depth = intervals_by_well[left_id][left]["topMd"]
            right_depth = intervals_by_well[right_id][right]["topMd"]
            routes.append({
                "id": identifier, "leftTrack": pair_index, "rightTrack": pair_index + 1,
                "yLeft": left_depth, "yRight": right_depth,
                "start": [pair_index * 1000.0 + 400.0, left_depth],
                "end": [(pair_index + 1) * 1000.0 - 400.0, right_depth],
                "exit": pair_index * 1000.0 + 400.0,
                "entry": (pair_index + 1) * 1000.0 - 400.0,
                "appliedControlOffset": 0.0, "priority": 3,
            })
    accepted, conflicts = [], []
    for row in sorted(routes, key=lambda r: (r["priority"], r["leftTrack"], r["yLeft"], r["yRight"], r["id"])):
        blocked = [other for other in accepted if crossing(row, other)]
        if blocked:
            conflicts.append({"id": row["id"], "conflictsWith": [other["id"] for other in blocked],
                              "reason": "endpoint_order_conflict"})
        else:
            accepted.append(row)
    return accepted, conflicts


def generate(reference: Path) -> tuple[dict, dict, dict]:
    (partition, BlindTargetWell, ConstrainedCorrelationInput, CurveSeries,
     FormationBoundaryConstraint, ManualCycleTemplate, ReferenceWellTemplate,
     InternalSequenceConfig, InternalSequenceCorrelator, gap_safe_pace_fischer,
     ordered_interval_matches, FeatureBank, crossing) = load_modules(reference)
    registry_path = reference / "web_prototype/data/well_correlation_input.json"
    registry = json.loads(registry_path.read_text(encoding="utf-8"))
    registry_sha = sha256(registry_path)
    from blind_correlation.data import index_log_files, load_whole_log_curve
    from blind_correlation.workflow.regional import PredictionConfig, refine_internal_path
    from well_ids import normalize_well_id
    log_index = index_log_files(reference / "CSV_Output")
    rows = sorted(registry["wells"], key=lambda row: row["id"])
    if len(rows) != 28:
        raise ValueError(f"expected 28 wells, found {len(rows)}")

    input_wells = []
    evidence = []
    curves = {}
    banks = {}
    intervals = {}
    sources = {str(registry_path): registry_sha}
    for row in rows:
        key = normalize_well_id(row["id"])
        log_path = log_index.get(key)
        if log_path is None:
            raise ValueError(f"missing raw log for {row['id']}")
        raw_curve = load_whole_log_curve(log_path, max_points=8000)
        depth = [float(value) for value in raw_curve.depth_md]
        gr = [float(value) for value in raw_curve.channels["GR"]]
        top, bottom = float(row["top"]), float(row["bottom"])
        observed_bottom = max(depth) if depth else bottom
        open_bottom = bottom > observed_bottom + 1e-6
        constraint_bottom = min(bottom, observed_bottom)
        cycles = [{"id": str(cycle.get("sequenceId", f"cycle-{index}")),
                   "top": float(cycle["top"]), "bottom": float(cycle["bottom"]),
                   "sign": int(cycle.get("sign", 0))}
                  for index, cycle in enumerate(row.get("manualCycles", []))]
        pace_depth, _, pace = pace_profiles(depth, gr, top, bottom, gap_safe_pace_fischer, partition)
        input_wells.append({"id": row["id"], "top": top, "bottom": bottom,
                            "observedBottom": observed_bottom, "openBottom": open_bottom,
                            "constraintBottom": constraint_bottom,
                            "depth": depth, "gr": gr, "cycles": cycles,
                            "pace": pace})
        manual_sequence = [{"relative_thickness": (cycle["bottom"] - cycle["top"]) / (bottom - top),
                            "thickness_m": cycle["bottom"] - cycle["top"],
                            "top_rel": (cycle["top"] - top) / (bottom - top),
                            "sign": cycle["sign"]} for cycle in cycles]
        item = {"id": row["id"], "manual": {"sequence": manual_sequence,
                                            "formation_thickness_m": bottom - top},
                "GR": partition.profile(depth, gr, top, bottom)}
        item.update(pace)
        evidence.append(item)
        curve = CurveSeries(tuple(depth), {"GR": tuple(gr)})
        curves[row["id"]] = curve
        banks[row["id"]] = FeatureBank(curve)
        intervals[row["id"]] = [{"topMd": cycle["top"], "bottomMd": cycle["bottom"],
                                  "bottomIsObservedLimit": False} for cycle in cycles]
        for source in row.get("sources", {}).values():
            path = Path(source)
            if not path.is_absolute():
                path = reference / path
            if path.is_file():
                sources[str(path)] = sha256(path)
        sources[str(log_path)] = sha256(log_path)

    packet = clean({"schema": "paleo.stratigraphy-web.real-input.v1",
                    "referenceRegistrySha256": registry_sha, "wells": input_wells})
    packet_bytes = (json.dumps(packet, ensure_ascii=False, separators=(",", ":"), allow_nan=False) + "\n").encode("utf-8")

    clustering = {}
    for method in ("hybrid", "manual", "gr", "pace"):
        matrix, diagnostics = partition.pair_matrix(evidence, method)
        labels = partition.cluster(matrix, 0, 55)
        quality = partition.diagnostics(matrix, labels)
        clustering[method] = {"distanceMatrix": matrix, "labels": labels, **diagnostics, **quality}

    sequence = []
    sequence_failures = []
    correlator = InternalSequenceCorrelator(InternalSequenceConfig(
        allow_partial_sequence=True, use_lithology_score=False, export_beam_trace=True))
    for index, target_row in enumerate(rows):
        reference_row = rows[(index + 1) % len(rows)]
        target_cycles = tuple(ManualCycleTemplate(cycle["id"], cycle["top"], cycle["bottom"], "", cycle["sign"])
                              for cycle in input_wells[index]["cycles"])
        reference_cycles = tuple(ManualCycleTemplate(cycle["id"], cycle["top"], cycle["bottom"], "", cycle["sign"])
                                 for cycle in input_wells[(index + 1) % len(rows)]["cycles"])
        reference_template = ReferenceWellTemplate(
            well_id=reference_row["id"], curve=curves[reference_row["id"]],
            source_log=reference_row.get("sources", {}).get("log", ""),
            source_sha256="registry", formation_top=float(reference_row["top"]),
            formation_bottom=float(reference_row["bottom"]), manual_cycles=reference_cycles,
            x=float(reference_row.get("x", 0.0)), y=float(reference_row.get("y", 0.0)))
        target = BlindTargetWell(
            well_id=target_row["id"], curve=curves[target_row["id"]],
            source_log=target_row.get("sources", {}).get("log", ""),
            source_sha256="registry", x=float(target_row.get("x", 0.0)),
            y=float(target_row.get("y", 0.0)))
        constraint = FormationBoundaryConstraint(
            mode="hard", top_md=float(target_row["top"]),
            bottom_md=float(input_wells[index].get("constraintBottom", target_row["bottom"])),
            bottom_is_observed_limit=bool(input_wells[index].get("openBottom", False)),
            source="manual_review")
        started = time.perf_counter()
        try:
            prediction = correlator.predict(ConstrainedCorrelationInput(target, (reference_template,), constraint))
            # Workbench parity: every predicted segment goes through
            # refine_internal_path with the default PredictionConfig
            # (internal_selector="runtime_wavelet_fusion", wavelet_weight=.25).
            # With no protected anchors the orchestration degenerates to a
            # single segment, so per-segment refine on the whole prediction is
            # exactly what the Web workbench displays.
            refined, selector = refine_internal_path(prediction, target, PredictionConfig())
            sequence.append({"targetWellId": target_row["id"], "referenceWellId": reference_row["id"],
                             "refinedBoundaries": [float(depth) for depth in refined],
                             "refineChanged": bool(selector.get("changed")),
                             "refineSelector": str(selector.get("selected")),
                             "refinePathCount": int(selector.get("pathCount", 0)),
                             "boundaries": [boundary.depth_md for boundary in prediction.boundaries],
                             "boundaryConfidences": [boundary.confidence for boundary in prediction.boundaries],
                             "sequenceIds": [item.sequence_id for item in prediction.sequences],
                             "confidence": prediction.confidence, "method": prediction.method,
                             "bestPathScore": prediction.diagnostics.get("bestPathScore"),
                             "runnerUpMargin": prediction.diagnostics.get("runnerUpMargin"),
                             "beamPathCount": prediction.diagnostics.get("beamPathCount"),
                             "candidateGroupSizes": [len(row["candidates"]) for row in prediction.diagnostics.get("candidateGroups", [])],
                             "beamRetainedCounts": [row["retainedCount"] for row in prediction.diagnostics.get("beamTrace", []) if "retainedCount" in row],
                             "advancedEvidenceAvailable": bool(prediction.diagnostics.get("advancedCandidateFeatures")),
                             "globalWarpAccepted": bool(prediction.diagnostics.get("globalWarpAccepted")),
                             "conservativePositionMode": bool(prediction.diagnostics.get("conservativePositionMode")),
                             "globalWarpDepths": prediction.diagnostics.get("globalWarpBoundaryDepths"),
                             "transitionDiagnostics": [{
                                 "top": row["topDepthMd"], "bottom": row["bottomDepthMd"],
                                 "segmentScore": row["rawScores"]["segment"],
                                 "dtwScore": row["rawScores"]["dtw"],
                                 "polarityScore": row["rawScores"]["polarity"],
                                 "durationScore": row["rawScores"]["duration"],
                                 "boundaryScore": row["rawScores"]["boundary"],
                                 "stretchRatio": row["stretchRatio"],
                                 "total": row["transitionTotal"],
                                 "smoothPenalty": row["smoothPenalty"],
                             } for row in prediction.diagnostics.get("selectedPathTransitionDiagnostics", [])],
                             "runtimeSeconds": time.perf_counter() - started})
        except Exception as error:
            sequence_failures.append({"targetWellId": target_row["id"], "reason": str(error)})

    crosswell_matches = []
    for index in range(len(rows) - 1):
        left_id, right_id = rows[index]["id"], rows[index + 1]["id"]
        matches, skipped_left, skipped_right = ordered_interval_matches(
            intervals[left_id], intervals[right_id], banks[left_id], banks[right_id])
        crosswell_matches.append({"leftWellId": left_id, "rightWellId": right_id,
                                  "matches": [{"left": left, "right": right, "score": score}
                                              for left, right, score in matches],
                                  "skippedLeft": skipped_left, "skippedRight": skipped_right})
    accepted, conflicts = simplified_routes(
        [[(match["left"], match["right"], match["score"]) for match in pair["matches"]]
         for pair in crosswell_matches], intervals, [row["id"] for row in rows], crossing)

    golden = clean({"schema": "paleo.stratigraphy-web.real-golden.v1",
                    "inputSha256": hashlib.sha256(packet_bytes).hexdigest(),
                    "registrySha256": registry_sha,
                    "packages": {"python": platform.python_version(), "numpy": np.__version__, "scipy": scipy.__version__},
                    "clustering": clustering, "sequence": sequence,
                    "sequenceFailures": sequence_failures, "crosswell": crosswell_matches,
                    "routing": {"acceptedRouteCount": len(accepted),
                                "acceptedIds": [row["id"] for row in accepted], "conflicts": conflicts}})
    provenance = {"schema": "paleo.stratigraphy-web.real-run.v1", "reference": str(reference),
                  "registrySha256": registry_sha, "inputSha256": golden["inputSha256"],
                  "packages": golden["packages"], "sources": sources,
                  "sequenceRuntimeSeconds": sum(item["runtimeSeconds"] for item in sequence)}
    return packet, golden, provenance


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--reference", required=True, type=Path)
    parser.add_argument("--input-out", required=True, type=Path)
    parser.add_argument("--golden-out", required=True, type=Path)
    parser.add_argument("--provenance-out", type=Path)
    args = parser.parse_args()
    packet, golden, provenance = generate(args.reference.resolve())
    args.input_out.parent.mkdir(parents=True, exist_ok=True)
    args.golden_out.parent.mkdir(parents=True, exist_ok=True)
    args.input_out.write_bytes((json.dumps(packet, ensure_ascii=False, separators=(",", ":"), allow_nan=False) + "\n").encode("utf-8"))
    args.golden_out.write_bytes((json.dumps(golden, ensure_ascii=False, indent=2, sort_keys=True, allow_nan=False) + "\n").encode("utf-8"))
    target = args.provenance_out or HERE / "real_last_run.json"
    target.write_text(json.dumps(provenance, ensure_ascii=False, indent=2, sort_keys=True) + "\n", encoding="utf-8")
    print(json.dumps({"wells": len(packet["wells"]), "sequenceCases": len(golden["sequence"]),
                      "sequenceFailures": len(golden["sequenceFailures"]),
                      "crosswellPairs": len(golden["crosswell"]),
                      "acceptedRoutes": golden["routing"]["acceptedRouteCount"],
                      "conflicts": len(golden["routing"]["conflicts"])}, ensure_ascii=False))
    if golden["sequenceFailures"]:
        print(f"FAIL: {len(golden['sequenceFailures'])} well(s) failed sequence generation; "
              "golden is incomplete (see sequenceFailures)", file=sys.stderr)
        return 1
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
