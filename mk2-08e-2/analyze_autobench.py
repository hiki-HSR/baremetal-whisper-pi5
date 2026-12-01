#!/usr/bin/env python3
"""Summarize one complete MK2-08E-2 hardware run without combining boot sessions."""
import argparse
import csv
import math
import statistics
import sys
from pathlib import Path

ORDER = (1, 2, 4, 2, 4, 1, 4, 1, 2)
HEADER = ("run_id", "sequence", "cores", "load_ms", "whisper_full_ms",
          "encoder_ms", "decoder_ms", "rtf", "text_match", "status")


def summarize(path, run_id, audio_seconds):
    if not math.isfinite(audio_seconds) or audio_seconds <= 0:
        raise ValueError("audio duration must be positive")
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        if tuple(reader.fieldnames or ()) != HEADER:
            raise ValueError("unexpected CSV schema")
        rows = [row for row in reader if row["run_id"] == str(run_id)]
    if len(rows) != len(ORDER):
        raise ValueError("selected run must contain exactly nine rows")

    groups = {1: [], 2: [], 4: []}
    load_times = set()
    for sequence, (row, expected_cores) in enumerate(zip(rows, ORDER), 1):
        if (None in row or row["sequence"] != str(sequence)
                or row["cores"] != str(expected_cores)
                or row["text_match"] != "1" or row["status"] != "ok"):
            raise ValueError(f"failed or unexpected row at sequence {sequence}")
        keys = ("load_ms", "whisper_full_ms", "encoder_ms", "decoder_ms", "rtf")
        load, duration, encoder, decoder, rtf = (float(row[key]) for key in keys)
        if (not all(math.isfinite(value) and value >= 0
                    for value in (load, duration, encoder, decoder, rtf))
                or duration == 0 or abs(rtf - duration / (1000 * audio_seconds)) > 0.000001):
            raise ValueError(f"invalid timings or RTF at sequence {sequence}")
        load_times.add(load)
        groups[expected_cores].append((duration, encoder, decoder, rtf))
    if len(load_times) != 1:
        raise ValueError("inconsistent boot-level model loading time")

    baseline = statistics.mean(row[0] for row in groups[1])
    for cores, entries in groups.items():
        elapsed, encoder, decoder, rtf = zip(*entries)
        mean = statistics.mean(elapsed)
        yield dict(run_id=run_id, cores=cores, n=len(entries),
                   load_ms=f"{next(iter(load_times)):.3f}", mean_ms=f"{mean:.3f}",
                   min_ms=f"{min(elapsed):.3f}", max_ms=f"{max(elapsed):.3f}",
                   sample_sd_ms=f"{statistics.stdev(elapsed):.3f}",
                   encoder_mean_ms=f"{statistics.mean(encoder):.3f}",
                   decoder_mean_ms=f"{statistics.mean(decoder):.3f}",
                   rtf_mean=f"{statistics.mean(rtf):.6f}",
                   speedup=f"{baseline / mean:.3f}",
                   reduction_pct=f"{(1 - mean / baseline) * 100:.2f}",
                   matched=len(entries))


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("csv", type=Path)
    parser.add_argument("--run-id", type=int, required=True)
    parser.add_argument("--audio-seconds", type=float, default=5.0)
    args = parser.parse_args()
    try:
        rows = list(summarize(args.csv, args.run_id, args.audio_seconds))
    except (OSError, TypeError, ValueError, csv.Error) as error:
        parser.exit(1, f"{error}\n")
    writer = csv.DictWriter(sys.stdout, fieldnames=list(rows[0]))
    writer.writeheader()
    writer.writerows(rows)


if __name__ == "__main__":
    main()
