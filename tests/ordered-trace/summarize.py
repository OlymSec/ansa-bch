#!/usr/bin/env python3
"""Check that every tested input has the same ordered trace per code."""

import csv
import sys


def main() -> int:
    if len(sys.argv) != 2:
        print(f"usage: {sys.argv[0]} TRACE_HASHES.csv", file=sys.stderr)
        return 2

    with open(sys.argv[1], newline="", encoding="ascii") as source:
        rows = list(csv.DictReader(source))

    failed = False
    for code in ("c384", "c320"):
        selected = [row for row in rows if row["code"] == code]
        signatures = {
            (
                row["event_count"],
                row["instructions"],
                row["loads"],
                row["stores"],
                row["modifies"],
                row["sha256"],
            )
            for row in selected
        }
        if len(selected) == 0:
            print(f"{code}: no traces")
            failed = True
        elif len(signatures) != 1:
            print(f"{code}: FAIL: {len(signatures)} distinct ordered traces")
            failed = True
        else:
            row = selected[0]
            print(
                f"{code}: PASS: {len(selected)} input/coin pairs, "
                f"{row['event_count']} events, "
                f"sha256={row['sha256']}"
            )
    return 1 if failed else 0


if __name__ == "__main__":
    raise SystemExit(main())
