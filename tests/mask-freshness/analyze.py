#!/usr/bin/env python3
import argparse
import csv
import gzip
import math
from pathlib import Path


class Stats:
    def __init__(self):
        self.n = 0
        self.mean = 0.0
        self.m2 = 0.0

    def add(self, value):
        self.n += 1
        delta = value - self.mean
        self.mean += delta / self.n
        self.m2 += delta * (value - self.mean)

    @property
    def variance(self):
        return self.m2 / (self.n - 1)


def analyze_file(path):
    grouped = {}
    with gzip.open(path, "rt", newline="") as source:
        reader = csv.DictReader(source)
        metrics = [name for name in reader.fieldnames if name.endswith("_ticks")]
        for row in reader:
            label = int(row["label"])
            for metric in metrics:
                grouped.setdefault((metric, label), Stats()).add(float(row[metric]))

    rows = []
    for metric in metrics:
        left = grouped[(metric, 0)]
        right = grouped[(metric, 1)]
        standard_error = math.sqrt(
            left.variance / left.n + right.variance / right.n
        )
        delta = left.mean - right.mean
        welch = delta / standard_error if standard_error else 0.0
        pooled = math.sqrt(
            ((left.n - 1) * left.variance + (right.n - 1) * right.variance)
            / (left.n + right.n - 2)
        )
        degrees_of_freedom = left.n + right.n - 2
        correction = 1.0 - 3.0 / (4.0 * degrees_of_freedom - 1.0)
        effect = correction * delta / pooled if pooled else 0.0
        rows.append(
            {
                "metric": metric,
                "n0": left.n,
                "n1": right.n,
                "mean0": f"{left.mean:.9f}",
                "mean1": f"{right.mean:.9f}",
                "delta": f"{delta:.9f}",
                "ci95_low": f"{delta - 1.959964 * standard_error:.9f}",
                "ci95_high": f"{delta + 1.959964 * standard_error:.9f}",
                "sd0": f"{math.sqrt(left.variance):.9f}",
                "sd1": f"{math.sqrt(right.variance):.9f}",
                "welch_t": f"{welch:.9f}",
                "hedges_g": f"{effect:.9f}",
            }
        )
    return rows


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("results", type=Path)
    args = parser.parse_args()
    raw_dir = args.results / "raw"
    summary_dir = args.results / "summary"
    summary_dir.mkdir(parents=True, exist_ok=True)
    fieldnames = [
        "metric", "n0", "n1", "mean0", "mean1", "delta", "ci95_low",
        "ci95_high", "sd0", "sd1", "welch_t", "hedges_g",
    ]
    combined = []
    for path in sorted(raw_dir.glob("*.csv.gz")):
        stem = path.name[:-7]
        rows = analyze_file(path)
        with (summary_dir / f"{stem}.csv").open("w", newline="") as target:
            writer = csv.DictWriter(target, fieldnames=fieldnames)
            writer.writeheader()
            writer.writerows(rows)
        parts = stem.split("-")
        code = parts[0]
        run = parts[-1]
        mode = stem[len(code) + 1 : -(len(run) + 1)]
        for row in rows:
            combined.append({"code": code, "mode": mode, "run": run, **row})

    combined_fields = ["code", "mode", "run", *fieldnames]
    with (summary_dir / "all-results.csv").open("w", newline="") as target:
        writer = csv.DictWriter(target, fieldnames=combined_fields)
        writer.writeheader()
        writer.writerows(combined)

    configurations = []
    for code in ("c384", "c320"):
        modes = sorted({row["mode"] for row in combined if row["code"] == code})
        for mode in modes:
            selected = [
                row for row in combined if row["code"] == code and row["mode"] == mode
            ]
            total = sorted(
                (row for row in selected if row["metric"] == "total_ticks"),
                key=lambda row: row["run"],
            )
            worst = max(selected, key=lambda row: abs(float(row["welch_t"])))
            configurations.append(
                {
                    "code": code,
                    "mode": mode,
                    "total_t_r1_r2_r3": "/".join(row["welch_t"] for row in total),
                    "max_abs_stage_t": f"{abs(float(worst['welch_t'])):.9f}",
                    "max_stage_metric": worst["metric"],
                    "max_stage_run": worst["run"],
                    "max_abs_g": f"{max(abs(float(row['hedges_g'])) for row in selected):.9f}",
                }
            )
    config_fields = list(configurations[0])
    with (summary_dir / "configuration-summary.csv").open("w", newline="") as target:
        writer = csv.DictWriter(target, fieldnames=config_fields)
        writer.writeheader()
        writer.writerows(configurations)


if __name__ == "__main__":
    main()
