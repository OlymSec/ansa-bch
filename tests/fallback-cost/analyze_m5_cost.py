#!/usr/bin/env python3
import argparse
import csv
import re
import statistics
from pathlib import Path


NAME_RE = re.compile(r"r([1-9][0-9]*)-(c(?:320|384))-(primary|fallback)-summary[.]csv")


def load(results_dir):
    records = {}
    sample_counts = {}
    frequencies = set()
    for path in sorted(results_dir.glob("r*-*-*-summary.csv")):
        match = NAME_RE.fullmatch(path.name)
        if match is None:
            continue
        repetition, code, backend = match.groups()
        with path.open(newline="") as handle:
            rows = list(csv.DictReader(handle))
        if len(rows) != 1:
            raise SystemExit(f"expected one result row in {path}")
        row = rows[0]
        if row["code"].lower() != code:
            raise SystemExit(f"code mismatch in {path}")
        key = (code, backend)
        records.setdefault(key, []).append(
            (
                int(repetition),
                float(row["mean_clean_ticks"]),
                float(row["mean_one_error_ticks"]),
            )
        )
        sample_counts.setdefault(key, set()).add(int(row["n_per_class"]))
        frequencies.add(int(row["counter_hz"]))
    return records, sample_counts, frequencies


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--results", type=Path, required=True)
    parser.add_argument("--output", type=Path, required=True)
    args = parser.parse_args()

    records, sample_counts, frequencies = load(args.results)
    required = {
        (code, backend)
        for code in ("c384", "c320")
        for backend in ("primary", "fallback")
    }
    if set(records) != required:
        raise SystemExit(f"incomplete result set: missing={sorted(required - set(records))}")
    if len(frequencies) != 1:
        raise SystemExit(f"counter frequency changed: {sorted(frequencies)}")
    frequency = frequencies.pop()

    medians = {}
    for key, values in records.items():
        repetitions = sorted(item[0] for item in values)
        if repetitions != [1, 2, 3] or sample_counts[key] != {5000}:
            raise SystemExit(f"unexpected campaign shape for {key}")
        medians[key] = (
            statistics.median(item[1] for item in values),
            statistics.median(item[2] for item in values),
        )

    fields = [
        "code",
        "backend",
        "dit_mode",
        "repetitions",
        "samples_per_class",
        "counter_hz",
        "clean_ticks_median",
        "one_error_ticks_median",
        "clean_us_median",
        "one_error_us_median",
        "clean_slowdown_vs_primary",
        "one_error_slowdown_vs_primary",
        "run_mean_relative_range_percent",
    ]
    args.output.parent.mkdir(parents=True, exist_ok=True)
    with args.output.open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for code in ("c384", "c320"):
            baseline = medians[(code, "primary")]
            for backend in ("primary", "fallback"):
                clean, one_error = medians[(code, backend)]
                run_means = [
                    (clean_run + error_run) / 2
                    for _, clean_run, error_run in records[(code, backend)]
                ]
                relative_range = (
                    (max(run_means) - min(run_means))
                    / statistics.median(run_means)
                    * 100
                )
                writer.writerow(
                    {
                        "code": code,
                        "backend": backend,
                        "dit_mode": "enabled" if backend == "primary" else "disabled",
                        "repetitions": 3,
                        "samples_per_class": 5000,
                        "counter_hz": frequency,
                        "clean_ticks_median": f"{clean:.6f}",
                        "one_error_ticks_median": f"{one_error:.6f}",
                        "clean_us_median": f"{clean * 1_000_000 / frequency:.6f}",
                        "one_error_us_median": f"{one_error * 1_000_000 / frequency:.6f}",
                        "clean_slowdown_vs_primary": f"{clean / baseline[0]:.6f}",
                        "one_error_slowdown_vs_primary": f"{one_error / baseline[1]:.6f}",
                        "run_mean_relative_range_percent": f"{relative_range:.6f}",
                    }
                )


if __name__ == "__main__":
    main()
