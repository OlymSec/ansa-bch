#!/usr/bin/env python3
"""Extract and hash the ordered Lackey trace between two marker stores."""

import argparse
import hashlib
import re
import sys


EVENT_RE = re.compile(r"^([ILSM])\s+([0-9a-fA-F]+),(\d+)$")


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--input", required=True)
    parser.add_argument("--marker", required=True, type=lambda value: int(value, 16))
    parser.add_argument("--code", required=True)
    parser.add_argument("--coin", required=True, type=int)
    parser.add_argument("--case", required=True, type=int)
    parser.add_argument("--trace-out")
    args = parser.parse_args()

    digest = hashlib.sha256()
    counts = {"I": 0, "L": 0, "S": 0, "M": 0}
    marker_stores = 0
    active = False
    trace_output = open(args.trace_out, "w", encoding="ascii") if args.trace_out else None

    try:
        with open(args.input, "r", encoding="ascii", errors="replace") as source:
            for raw_line in source:
                match = EVENT_RE.match(raw_line.strip())
                if match is None:
                    continue
                operation = match.group(1)
                address = int(match.group(2), 16)
                width = int(match.group(3))

                if operation in ("S", "M") and address == args.marker:
                    marker_stores += 1
                    if marker_stores == 1:
                        active = True
                        continue
                    if marker_stores == 2:
                        active = False
                        break

                if not active:
                    continue

                normalized = f"{operation},{address:016x},{width}\n"
                digest.update(normalized.encode("ascii"))
                counts[operation] += 1
                if trace_output is not None:
                    trace_output.write(normalized)
    finally:
        if trace_output is not None:
            trace_output.close()

    if marker_stores != 2:
        print(
            f"expected two stores to marker 0x{args.marker:x}, found {marker_stores}",
            file=sys.stderr,
        )
        return 1

    total = sum(counts.values())
    print(
        f"{args.code},{args.coin},{args.case},{total},{counts['I']},{counts['L']},"
        f"{counts['S']},{counts['M']},{digest.hexdigest()}"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
