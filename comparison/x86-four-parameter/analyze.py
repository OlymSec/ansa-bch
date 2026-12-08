#!/usr/bin/env python3

import csv
import gzip
import re
import statistics
from collections import defaultdict
from pathlib import Path


ROOT = Path(__file__).resolve().parent
RESULTS = ROOT / "results"
ORDER = [
    "BCH511-392-t13",
    "BCH511-384-t14",
    "BCH511-320-t21",
    "BCH511-264-t29",
]
METHODS = ["wsr-masked-table", "table-free-core", "table-free-complete"]
CASES = ["clean", "one-error"]


def read_run_rows():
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
            checks.append(
                {
                    "file": path.name,
                    "repetition": repetition,
                    "code": code,
                    "implementation": implementation,
                    "case": case,
                    "samples": count,
                    "recomputed_mean_ns": f"{observed:.6f}",
                    "recorded_mean_ns": f"{recorded:.6f}",
                }
            )
    with (RESULTS / "raw-recheck.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(checks[0]))
        writer.writeheader()
        writer.writerows(checks)


def summarize(rows):
    groups = defaultdict(list)
    radii = {}
    for row in rows:
        key = (row["code"], row["implementation"], row["case"])
        groups[key].append(float(row["mean_ns"]))
        radii[row["code"]] = int(row["radius"])

    summary = []
    medians = {}
    for code in ORDER:
        for implementation in METHODS:
            for case in CASES:
                values = groups[(code, implementation, case)]
                if len(values) != 3:
                    raise ValueError(f"expected three runs for {(code, implementation, case)}")
                median = statistics.median(values)
                medians[(code, implementation, case)] = median
                summary.append(
                    {
                        "code": code,
                        "radius": radii[code],
                        "implementation": implementation,
                        "case": case,
                        "median_run_mean_ns": f"{median:.6f}",
                        "minimum_run_mean_ns": f"{min(values):.6f}",
                        "maximum_run_mean_ns": f"{max(values):.6f}",
                    }
                )
    with (RESULTS / "median.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(summary[0]))
        writer.writeheader()
        writer.writerows(summary)

    ratios = []
    for code in ORDER:
        for case in CASES:
            wsr = medians[(code, "wsr-masked-table", case)]
            core = medians[(code, "table-free-core", case)]
            complete = medians[(code, "table-free-complete", case)]
            ratios.append(
                {
                    "code": code,
                    "case": case,
                    "wsr_over_core": f"{wsr / core:.6f}",
                    "wsr_over_complete": f"{wsr / complete:.6f}",
                    "complete_over_core_percent": f"{100.0 * (complete / core - 1.0):.6f}",
                }
            )
    with (RESULTS / "ratios.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(ratios[0]))
        writer.writeheader()
        writer.writerows(ratios)

    write_markdown(medians, ratios)


def write_markdown(medians, ratios):
    ratio_map = {(row["code"], row["case"]): row for row in ratios}
    lines = [
        "# Physical i7-13700 BCH comparison",
        "",
        "Values are medians of three run-level means. Each run retained 5,000",
        "per-call CLOCK_MONOTONIC_RAW measurements after a one-second warm-up.",
        "",
        "| Code | Case | WSR masked (us) | Table-free core (us) | Complete wrapper (us) | WSR / complete |",
        "|---|---|---:|---:|---:|---:|",
    ]
    for code in ORDER:
        for case in CASES:
            wsr = medians[(code, "wsr-masked-table", case)] / 1000.0
            core = medians[(code, "table-free-core", case)] / 1000.0
            complete = medians[(code, "table-free-complete", case)] / 1000.0
            ratio = ratio_map[(code, case)]["wsr_over_complete"]
            lines.append(
                f"| {code} | {case} | {wsr:.3f} | {core:.3f} | "
                f"{complete:.3f} | {float(ratio):.2f}x |"
            )
    lines.extend(
        [
            "",
            "The complete-wrapper column includes fresh operating-system randomness,",
            "valid-codeword masking, coordinate randomization, restoration, and cleanup.",
            "",
        ]
    )
    (RESULTS / "RESULTS.md").write_text("\n".join(lines), encoding="ascii")


def main():
    rows = read_run_rows()
    verify_raw(rows)
    summarize(rows)


if __name__ == "__main__":
    main()
