#!/usr/bin/env python3
"""검증된 MK2-08E 성능 캡처만 집계한다."""

import argparse
import csv
import hashlib
import re
import statistics
from collections import Counter
from pathlib import Path

MODES = (1, 2, 4)
METRICS = ("model_ms", "inference_ms", "encoder_ms", "decoder_ms", "rtf")
INDEX_FIELDS = ("run_id", "expected_cores", "boot_csv", "output_txt")
BOOT_FIELDS = (
    "profile", "cores", "model_us", "inference_us", "encoder_us",
    "decoder_us", "audio_samples", "text_equal",
)


def sha256(path):
    digest = hashlib.sha256()
    with path.open("rb") as stream:
        for block in iter(lambda: stream.read(1024 * 1024), b""):
            digest.update(block)
    return digest.hexdigest()


def read_csv(path, fields):
    with path.open(encoding="utf-8-sig", newline="") as stream:
        reader = csv.DictReader(stream)
        if tuple(reader.fieldnames or ()) != fields:
            raise ValueError(f"{path}: CSV 헤더 불일치")
        rows = list(reader)
        if any(None in row or any(value is None for value in row.values()) for row in rows):
            raise ValueError(f"{path}: 잘못된 필드 수")
        return rows


def image_metadata(path, image_hash):
    entries = path.read_text(encoding="utf-8").splitlines()
    if len(entries) != 5 or entries[0] != "profile=0":
        raise ValueError("성능 이미지의 manifest.txt가 필요합니다")
    if not re.fullmatch(r"[\d.]+", entries[1]):
        raise ValueError("manifest 컴파일러 버전이 유효하지 않습니다")
    options = {}
    for entry in entries[2:4]:
        key, separator, value = entry.partition("=")
        if not separator or not value:
            raise ValueError("manifest 빌드 설정이 유효하지 않습니다")
        options[key] = value
    if set(options) != {"ggml_and_whisper_flags", "circle_target"}:
        raise ValueError("manifest에 필수 빌드 옵션이 없습니다")
    if not entries[4].startswith(f"{image_hash}  "):
        raise ValueError("성능 이미지 SHA-256이 manifest와 다릅니다")
    return {
        "image_sha256": image_hash,
        "compiler": f"aarch64-none-elf-g++ {entries[1]}",
        "compile_flags": options["ggml_and_whisper_flags"],
        "circle_target": options["circle_target"],
    }


def verified_runs(args):
    pcm_size = args.pcm.stat().st_size
    if pcm_size % 2 or not 32000 <= pcm_size <= 320000:
        raise ValueError("PCM은 기존 테스트 범위의 16 kHz S16LE mono여야 합니다")
    if args.reference.stat().st_size != 67:
        raise ValueError("검증된 67바이트 결과 파일이 필요합니다")
    reference_hash = sha256(args.reference)
    metadata = image_metadata(args.manifest, sha256(args.image))
    metadata.update(model_sha256=sha256(args.model), pcm_sha256=sha256(args.pcm),
                    result_sha256=reference_hash)
    root = args.runs.resolve().parent
    used_ids, used_csv, used_output = set(), set(), set()
    counts = Counter()
    result = []
    for row in read_csv(args.runs, INDEX_FIELDS):
        run_id = row["run_id"].strip()
        cores = int(row["expected_cores"])
        capture = (root / row["boot_csv"]).resolve()
        output = (root / row["output_txt"]).resolve()
        if not run_id or run_id in used_ids or capture in used_csv or output in used_output:
            raise ValueError(f"{run_id}: ID 또는 캡처 경로 재사용")
        if cores not in MODES:
            raise ValueError(f"{run_id}: 허용 코어 수는 1, 2, 4입니다")
        rows = read_csv(capture, BOOT_FIELDS)
        if len(rows) != 1:
            raise ValueError(f"{run_id}: 부팅당 측정 행 하나가 필요합니다")
        boot = rows[0]
        if boot["profile"] != "performance" or int(boot["cores"]) != cores:
            raise ValueError(f"{run_id}: 성능 프로필 또는 코어 수 불일치")
        if boot["text_equal"] != "1" or sha256(output) != reference_hash:
            raise ValueError(f"{run_id}: 인식 결과 불일치")
        samples = int(boot["audio_samples"])
        if samples != pcm_size // 2:
            raise ValueError(f"{run_id}: PCM 샘플 수 불일치")
        durations = [int(boot[f"{name}_us"]) for name in ("model", "inference", "encoder", "decoder")]
        if min(durations[:3]) <= 0 or durations[3] < 0:
            raise ValueError(f"{run_id}: 측정 시간 범위 오류")
        metrics = dict(zip(METRICS, [value / 1000 for value in durations]
                           + [durations[1] * 16000 / (samples * 1000000)]))
        result.append(dict(run_id=run_id, cores=cores, audio_samples=samples, text_equal=1,
                           **metadata, **metrics))
        used_ids.add(run_id)
        used_csv.add(capture)
        used_output.add(output)
        counts[cores] += 1
    if any(counts[cores] < 3 for cores in MODES):
        raise ValueError("1·2·4코어 각각 최소 3회의 유효한 성능 측정이 필요합니다")
    return result


def summaries(runs):
    for metric in METRICS:
        groups = {cores: [row[metric] for row in runs if row["cores"] == cores]
                  for cores in MODES}
        reference = statistics.mean(groups[1])
        for cores, values in groups.items():
            mean = statistics.mean(values)
            yield dict(metric=metric, cores=cores, n=len(values), mean=f"{mean:.6f}",
                       minimum=f"{min(values):.6f}", maximum=f"{max(values):.6f}",
                       sample_stddev=f"{statistics.stdev(values):.6f}",
                       speedup_vs_1core=f"{reference / mean:.6f}" if mean and reference else "")


def write_csv(path, rows):
    rows = list(rows)
    with path.open("x", encoding="utf-8", newline="") as stream:
        writer = csv.DictWriter(stream, fieldnames=list(rows[0]))
        writer.writeheader()
        writer.writerows(rows)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    for name in ("runs", "model", "pcm", "reference", "image", "manifest"):
        parser.add_argument(f"--{name}", type=Path, required=True)
    parser.add_argument("--output-dir", type=Path, required=True)
    args = parser.parse_args()
    try:
        runs = verified_runs(args)
        args.output_dir.mkdir(parents=True, exist_ok=False)
        write_csv(args.output_dir / "verified-runs.csv", runs)
        write_csv(args.output_dir / "summary.csv", summaries(runs))
    except (OSError, ValueError, csv.Error) as error:
        parser.exit(1, f"집계 중단: {error}\n")
    print(args.output_dir / "summary.csv")


if __name__ == "__main__":
    main()
