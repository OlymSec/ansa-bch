#!/usr/bin/env python3

import csv
import gzip
import re
import statistics
from collections import defaultdict
from pathlib import Path


ROOT = Path(__file__).resolve().parent
RESULTS = ROOT / "results" / "fast-safe-wsr"
ORDER = ["BCH511-384-t14", "BCH511-320-t21"]
METHODS = [
    "leaky-clean-fast-path",
    "table-free-complete",
    "wsr-masked-table",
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
    if len(checks) != 36:
        raise ValueError(f"expected 36 raw case blocks, found {len(checks)}")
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

    output = []
    medians = {}
    for code in ORDER:
        for implementation in METHODS:
            for case in CASES:
                values = groups[(code, implementation, case)]
                if len(values) != 3:
                    raise ValueError(
                        f"expected three runs for {(code, implementation, case)}"
                    )
                median = statistics.median(values)
                medians[(code, implementation, case)] = median
                output.append({
                    "code": code,
                    "radius": radii[code],
                    "implementation": implementation,
                    "case": case,
                    "median_run_mean_ns": f"{median:.6f}",
                    "minimum_run_mean_ns": f"{min(values):.6f}",
                    "maximum_run_mean_ns": f"{max(values):.6f}",
                })
    with (RESULTS / "median.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(output[0]))
        writer.writeheader()
        writer.writerows(output)

    ratios = []
    for code in ORDER:
        for case in CASES:
            fast = medians[(code, "leaky-clean-fast-path", case)]
            safe = medians[(code, "table-free-complete", case)]
            wsr = medians[(code, "wsr-masked-table", case)]
            ratios.append({
                "code": code,
                "case": case,
                "safe_over_fast": f"{safe / fast:.6f}",
                "wsr_over_safe": f"{wsr / safe:.6f}",
                "wsr_over_fast": f"{wsr / fast:.6f}",
            })
    with (RESULTS / "ratios.csv").open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(ratios[0]))
        writer.writeheader()
        writer.writerows(ratios)

    lines = [
        "# Physical i7-13700 focused BCH comparison",
        "",
        "Values are medians of three run-level means. Each run retained 5,000",
        "per-call CLOCK_MONOTONIC_RAW measurements after a one-second warm-up.",
        "",
        "| Code | Case | Leaky fast path (us) | New safe BCH (us) | WSR masked (us) | WSR / safe |",
        "|---|---|---:|---:|---:|---:|",
    ]
    ratio_map = {(row["code"], row["case"]): row for row in ratios}
    for code in ORDER:
        for case in CASES:
            fast = medians[(code, "leaky-clean-fast-path", case)] / 1000.0
            safe = medians[(code, "table-free-complete", case)] / 1000.0
            wsr = medians[(code, "wsr-masked-table", case)] / 1000.0
            ratio = float(ratio_map[(code, case)]["wsr_over_safe"])
            lines.append(
                f"| {code} | {case} | {fast:.3f} | {safe:.3f} | "
                f"{wsr:.3f} | {ratio:.2f}x |"
            )
    lines.extend([
        "",
        "The fast build enables an explicitly non-constant-work clean-word early",
        "return. The safe column is the complete table-free wrapper, including",
        "fresh operating-system randomness, codeword masking, coordinate",
        "randomization and restoration, final selection, and cleanup.",
        "",
    ])
    (RESULTS / "RESULTS.md").write_text("\n".join(lines), encoding="ascii")


def main():
    rows = read_rows()
    verify_raw(rows)
    summarize(rows)


if __name__ == "__main__":
    main()
