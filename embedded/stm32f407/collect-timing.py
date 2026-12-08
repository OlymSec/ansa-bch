#!/usr/bin/env python3
"""Collect and summarize the STM32F407 Section 5 timing stream."""

import argparse
import csv
import json
import math
import os
import struct
import subprocess
import time
import zlib
from pathlib import Path

import numpy as np
import serial

PACKET = struct.Struct("<IBBBBII8II")
MAGIC = 0x54494D31
ACK = b"\x06"
NAK = b"\x15"
STAGES = (
    "prepare",
    "syndrome",
    "locator",
    "chien",
    "inverse-rotate",
    "correction",
    "postprocess",
    "cleanup",
)
CLASSES = {
    0: "clean",
    1: "one-error",
    2: "endpoint-error",
    3: "weight-t",
    4: "weight-t+1",
    5: "uniform",
    6: "weight-128",
    7: "weight-256",
    8: "weight-383",
    9: "same-control-a",
    10: "same-control-b",
}
VARIANTS = {
    0: "core",
    1: "complete-prepared",
    2: "complete-fresh-rng",
    3: "leaky-core",
}
CONTRASTS = (
    (0, 1, "clean/one-error"),
    (0, 2, "clean/endpoint-error"),
    (0, 3, "clean/weight-t"),
    (0, 4, "clean/weight-t+1"),
    (3, 4, "weight-t/weight-t+1"),
    (9, 10, "same-control"),
)


def read_until(ser, marker):
    while True:
        line = ser.readline()
        if not line:
            raise TimeoutError(f"timed out waiting for {marker!r}")
        text = line.decode("ascii", "replace").strip()
        if text == marker:
            return


def read_to_marker(ser, marker):
    needle = marker.encode("ascii") + b"\n"
    pending = bytearray()
    while True:
        chunk = ser.read(256)
        if not chunk:
            raise TimeoutError(f"timed out waiting for {marker!r}")
        pending.extend(chunk)
        offset = pending.find(needle)
        if offset >= 0:
            return bytearray(pending[offset + len(needle) :])


def drain_input(ser):
    try:
        ser.reset_input_buffer()
        return
    except OSError:
        pass
    while ser.read(256):
        pass


def read_exact(ser, count, pending=None):
    data = bytearray()
    if pending:
        take = min(count, len(pending))
        data.extend(pending[:take])
        del pending[:take]
    while len(data) < count:
        chunk = ser.read(count - len(data))
        if not chunk:
            raise TimeoutError("timed out while reading binary timing stream")
        data.extend(chunk)
    return bytes(data)


def read_packet(ser, pending):
    packet_bytes = read_exact(ser, PACKET.size, pending)
    fields = PACKET.unpack(packet_bytes)
    if fields[0] == MAGIC and fields[-1] == packet_crc(packet_bytes):
        return packet_bytes, fields

    # If a byte was lost or extra console text slipped into the stream, align
    # again on the packet magic before declaring the packet invalid.
    window = bytearray(packet_bytes)
    magic = struct.pack("<I", MAGIC)
    deadline = time.monotonic() + max(float(ser.timeout or 0.0), 1.0)
    while time.monotonic() < deadline:
        offset = window.find(magic)
        if offset > 0:
            del window[:offset]
        while len(window) < PACKET.size:
            chunk = ser.read(PACKET.size - len(window))
            if not chunk:
                break
            window.extend(chunk)
        if len(window) >= PACKET.size:
            candidate = bytes(window[:PACKET.size])
            fields = PACKET.unpack(candidate)
            if fields[0] == MAGIC and fields[-1] == packet_crc(candidate):
                del window[:PACKET.size]
                pending[:0] = window
                return candidate, fields
            del window[:1]
            continue
        chunk = ser.read(1)
        if chunk:
            window.extend(chunk)

    return packet_bytes, fields


def packet_crc(packet_bytes):
    return zlib.crc32(packet_bytes[:-4]) & 0xffffffff


def write_checkpoint(path, *, status, packet_count, expected, retries,
                     last_fields=None, error=None):
    data = {
        "status": status,
        "packet_count": packet_count,
        "expected_packets": expected,
        "retries": retries,
        "last_packet": last_fields,
    }
    if error is not None:
        data["error"] = error
    temporary = path.with_suffix(".tmp")
    temporary.write_text(json.dumps(data, indent=2) + "\n")
    temporary.replace(path)


def mean_var(x):
    x = np.asarray(x, dtype=np.float64)
    return float(x.mean()), float(x.var(ddof=1))


def welch_t(x, y):
    mx, vx = mean_var(x)
    my, vy = mean_var(y)
    se2 = vx / len(x) + vy / len(y)
    if se2:
        return (mx - my) / math.sqrt(se2), mx - my, 1.96 * math.sqrt(se2)
    if mx == my:
        return 0.0, 0.0, 0.0
    return math.copysign(math.inf, mx - my), mx - my, 0.0


def hedges_g(x, y):
    x = np.asarray(x, dtype=np.float64)
    y = np.asarray(y, dtype=np.float64)
    nx, ny = len(x), len(y)
    pooled = math.sqrt(
        ((nx - 1) * x.var(ddof=1) + (ny - 1) * y.var(ddof=1)) / (nx + ny - 2)
    )
    if not pooled:
        delta = float(x.mean() - y.mean())
        if delta == 0.0:
            return 0.0
        return math.copysign(math.inf, delta)
    correction = 1.0 - 3.0 / (4.0 * (nx + ny) - 9.0)
    return correction * (x.mean() - y.mean()) / pooled


def brown_forsythe(x, y):
    return welch_t(np.abs(x - np.median(x)), np.abs(y - np.median(y)))[0]


def epps_singleton_proxy(x, y):
    """Fixed-frequency characteristic-function quadratic statistic.

    This is the Epps-Singleton characteristic-function comparison written in
    a numerically stable two-sample Hotelling form. It is archived as a
    statistic; no asymptotic p-value is asserted by this script.
    """
    scale = np.std(np.concatenate((x, y)))
    scale = scale if scale else 1.0
    freqs = np.array((0.4, 0.8, 1.2, 1.6), dtype=np.float64) / scale
    def features(z):
        return np.concatenate(
            [np.cos(np.outer(z, freqs)), np.sin(np.outer(z, freqs))], axis=1
        )
    fx, fy = features(x), features(y)
    d = fx.mean(axis=0) - fy.mean(axis=0)
    cov = fx.var(axis=0, ddof=1) / len(x) + fy.var(axis=0, ddof=1) / len(y)
    return float(np.sum((d * d) / np.maximum(cov, 1e-18)))


def cvm_statistic(x, y):
    pooled = np.sort(np.concatenate((x, y)))
    if not len(pooled):
        return 0.0
    fx = np.searchsorted(np.sort(x), pooled, side="right") / len(x)
    fy = np.searchsorted(np.sort(y), pooled, side="right") / len(y)
    return float(np.mean((fx - fy) ** 2))


def energy_distance(x, y, limit=1024):
    rng = np.random.default_rng(0x5EC710)
    if len(x) > limit:
        x = rng.choice(x, limit, replace=False)
    if len(y) > limit:
        y = rng.choice(y, limit, replace=False)
    cross = np.abs(x[:, None] - y[None, :]).mean()
    xx = np.abs(x[:, None] - x[None, :]).mean()
    yy = np.abs(y[:, None] - y[None, :]).mean()
    return float(2.0 * cross - xx - yy)


def metrics(x, y):
    t, delta, ci = welch_t(x, y)
    vx = float(np.var(x, ddof=1))
    vy = float(np.var(y, ddof=1))
    mx = float(np.mean(x))
    my = float(np.mean(y))
    if vx == 0.0 and vy == 0.0:
        distribution_status = (
            "exact-equality" if mx == my else "degenerate-separated"
        )
    else:
        distribution_status = "non-degenerate"
    return {
        "mean0": mx,
        "mean1": my,
        "variance0": vx,
        "variance1": vy,
        "delta": delta,
        "ci95_halfwidth": ci,
        "welch_t": t,
        "hedges_g": hedges_g(x, y),
        "brown_forsythe_t": brown_forsythe(x, y),
        "epps_singleton_stat": epps_singleton_proxy(x, y),
        "cvm_stat": cvm_statistic(x, y),
        "energy_distance": energy_distance(x, y),
        "distribution_status": distribution_status,
    }


def reset_board():
    last_error = None
    commands = (
        [
            os.environ.get("OPENOCD", "openocd"),
            "-f", os.environ.get("OPENOCD_INTERFACE", "interface/stlink-v2.cfg"),
            "-f", os.environ.get("OPENOCD_TARGET", "target/stm32f4x.cfg"),
            "-c", "init",
            "-c", "reset run",
            "-c", "shutdown",
        ],
        ["st-flash", "reset"],
    )
    for command in commands:
        for _ in range(5):
            result = subprocess.run(
                command,
                stdout=subprocess.PIPE,
                stderr=subprocess.PIPE,
                universal_newlines=True,
            )
            output = (result.stdout or "") + (result.stderr or "")
            stlink_not_found = "Couldn't find any ST-Link devices" in output
            if result.returncode == 0 and not stlink_not_found:
                time.sleep(0.5)
                return
            last_error = output
            time.sleep(0.5)
    raise RuntimeError(f"board reset failed: {last_error}")


def wait_for_timing_stream(ser, args):
    last_error = None
    attempts = max(1, args.marker_attempts)
    for attempt in range(1, attempts + 1):
        try:
            drain_input(ser)
            if args.reset:
                reset_board()
                if args.post_reset_delay:
                    time.sleep(args.post_reset_delay)
            print(
                f"waiting for TIMING_STREAM_BEGIN "
                f"attempt {attempt}/{attempts}",
                flush=True,
            )
            return read_to_marker(ser, "TIMING_STREAM_BEGIN")
        except Exception as exc:
            last_error = exc
            print(
                f"TIMING_STREAM_BEGIN attempt {attempt}/{attempts} failed: "
                f"{type(exc).__name__}: {exc}",
                flush=True,
            )
    raise last_error


def enabled_code_count(code_mask):
    return sum(1 for code in (0, 1) if ((code_mask >> code) & 1) != 0)


def main():
    parser = argparse.ArgumentParser()
    parser.add_argument("--serial", required=True)
    parser.add_argument("--baud", type=int, default=115200)
    parser.add_argument("--samples", type=int, required=True)
    parser.add_argument("--repetitions", type=int, required=True)
    parser.add_argument("--out", required=True)
    parser.add_argument("--table9", type=int, default=0)
    parser.add_argument("--table9-only", action="store_true")
    parser.add_argument("--code-mask", type=int, default=3)
    parser.add_argument("--reset", action="store_true")
    parser.add_argument("--read-timeout", type=float, default=3.0)
    parser.add_argument("--max-consecutive-retries", type=int, default=5)
    parser.add_argument("--marker-attempts", type=int, default=3)
    parser.add_argument("--post-reset-delay", type=float, default=1.0)
    parser.add_argument("--skip-summary", action="store_true")
    args = parser.parse_args()

    out = Path(args.out)
    out.mkdir(parents=True, exist_ok=True)
    raw_path = out / "raw-records.bin"
    checkpoint_path = out / "checkpoint.json"
    group_dir = out / "groups"
    group_dir.mkdir(exist_ok=True)
    group_files = {}
    group_handles = {}
    code_count = enabled_code_count(args.code_mask)
    expected = (
        0 if args.table9_only
        else code_count * 2 * args.repetitions * args.samples * 11
    )
    if args.table9:
        expected += code_count * 2 * 2 * args.repetitions * args.samples

    write_checkpoint(
        checkpoint_path,
        status="opening",
        packet_count=0,
        expected=expected,
        retries=0,
    )
    try:
        ser = serial.Serial(
            args.serial,
            args.baud,
            timeout=args.read_timeout,
            dsrdtr=False,
            rtscts=False,
        )
    except Exception as exc:
        write_checkpoint(
            checkpoint_path,
            status="failed",
            packet_count=0,
            expected=expected,
            retries=0,
            error=f"{type(exc).__name__}: {exc}",
        )
        raise

    with ser:
        try:
            ser.dtr = False
            ser.rts = False
        except OSError:
            # Some USB serial and pseudo-terminal drivers do not expose
            # modem-control ioctls; the timing protocol does not require them.
            pass
        try:
            pending = wait_for_timing_stream(ser, args)
        except Exception as exc:
            write_checkpoint(
                checkpoint_path,
                status="failed",
                packet_count=0,
                expected=expected,
                retries=0,
                error=f"{type(exc).__name__}: {exc}",
            )
            raise
        packet_count = 0
        last_packet = None
        last_fields = None
        retries = 0
        retry_count = 0
        write_checkpoint(
            checkpoint_path,
            status="running",
            packet_count=0,
            expected=expected,
            retries=0,
        )
        try:
            with raw_path.open("wb") as raw:
                while packet_count < expected:
                    try:
                        packet_bytes, fields = read_packet(ser, pending)
                    except TimeoutError:
                        ser.write(NAK)
                        ser.flush()
                        retries += 1
                        retry_count += 1
                        if retries > args.max_consecutive_retries:
                            raise
                        continue
                    if fields[0] != MAGIC or fields[-1] != packet_crc(packet_bytes):
                        ser.write(NAK)
                        ser.flush()
                        retries += 1
                        retry_count += 1
                        if retries > args.max_consecutive_retries:
                            raise ValueError(
                                "too many invalid timing packets"
                            )
                        continue
                    ser.write(ACK)
                    ser.flush()
                    retries = 0
                    if packet_bytes == last_packet:
                        continue
                    last_packet = packet_bytes
                    last_fields = {
                        "code": fields[1],
                        "variant": fields[2],
                        "class": fields[3],
                        "repetition": fields[4],
                        "sample_index": fields[5],
                    }
                    raw.write(packet_bytes)
                    _, code, variant, cls, rep, index, total, *stages, _ = fields
                    key = (code, variant, rep, cls)
                    if key not in group_files:
                        group_files[key] = (
                            f"code{key[0]}-variant{key[1]}-rep{key[2]}-"
                            f"class{key[3]}.u32"
                        )
                        group_handles[key] = (
                            group_dir / group_files[key]
                        ).open("wb")
                    group_handles[key].write(struct.pack("<9I", total, *stages))
                    packet_count += 1
                    if packet_count % 1024 == 0:
                        write_checkpoint(
                            checkpoint_path,
                            status="running",
                            packet_count=packet_count,
                            expected=expected,
                            retries=retry_count,
                            last_fields=last_fields,
                        )
        except Exception as exc:
            write_checkpoint(
                checkpoint_path,
                status="failed",
                packet_count=packet_count,
                expected=expected,
                retries=retry_count,
                last_fields=last_fields,
                error=f"{type(exc).__name__}: {exc}",
            )
            raise
        finally:
            for handle in group_handles.values():
                handle.close()
        stream_end_marker = b"TIMING_STREAM_END\n"
        stream_end_seen = stream_end_marker in pending
        deadline = time.monotonic() + 2.0
        while not stream_end_seen and time.monotonic() < deadline:
            tail = ser.read(512)
            if tail:
                pending.extend(tail)
                stream_end_seen = stream_end_marker in pending
        write_checkpoint(
            checkpoint_path,
            status="complete",
            packet_count=packet_count,
            expected=expected,
            retries=retry_count,
            last_fields=last_fields,
        )

    manifest = {
        "packet_bytes": PACKET.size,
        "protocol": "crc32-stop-and-wait",
        "retries": retry_count,
        "samples_per_class": args.samples,
        "repetitions": args.repetitions,
        "code_mask": args.code_mask,
        "table9_only": bool(args.table9_only),
        "stages": STAGES,
        "classes": CLASSES,
        "variants": VARIANTS,
        "raw_records": raw_path.name,
        "stream_end_seen": stream_end_seen,
        "groups": {
            ",".join(str(part) for part in key): filename
            for key, filename in group_files.items()
        },
    }
    (out / "manifest.json").write_text(json.dumps(manifest, indent=2) + "\n")
    if args.skip_summary:
        print(out / "manifest.json")
        return

    rows = []
    for code in (0, 1):
        for variant, variant_name in VARIANTS.items():
            if variant not in (0, 1, 2, 3):
                continue
            for rep in range(args.repetitions):
                loaded = {}
                for cls in CLASSES:
                    filename = group_files.get((code, variant, rep, cls))
                    path = group_dir / filename if filename else None
                    if path is not None and path.exists():
                        loaded[cls] = np.fromfile(path, dtype="<u4").reshape(-1, 9)
                if 0 not in loaded:
                    continue
                for cls0, cls1, label in CONTRASTS:
                    if cls0 not in loaded or cls1 not in loaded:
                        continue
                    for metric_index, metric_name in enumerate(("total", *STAGES)):
                        result = metrics(
                            loaded[cls0][:, metric_index],
                            loaded[cls1][:, metric_index],
                        )
                        rows.append(
                            {
                                "code": "C384" if code == 0 else "C320",
                                "variant": variant_name,
                                "repetition": rep,
                                "metric": metric_name,
                                "contrast": label,
                                **result,
                            }
                        )

    csv_path = out / "all-comparisons.csv"
    with csv_path.open("w", newline="") as csv_file:
        writer = csv.DictWriter(csv_file, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)

    lines = [
        "# STM32F407 Tables 6–9 Timing Campaign",
        "",
        f"- raw records: `{raw_path}`",
        f"- samples per class: `{args.samples}`",
        f"- repetitions: `{args.repetitions}`",
        "- timer: DWT cycle counter at 168 MHz",
        "- UART output is outside the timed interval",
        "",
        "## Worst absolute Welch t",
        "",
        "| code | variant | metric | contrast | repetition | status | Welch t | mean0 | mean1 | Hedges g |",
        "|---|---|---|---|---:|---|---:|---:|---:|---:|",
    ]
    for code in ("C384", "C320"):
        for variant in sorted({r["variant"] for r in rows}):
            selected = [
                r for r in rows if r["code"] == code and r["variant"] == variant
            ]
            if not selected:
                continue
            row = max(selected, key=lambda item: abs(item["welch_t"]))
            lines.append(
                f"| {code} | {variant} | {row['metric']} | {row['contrast']} | "
                f"{row['repetition']} | {row['distribution_status']} | "
                f"{row['welch_t']:.6f} | "
                f"{row['mean0']:.3f} | {row['mean1']:.3f} | "
                f"{row['hedges_g']:.6f} |"
            )
    (out / "timing-results.md").write_text("\n".join(lines) + "\n")
    print(out / "timing-results.md")


if __name__ == "__main__":
    main()
