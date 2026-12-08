#!/usr/bin/env python3

import csv
import gzip
import re
import statistics
from collections import defaultdict
from pathlib import Path


ROOT = Path(__file__).resolve().parent
RESULTS = ROOT / "results" / "wsr-native-comparison"
CODES = ["BCH511-392-t13", "BCH511-264-t29"]
METHODS = [
    "wsr-native-corrected-masked-table",
    "wsr-masked-table",
    "table-free-core",
    "table-free-complete",
]
CASES = ["clean", "one-error"]


def read_rows():
    with (RESULTS / "summary.csv").open(newline="") as handle:
        return list(csv.DictReader(handle))


def verify_raw(rows):
    expected = {
        (int(row["repetition"]), row["code"], row["implementation"], row["case"]):
        float(row["mean_ns"])
        for row in rows
    }
    checks = []
    for path in sorted((RESULTS / "raw").glob("*.csv.gz")):
        match = re.search(r"-r([123])\.csv\.gz$", path.name)
        if match is None:
            raise ValueError(f"cannot parse repetition from {path.name}")
        repetition = int(match.group(1))
        totals = defaultdict(lambda: [0, 0])
        with gzip.open(path, "rt", newline="") as handle:
            for row in csv.DictReader(handle):
                key = (row["code"], row["implementation"], row["case"])
                totals[key][0] += int(row["elapsed_ns"])
                totals[key][1] += 1
        for (code, implementation, case), (total, count) in totals.items():
            observed = total / count
            recorded = expected[(repetition, code, implementation, case)]
            if abs(observed - recorded) > 0.000001:
                raise ValueError(
                    f"raw mean mismatch for {path.name} {case}: "
                    f"{observed} != {recorded}"
                )
            checks.append({
                "file": path.name,
                "repetition": repetition,
                "code": code,
                "implementation": implementation,
                "case": case,
                "samples": count,
                "recomputed_mean_ns": f"{observed:.6f}",
                "recorded_mean_ns": f"{recorded:.6f}",
            })
    with (RESULTS / "raw-recheck.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(checks[0]))
        writer.writeheader()
        writer.writerows(checks)


def summarize(rows):
    groups = defaultdict(list)
    radii = {}
    for row in rows:
        groups[(row["code"], row["implementation"], row["case"])].append(
            float(row["mean_ns"])
        )
        radii[row["code"]] = int(row["radius"])

    summary = []
    medians = {}
    for code in CODES:
        for implementation in METHODS:
            for case in CASES:
                key = (code, implementation, case)
                values = groups[key]
                if len(values) != 3:
                    raise ValueError(f"expected three runs for {key}")
                median = statistics.median(values)
                medians[key] = median
                summary.append({
                    "code": code,
                    "radius": radii[code],
                    "implementation": implementation,
                    "case": case,
                    "median_run_mean_ns": f"{median:.6f}",
                    "minimum_run_mean_ns": f"{min(values):.6f}",
                    "maximum_run_mean_ns": f"{max(values):.6f}",
                    "range_percent": f"{100.0 * (max(values) - min(values)) / median:.6f}",
                })
    with (RESULTS / "median.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(summary[0]))
        writer.writeheader()
        writer.writerows(summary)

    ratios = []
    for code in CODES:
        for case in CASES:
            native = medians[(code, METHODS[0], case)]
            enhanced = medians[(code, METHODS[1], case)]
            core = medians[(code, METHODS[2], case)]
            complete = medians[(code, METHODS[3], case)]
            ratios.append({
                "code": code,
                "case": case,
                "enhanced_over_native": f"{enhanced / native:.6f}",
                "enhanced_over_native_percent": f"{100.0 * (enhanced / native - 1.0):.6f}",
                "native_over_core": f"{native / core:.6f}",
                "native_over_complete": f"{native / complete:.6f}",
                "enhanced_over_core": f"{enhanced / core:.6f}",
                "enhanced_over_complete": f"{enhanced / complete:.6f}",
                "complete_over_core_percent": f"{100.0 * (complete / core - 1.0):.6f}",
            })
    with (RESULTS / "ratios.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(ratios[0]))
        writer.writeheader()
        writer.writerows(ratios)

    write_report(medians, ratios)


def write_report(medians, ratios):
    ratio_map = {(row["code"], row["case"]): row for row in ratios}
    lines = [
        "# Physical i7-13700 WSR-native comparison",
        "",
        "Values are medians of three run-level means. Each run retained 5,000",
        "per-call CLOCK_MONOTONIC_RAW measurements after a one-second warm-up.",
        "",
        "The native-corrected source differs from WSR's ZIP only by replacing",
        "the erroneous MAX_ERROR+1 correction scan bound with DATA_LEN. It is",
        "a performance calibration, not the fixed-address security baseline,",
        "because its parity recomputation retains received-data-indexed mod8_tab loads.",
        "",
        "| Code | Case | Native corrected (us) | Enhanced WSR (us) | Core (us) | Complete (us) | Enhanced/native | Enhanced/complete |",
        "|---|---|---:|---:|---:|---:|---:|---:|",
    ]
    for code in CODES:
        for case in CASES:
            values = [medians[(code, method, case)] / 1000.0 for method in METHODS]
            ratio = ratio_map[(code, case)]
            lines.append(
                f"| {code} | {case} | {values[0]:.3f} | {values[1]:.3f} | "
                f"{values[2]:.3f} | {values[3]:.3f} | "
                f"{float(ratio['enhanced_over_native']):.3f}x | "
                f"{float(ratio['enhanced_over_complete']):.2f}x |"
            )
    lines.append("")
    (RESULTS / "RESULTS.md").write_text("\n".join(lines), encoding="ascii")


def main():
    rows = read_rows()
    verify_raw(rows)
    summarize(rows)


if __name__ == "__main__":
    main()
