#!/usr/bin/env python3
"""Analyze returned performance/ snapshots; percentages are relative to ONE CPU.

QNX pidin CPU times are sampled, not exact. Never infer GPU load, dropped
frames or a cause of starvation from decode wall time or source FPS alone.
"""
import argparse
import json
import re
from pathlib import Path


def seconds(value):
    """Accept numeric CPU seconds or colon-separated elapsed CPU time."""
    value = value.strip()
    if not re.fullmatch(r'\d+(?::\d+){0,2}(?:\.\d+)?', value):
        raise ValueError('Unsupported pidin CPU time: ' + value)
    total = 0.0
    for part in value.split(':'):
        total = total * 60 + float(part)
    return total


def snapshot(folder, sample):
    before = int((folder/f'{sample}-before-ms.txt').read_text())
    after = int((folder/f'{sample}-after-ms.txt').read_text())
    if after < before:
        raise ValueError('Monotonic clock regression')
    processes = {}
    for line in (folder/f'{sample}-cpu.txt').read_text().splitlines():
        fields = [f.strip() for f in line.split('|')]
        if not fields[0].isdigit():
            continue  # header
        if len(fields) != 5:
            raise ValueError('Unexpected pidin row: ' + line)
        pid, name, start, user, system = fields
        key = (int(pid), name, start)
        if key in processes:
            raise ValueError('Repeated process row; refusing to double-count threads')
        processes[key] = seconds(user) + seconds(system)
    if not processes:
        raise ValueError('No process CPU counters')
    return (before+after)/2000, (after-before)/1000, processes


def analyze(folder):
    samples = [snapshot(folder, i) for i in range(5)]
    intervals = []
    for prev, cur in zip(samples, samples[1:]):
        elapsed = cur[0]-prev[0]
        if elapsed <= 0:
            raise ValueError('Nonpositive sample interval')
        rows = []
        for key in prev[2].keys() & cur[2].keys():
            delta = cur[2][key]-prev[2][key]
            if delta < 0:
                continue  # restarted/reused identity or invalid counter
            rows.append(dict(pid=key[0], name=key[1], cpu_percent_of_one_core=round(100*delta/elapsed, 2)))
        rows.sort(key=lambda r: r['cpu_percent_of_one_core'], reverse=True)
        intervals.append(dict(elapsed_seconds=elapsed, process_cpu=rows))
    return dict(cpu_basis='100% = one CPU; multicore processes may exceed 100%',
                gpu_utilization='UNAVAILABLE',
                caveats=['pidin times are sampled and may be rounded',
                         'Snapshot scans are sequential, not simultaneous',
                         'Missing/restarted processes are excluded; no total-system percentage inferred',
                         'Compare matching stock and enabled workloads before attributing overhead'],
                snapshot_scan_seconds=[s[1] for s in samples], intervals=intervals)


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument('folder', type=Path, help='Returned performance directory')
    args = parser.parse_args()
    try:
        result = analyze(args.folder)
    except (OSError, ValueError) as exc:
        raise SystemExit('Performance analysis incomplete: ' + str(exc))
    print(json.dumps(result, indent=2))


if __name__ == '__main__':
    main()
