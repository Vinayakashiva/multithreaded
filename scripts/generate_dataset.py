#!/usr/bin/env python3
"""
Configurable dataset generator for Multithreaded File Analyzer benchmarks and tests.

Generates nested directories containing small, medium, and large text files
(plus optional binary files) with predictable word, line, and pattern counts.
Refuses to overwrite an existing non-empty output directory unless --overwrite
is explicitly specified.
"""

import argparse
import math
import os
import random
import shutil
import sys
from pathlib import Path


DEFAULT_VOCAB = [
    "system", "thread", "buffer", "queue", "mutex", "atomic", "worker",
    "scanner", "stream", "packet", "memory", "cache", "kernel", "socket",
    "parser", "metric", "latency", "profile", "vector", "report"
]


def parse_args() -> argparse.Namespace:
    parser = argparse.ArgumentParser(
        description="Generate a reproducible test dataset for file_analyzer."
    )
    parser.add_argument(
        "--output",
        default="testdata",
        help="Target output directory (default: testdata)"
    )
    parser.add_argument(
        "--files",
        type=int,
        default=500,
        help="Number of files to generate (default: 500)"
    )
    parser.add_argument(
        "--size-mb",
        type=float,
        default=250.0,
        help="Approximate total dataset size in MiB (default: 250)"
    )
    parser.add_argument(
        "--dirs",
        type=int,
        default=10,
        help="Number of subdirectories to spread files across (default: 10)"
    )
    parser.add_argument(
        "--pattern",
        default="TODO",
        help="Search pattern to inject into selected files (default: TODO)"
    )
    parser.add_argument(
        "--pattern-rate",
        type=float,
        default=0.25,
        help="Fraction of text files containing the pattern (default: 0.25)"
    )
    parser.add_argument(
        "--binary-rate",
        type=float,
        default=0.05,
        help="Fraction of files generated as binary .bin files (default: 0.05)"
    )
    parser.add_argument(
        "--seed",
        type=int,
        default=42,
        help="Random seed for reproducible datasets (default: 42)"
    )
    parser.add_argument(
        "--overwrite",
        action="store_true",
        help="Explicitly allow overwriting an existing non-empty output directory"
    )
    return parser.parse_args()


def build_text_payload(
    target_bytes: int,
    words_per_line: int,
    rng: random.Random,
    pattern: str,
    inject_pattern: bool,
) -> tuple[bytes, int, int, int]:
    """
    Create deterministic text content of approximately target_bytes.
    Returns (data_bytes, word_count, line_count, pattern_count).
    """
    if target_bytes <= 0:
        return b"", 0, 0, 0

    base_lines = []
    # Build a reusable pool of 16 lines to avoid slow per-word Python loops for large files.
    for _ in range(16):
        words = [rng.choice(DEFAULT_VOCAB) for _ in range(words_per_line)]
        base_lines.append(" ".join(words) + "\n")

    chunks = []
    total_len = 0
    total_words = 0
    total_lines = 0
    pattern_count = 0

    if inject_pattern and pattern:
        pat_line = f"{pattern} check {rng.choice(DEFAULT_VOCAB)} {pattern}\n"
        pat_bytes = pat_line.encode("utf-8")
        chunks.append(pat_bytes)
        total_len += len(pat_bytes)
        total_words += 4
        total_lines += 1
        pattern_count += 2

    line_idx = 0
    while total_len < target_bytes:
        line = base_lines[line_idx & 15]
        line_bytes = line.encode("utf-8")
        chunks.append(line_bytes)
        total_len += len(line_bytes)
        total_words += words_per_line
        total_lines += 1
        line_idx += 1

    return b"".join(chunks), total_words, total_lines, pattern_count


def main() -> int:
    args = parse_args()

    if args.files <= 0:
        print("Error: --files must be > 0", file=sys.stderr)
        return 1
    if args.size_mb <= 0:
        print("Error: --size-mb must be > 0", file=sys.stderr)
        return 1
    if args.dirs <= 0:
        print("Error: --dirs must be > 0", file=sys.stderr)
        return 1

    out_dir = Path(args.output)
    if out_dir.exists():
        if not out_dir.is_dir():
            print(f"Error: '{out_dir}' exists and is not a directory.", file=sys.stderr)
            return 1
        if any(out_dir.iterdir()):
            if not args.overwrite:
                print(
                    f"Error: '{out_dir}' already exists and is not empty. "
                    "Pass --overwrite to replace it.",
                    file=sys.stderr,
                )
                return 1
            shutil.rmtree(out_dir)

    out_dir.mkdir(parents=True, exist_ok=True)
    rng = random.Random(args.seed)

    # Create nested directory structure (depth 1 and 2).
    subdirs = []
    for d in range(args.dirs):
        if d % 3 == 0:
            sub = out_dir / f"group_{d // 3}" / f"sub_{d}"
        else:
            sub = out_dir / f"dir_{d}"
        sub.mkdir(parents=True, exist_ok=True)
        subdirs.append(sub)

    total_target_bytes = int(args.size_mb * 1024 * 1024)

    # Distribute sizes across small (10%), medium (60%), and large (30%) buckets.
    weights = []
    for i in range(args.files):
        bucket = i % 10
        if bucket < 5:        # 50% small files
            weights.append(1.0)
        elif bucket < 9:      # 40% medium files
            weights.append(8.0)
        else:                 # 10% large files
            weights.append(40.0)

    weight_sum = sum(weights)
    text_exts = [".txt", ".log", ".md", ".cpp", ".py"]

    actual_bytes = 0
    total_text_files = 0
    total_binary_files = 0
    total_words = 0
    total_lines = 0
    total_patterns = 0

    for i in range(args.files):
        target_size = max(128, int(math.floor(total_target_bytes * (weights[i] / weight_sum))))
        target_dir = subdirs[i % len(subdirs)]
        is_binary = rng.random() < args.binary_rate

        if is_binary:
            file_path = target_dir / f"artifact_{i:04d}.bin"
            # Include NUL bytes so content probing also classifies as binary.
            pattern_unit = b"\x00\x01\x02\x03\x7f\xfeMFA_BIN\x00"
            repeats = max(1, target_size // len(pattern_unit))
            payload = (pattern_unit * repeats)[:target_size]
            file_path.write_bytes(payload)
            actual_bytes += len(payload)
            total_binary_files += 1
        else:
            ext = text_exts[i % len(text_exts)]
            file_path = target_dir / f"file_{i:04d}{ext}"
            inject = rng.random() < args.pattern_rate
            payload, words, lines, pat_cnt = build_text_payload(
                target_size, 12, rng, args.pattern, inject
            )
            file_path.write_bytes(payload)
            actual_bytes += len(payload)
            total_text_files += 1
            total_words += words
            total_lines += lines
            total_patterns += pat_cnt

    print("Dataset generation complete.")
    print(f"  Output directory:    {out_dir}")
    print(f"  Total files:         {args.files} (text={total_text_files}, binary={total_binary_files})")
    print(f"  Total bytes:         {actual_bytes} ({actual_bytes / (1024 * 1024):.2f} MiB)")
    print(f"  Expected words:      {total_words}")
    print(f"  Expected lines:      {total_lines}")
    print(f"  Pattern '{args.pattern}': {total_patterns} occurrences")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
