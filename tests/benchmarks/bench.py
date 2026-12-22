#!/usr/bin/env python3
"""Standalone Pycp benchmark harness (not part of tests/run.sh).

Usage:
    python3 tests/benchmarks/bench.py [--pycp build/pycp] [--runs 5] [fixture ...]
"""
from __future__ import annotations

import argparse
import statistics
import subprocess
import sys
import time
from pathlib import Path

FIXTURES = [
    "int_arith",
    "string_concat",
    "recursion",
    "iteration",
    "attr_call",
    "map_view",
]


def run_one(pycp: Path, fixture: Path, runs: int) -> tuple[float, float]:
    samples: list[float] = []
    for _ in range(runs):
        start = time.perf_counter()
        proc = subprocess.run(
            [str(pycp), str(fixture)],
            stdout=subprocess.DEVNULL,
            stderr=subprocess.PIPE,
            text=True,
        )
        elapsed = (time.perf_counter() - start) * 1000.0
        if proc.returncode != 0:
            raise RuntimeError(f"{fixture.name} failed: {proc.stderr.strip()}")
        samples.append(elapsed)
    return statistics.median(samples), min(samples)


def main() -> int:
    parser = argparse.ArgumentParser()
    parser.add_argument("--pycp", default="build/pycp")
    parser.add_argument("--runs", type=int, default=5)
    parser.add_argument("fixtures", nargs="*", default=FIXTURES)
    args = parser.parse_args()

    root = Path(__file__).resolve().parents[2]
    pycp = (root / args.pycp).resolve()
    if not pycp.exists():
        print(f"pycp executable not found: {pycp}", file=sys.stderr)
        return 1

    print(f"pycp: {pycp}  runs: {args.runs}")
    print(f"{'fixture':<16}{'median_ms':>12}{'min_ms':>12}")
    for name in args.fixtures:
        fixture = root / "tests" / "benchmarks" / "fixtures" / f"{name}.pycp"
        if not fixture.exists():
            print(f"missing fixture: {fixture}", file=sys.stderr)
            return 1
        median_ms, min_ms = run_one(pycp, fixture, args.runs)
        print(f"{name:<16}{median_ms:>12.2f}{min_ms:>12.2f}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
