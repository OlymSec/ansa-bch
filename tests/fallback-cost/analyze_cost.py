#!/usr/bin/env python3
import argparse
import csv
import re
import statistics
from pathlib import Path


NAME_RE = re.compile(r"r([1-9][0-9]*)-(c(?:320|384))-(generic|fallback)-summary[.]csv")
PAIR_TO_MODE = {
    "blinded-fresh:clean-vs-one-at-0": "fresh",
    "blinded-fresh-no-coordinate:clean-vs-one-at-0": "coordinate-zero",
}
FREQUENCY_HZ = 24_000_000


def load(results_dir):
    records = {}
    samples = {}
    for path in sorted(results_dir.glob("r*-*-*-summary.csv")):
        match = NAME_RE.fullmatch(path.name)
        if match is None:
            continue
        repetition, code, backend = match.groups()
        with path.open(newline="") as handle:
            for row in csv.DictReader(handle):
                mode = PAIR_TO_MODE.get(row["pair"])
                if mode is None:
                    continue
                key = (code, mode, backend)
                records.setdefault(key, []).append(
                    (int(repetition), float(row["mean0_ticks"]), float(row["mean1_ticks"]))
                )
                samples.setdefault(key, set()).add(int(row["n_per_class"]))
    return records, samples


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--results", type=Path, default=Path("results"))
    parser.add_argument("--output", type=Path, default=Path("summary.csv"))
    args = parser.parse_args()

    records, samples = load(args.results)
    required = {
        (code, mode, backend)
        for code in ("c384", "c320")
        for mode in ("fresh", "coordinate-zero")
        for backend in ("generic", "fallback")
    }
    if set(records) != required:
        raise SystemExit(f"incomplete result set: missing={sorted(required - set(records))}")

    medians = {}
    for key, values in records.items():
        repetitions = [item[0] for item in values]
        if sorted(repetitions) != [1, 2, 3] or samples[key] != {5000}:
            raise SystemExit(f"unexpected campaign shape for {key}")
        medians[key] = (
            statistics.median(item[1] for item in values),
            statistics.median(item[2] for item in values),
        )

    fields = [
        "code",
        "mode",
        "backend",
        "repetitions",
        "samples_per_class",
        "clean_ticks_median",
        "one_error_ticks_median",
        "clean_us_median",
        "one_error_us_median",
        "clean_slowdown_vs_generic",
        "one_error_slowdown_vs_generic",
        "run_mean_relative_range_percent",
    ]
    with args.output.open("w", newline="") as handle:
        writer = csv.DictWriter(handle, fieldnames=fields)
        writer.writeheader()
        for code in ("c384", "c320"):
            for mode in ("fresh", "coordinate-zero"):
                baseline = medians[(code, mode, "generic")]
                for backend in ("generic", "fallback"):
                    clean, one_error = medians[(code, mode, backend)]
                    run_means = [
                        (clean_run + error_run) / 2
                        for _, clean_run, error_run in records[(code, mode, backend)]
                    ]
                    relative_range = (
                        (max(run_means) - min(run_means))
                        / statistics.median(run_means)
                        * 100
                    )
                    writer.writerow(
                        {
                            "code": code,
                            "mode": mode,
                            "backend": backend,
                            "repetitions": 3,
                            "samples_per_class": 5000,
                            "clean_ticks_median": f"{clean:.6f}",
                            "one_error_ticks_median": f"{one_error:.6f}",
                            "clean_us_median": f"{clean * 1_000_000 / FREQUENCY_HZ:.6f}",
                            "one_error_us_median": f"{one_error * 1_000_000 / FREQUENCY_HZ:.6f}",
                            "clean_slowdown_vs_generic": f"{clean / baseline[0]:.6f}",
                            "one_error_slowdown_vs_generic": f"{one_error / baseline[1]:.6f}",
                            "run_mean_relative_range_percent": f"{relative_range:.6f}",
                        }
                    )


if __name__ == "__main__":
    main()
