#!/usr/bin/env python3
import argparse
import csv
import gzip
import math
import sys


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
        if self.n < 2:
            return float("nan")
        return self.m2 / (self.n - 1)


def open_input(path):
    if path.endswith(".gz"):
        return gzip.open(path, "rt", newline="")
    return open(path, "r", newline="", encoding="utf-8")


def main():
    parser = argparse.ArgumentParser(
        description="Recompute balanced Welch statistics from ANSA raw timing CSV"
    )
    parser.add_argument("input", help="raw CSV, optionally gzip-compressed")
    parser.add_argument("-o", "--output", help="output CSV; default is stdout")
    args = parser.parse_args()

    grouped = {}
    with open_input(args.input) as source:
        reader = csv.DictReader(source)
        required = {"variant", "pair", "label"}
        if reader.fieldnames is None or not required.issubset(reader.fieldnames):
            raise SystemExit("input lacks variant, pair, or label columns")
        metrics = [
            name
            for name in reader.fieldnames
            if name == "ticks" or name.endswith("_ticks")
        ]
        if not metrics:
            raise SystemExit("input has no timing columns")
        for row in reader:
            label = int(row["label"])
            if label not in (0, 1):
                raise SystemExit("label must be 0 or 1")
            for metric in metrics:
                key = (row["variant"], row["pair"], metric, label)
                grouped.setdefault(key, Stats()).add(float(row[metric]))

    output = (
        open(args.output, "w", newline="", encoding="utf-8")
        if args.output
        else sys.stdout
    )
    try:
        writer = csv.writer(output)
        writer.writerow(
            [
                "variant",
                "pair",
                "metric",
                "n0",
                "n1",
                "mean0",
                "mean1",
                "sd0",
                "sd1",
                "welch_t",
            ]
        )
        triples = sorted({key[:3] for key in grouped})
        for variant, pair, metric in triples:
            s0 = grouped.get((variant, pair, metric, 0))
            s1 = grouped.get((variant, pair, metric, 1))
            if s0 is None or s1 is None or s0.n < 2 or s1.n < 2:
                raise SystemExit(
                    f"unbalanced or incomplete group: {variant}/{pair}/{metric}"
                )
            denominator = math.sqrt(s0.variance / s0.n + s1.variance / s1.n)
            welch_t = (s0.mean - s1.mean) / denominator if denominator else 0.0
            writer.writerow(
                [
                    variant,
                    pair,
                    metric,
                    s0.n,
                    s1.n,
                    f"{s0.mean:.9f}",
                    f"{s1.mean:.9f}",
                    f"{math.sqrt(s0.variance):.9f}",
                    f"{math.sqrt(s1.variance):.9f}",
                    f"{welch_t:.9f}",
                ]
            )
    finally:
        if output is not sys.stdout:
            output.close()


if __name__ == "__main__":
    main()
