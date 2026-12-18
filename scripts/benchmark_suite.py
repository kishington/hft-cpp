#!/usr/bin/env python3
"""Run native queue benchmarks in every requested, available placement mode."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
BENCHMARKS = {
    "ringbuffer": ("projects/2-waitfree-ringbuffer/bench_ringbuffer", 2),
    "message_queue": ("projects/3-lockfree-message-queue/bench_queue", 4),
}


def parse_cpu_list(value: str) -> set[int]:
    cpus: set[int] = set()
    for item in value.strip().split(","):
        if not item:
            continue
        if "-" in item:
            first, last = (int(part) for part in item.split("-", maxsplit=1))
            if last < first:
                raise ValueError(f"invalid CPU range: {item}")
            cpus.update(range(first, last + 1))
        else:
            cpus.add(int(item))
    return cpus


def allowed_cpus() -> set[int]:
    if not hasattr(os, "sched_getaffinity"):
        return set()
    try:
        return set(os.sched_getaffinity(0))
    except OSError:
        return set()


def one_cpu_per_core(cpus: set[int]) -> list[int]:
    """Prefer one CPU per core, ranking heterogeneous cores by capacity."""
    selected: list[int] = []
    seen_siblings: set[frozenset[int]] = set()
    for cpu in sorted(cpus):
        topology = Path(f"/sys/devices/system/cpu/cpu{cpu}/topology/thread_siblings_list")
        try:
            siblings = frozenset(parse_cpu_list(topology.read_text()))
        except (OSError, ValueError):
            siblings = frozenset({cpu})
        if siblings not in seen_siblings:
            selected.append(cpu)
            seen_siblings.add(siblings)

    def capacity(cpu: int) -> int:
        path = Path(f"/sys/devices/system/cpu/cpu{cpu}/cpu_capacity")
        try:
            return int(path.read_text())
        except (OSError, ValueError):
            return 0

    return sorted(selected, key=lambda cpu: (-capacity(cpu), cpu))


def isolated_cpus() -> set[int]:
    """Read Linux's isolated CPU list; this does not verify IRQ isolation."""
    path = Path("/sys/devices/system/cpu/isolated")
    try:
        value = path.read_text().strip()
        return parse_cpu_list(value) if value else set()
    except (OSError, ValueError):
        return set()


def run_benchmark(name: str, executable: Path, workers: int,
                  placement: str, cpus: list[int] | None,
                  messages: int) -> bool:
    if not executable.is_file():
        print(f"ERROR {name}: {executable} is missing; build the benchmark targets first")
        return False

    environment = os.environ.copy()
    environment.pop("HFT_BENCH_CPUS", None)
    if cpus is not None:
        environment["HFT_BENCH_CPUS"] = ",".join(map(str, cpus[:workers]))

    print(f"\n=== {name}: {placement}; workers={workers}; CPUs={cpus[:workers] if cpus else 'scheduler'} ===",
          flush=True)
    result = subprocess.run([str(executable), str(messages)], cwd=ROOT,
                            env=environment, check=False)
    return result.returncode == 0


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--messages", type=int, default=100_000,
                        help="messages per producer / ring iteration count")
    parser.add_argument("--build-dir", default="build",
                        help="CMake build directory (default: build)")
    parser.add_argument("--modes", default="all",
                        help="comma-separated subset of baseline,pinned,isolated (default: all)")
    args = parser.parse_args()
    if args.messages <= 0:
        parser.error("--messages must be positive")
    supported_modes = {"baseline", "pinned", "isolated"}
    modes = supported_modes if args.modes == "all" else set(args.modes.split(","))
    if not modes or not modes <= supported_modes:
        parser.error("--modes must be all or a subset of baseline,pinned,isolated")

    allowed = allowed_cpus()
    physical = one_cpu_per_core(allowed)
    isolated = one_cpu_per_core(allowed & isolated_cpus())
    print(f"Allowed logical CPUs: {sorted(allowed) if allowed else 'unavailable'}")
    print(f"Distinct allowed cores detected: {physical or 'unavailable'}")
    print("Isolation means the kernel reports CPUs in /sys/devices/system/cpu/isolated; "
          "IRQ and hypervisor isolation are not verified.")

    results: list[bool] = []
    for name, (relative_path, workers) in BENCHMARKS.items():
        executable = ROOT / args.build_dir / relative_path
        if "baseline" in modes:
            results.append(run_benchmark(name, executable, workers, "unpinned baseline",
                                         None, args.messages))
        if "pinned" in modes:
            if len(physical) < workers:
                print(f"SKIP {name}: need {workers} distinct allowed cores for pinned mode; "
                      f"found {len(physical)}")
            else:
                results.append(run_benchmark(name, executable, workers, "thread affinity",
                                             physical, args.messages))
        if "isolated" in modes:
            if len(isolated) < workers:
                print(f"SKIP {name}: need {workers} allowed kernel-isolated CPUs; "
                      f"found {len(isolated)}")
            else:
                results.append(run_benchmark(name, executable, workers,
                                             "kernel-isolated CPU affinity", isolated,
                                             args.messages))

    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
