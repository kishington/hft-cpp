#!/usr/bin/env python3
"""Run native benchmarks in every requested, available placement mode."""

from __future__ import annotations

import argparse
import os
from pathlib import Path
import shutil
import subprocess
import sys


ROOT = Path(__file__).resolve().parents[1]
BENCHMARKS = {
    "ringbuffer": ("projects/2-waitfree-ringbuffer/bench_ringbuffer", 2),
    "message_queue": ("projects/3-lockfree-message-queue/bench_queue", 4),
    "udp_feed_handler": ("projects/8-feed-handler/bench_feed_handler", 2),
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


def cpu_capacity(cpu: int) -> int:
    path = Path(f"/sys/devices/system/cpu/cpu{cpu}/cpu_capacity")
    try:
        return int(path.read_text())
    except (OSError, ValueError):
        return 0


def prioritize_cpus(cpus: set[int]) -> list[int]:
    return sorted(cpus, key=lambda cpu: (-cpu_capacity(cpu), cpu))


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

    return prioritize_cpus(set(selected))


def pinned_selection(cpus: set[int], workers: int) -> tuple[list[int], str | None]:
    physical = one_cpu_per_core(cpus)
    if len(physical) >= workers:
        return physical[:workers], None
    logical = prioritize_cpus(cpus)
    if len(logical) >= workers:
        return logical[:workers], (
            f"only {len(physical)} distinct physical cores; using {workers} "
            "distinct logical CPUs, which may share cores"
        )
    return [], (
        f"need {workers} allowed logical CPUs; found {len(logical)} "
        f"across {len(physical)} physical cores"
    )


def isolated_cpus() -> set[int]:
    """Read Linux's isolated CPU list; this does not verify IRQ isolation."""
    path = Path("/sys/devices/system/cpu/isolated")
    try:
        value = path.read_text().strip()
        return parse_cpu_list(value) if value else set()
    except (OSError, ValueError):
        return set()


def numa_nodes(allowed: set[int]) -> dict[int, set[int]]:
    root = Path("/sys/devices/system/node")
    try:
        node_ids = parse_cpu_list((root / "online").read_text())
    except (OSError, ValueError):
        return {}
    nodes: dict[int, set[int]] = {}
    for node in sorted(node_ids):
        try:
            cpus = parse_cpu_list((root / f"node{node}" / "cpulist").read_text())
        except (OSError, ValueError):
            continue
        nodes[node] = cpus & allowed
    return nodes


def run_benchmark(name: str, executable: Path, workers: int,
                  placement: str, cpus: list[int] | None,
                  messages: int, launcher: list[str] | None = None) -> bool:
    if not executable.is_file():
        print(f"ERROR {name}: {executable} is missing; build the benchmark targets first")
        return False

    environment = os.environ.copy()
    environment.pop("HFT_BENCH_CPUS", None)
    if cpus is not None:
        environment["HFT_BENCH_CPUS"] = ",".join(map(str, cpus[:workers]))

    print(f"\n=== {name}: {placement}; workers={workers}; CPUs={cpus[:workers] if cpus else 'scheduler'} ===",
          flush=True)
    command = [*(launcher or []), str(executable), str(messages)]
    result = subprocess.run(command, cwd=ROOT, env=environment, check=False)
    return result.returncode == 0


def run_numa_modes(name: str, executable: Path, workers: int,
                   nodes: dict[int, set[int]], messages: int) -> list[bool]:
    numactl = shutil.which("numactl")
    if not numactl:
        print(f"SKIP {name} NUMA: numactl is unavailable")
        return []
    usable_nodes = {node: cpus for node, cpus in nodes.items() if cpus}
    if len(usable_nodes) < 2:
        print(f"SKIP {name} NUMA: fewer than two online NUMA nodes have allowed CPUs")
        return []

    results = []
    for cpu_node, node_cpus in usable_nodes.items():
        cpus, limitation = pinned_selection(node_cpus, workers)
        if not cpus:
            print(f"SKIP {name} NUMA node {cpu_node}: {limitation}")
            continue
        if limitation:
            print(f"NUMA node {cpu_node}: {limitation}")
        for memory_node in usable_nodes:
            placement = (
                f"NUMA CPU node {cpu_node}, memory node {memory_node}"
                + (" (remote memory)" if cpu_node != memory_node else " (local memory)")
            )
            launcher = [numactl, f"--cpunodebind={cpu_node}",
                        f"--membind={memory_node}"]
            probe = subprocess.run([*launcher, "true"], cwd=ROOT,
                                   capture_output=True, text=True, check=False)
            if probe.returncode != 0:
                detail = probe.stderr.strip().splitlines()
                reason = detail[-1] if detail else "NUMA binding was rejected"
                print(f"SKIP {name} {placement}: {reason}")
                continue
            results.append(run_benchmark(name, executable, workers, placement,
                                         cpus, messages, launcher))
    return results


def main() -> int:
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--messages", type=int, default=100_000,
                        help="messages per producer / ring iteration count")
    parser.add_argument("--build-dir", default="build",
                        help="CMake build directory (default: build)")
    parser.add_argument("--modes", default="all",
                        help="comma-separated subset of baseline,pinned,isolated,numa,kernel-bypass (default: all)")
    args = parser.parse_args()
    if args.messages <= 0:
        parser.error("--messages must be positive")
    supported_modes = {"baseline", "pinned", "isolated", "numa", "kernel-bypass"}
    modes = supported_modes if args.modes == "all" else set(args.modes.split(","))
    if not modes or not modes <= supported_modes:
        parser.error("--modes must be all or a subset of baseline,pinned,isolated,numa,kernel-bypass")

    allowed = allowed_cpus()
    physical = one_cpu_per_core(allowed)
    isolated = one_cpu_per_core(allowed & isolated_cpus())
    nodes = numa_nodes(allowed)
    print(f"Allowed logical CPUs: {sorted(allowed) if allowed else 'unavailable'}")
    print(f"Distinct allowed cores detected: {physical or 'unavailable'}")
    print(f"NUMA nodes and allowed CPUs: {nodes or 'unavailable'}")
    print("Isolation means the kernel reports CPUs in /sys/devices/system/cpu/isolated; "
          "IRQ and hypervisor isolation are not verified.")

    results: list[bool] = []
    for name, (relative_path, workers) in BENCHMARKS.items():
        executable = ROOT / args.build_dir / relative_path
        if "baseline" in modes:
            results.append(run_benchmark(name, executable, workers, "unpinned baseline",
                                         None, args.messages))
        if "pinned" in modes:
            cpus, limitation = pinned_selection(allowed, workers)
            if not cpus:
                print(f"SKIP {name} pinned: {limitation}")
            else:
                if limitation:
                    print(f"{name} pinned: {limitation}")
                results.append(run_benchmark(name, executable, workers, "thread affinity",
                                             cpus, args.messages))
        if "isolated" in modes:
            if len(isolated) < workers:
                print(f"SKIP {name}: need {workers} allowed kernel-isolated CPUs; "
                      f"found {len(isolated)}")
            else:
                results.append(run_benchmark(name, executable, workers,
                                             "kernel-isolated CPU affinity", isolated,
                                             args.messages))
        if "numa" in modes:
            results.extend(run_numa_modes(name, executable, workers, nodes,
                                          args.messages))

    if "kernel-bypass" in modes:
        print("SKIP kernel-bypass: the optional DPDK target is not run by the generic suite; "
              "it requires an explicitly provisioned NIC and device ownership")

    return 0 if all(results) else 1


if __name__ == "__main__":
    sys.exit(main())
