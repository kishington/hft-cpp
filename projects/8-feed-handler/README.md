# UDP feed handler

This project receives a small fixed-width market-data message over IPv4 UDP,
validates the frame and message, and tracks sequence gaps, duplicates, and
out-of-order updates. The kernel-socket path is the default and can run on the
current mobile/Linux environment. A DPDK poll-mode receiver is an optional
target.

## Message format

The example wire format is 36 bytes, network byte order:

| Offset | Width | Field |
|---:|---:|---|
| 0 | 4 | `MDP1` magic |
| 4 | 1 | version (`1`) |
| 5 | 1 | type (`1` quote, `2` trade) |
| 6 | 2 | reserved; must be zero |
| 8 | 4 | sequence number |
| 12 | 4 | instrument identifier |
| 16 | 8 | signed price in integer ticks |
| 24 | 4 | quantity |
| 28 | 8 | source timestamp in nanoseconds |

This is a laboratory protocol, not an exchange protocol. The timestamp is
included to measure same-host loopback delay; it does not represent exchange
time or synchronized NIC hardware timestamps.

## Build, tests, and run

The root CMake build includes the socket receiver, parser tests, and benchmark:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --target feed_handler test_feed_handler bench_feed_handler
ctest --test-dir build -R feed_handler_tests --output-on-failure
```

Listen on a UDP port, optionally joining an IPv4 multicast group on a selected
interface:

```sh
./build/projects/8-feed-handler/feed_handler 9000
./build/projects/8-feed-handler/feed_handler 9000 239.10.20.30 192.0.2.10
```

The receiver uses RAII for its socket, `poll` for bounded waits, and `recvmsg`
to detect truncated datagrams. Parsing uses spans and fixed-width fields; the
steady-state receive path does not allocate. It currently supports IPv4 UDP;
the DPDK frame parser supports Ethernet II and up to two VLAN tags, rejects
fragmented IPv4, and does not validate checksums. Exchange-specific sequence
recovery, gap retransmission, IPv6, and multicast source filtering are not
implemented.

## Loopback benchmark

```sh
./build/projects/8-feed-handler/bench_feed_handler 100000
```

The harness sends UDP datagrams from one thread to a loopback receiver in
another. It reports successful sends, received and decoded messages, sequence
loss, throughput, and p50/p99/p99.9/max sender-to-receiver latency. The latency
timestamp is captured immediately before encoding the message and calling
`sendto`; the endpoint is after receive and message decode, using `steady_clock`
from the same process. This includes message encoding, socket submission, the
kernel loopback path, scheduling, receive, and decode. The 4 MiB socket receive
buffer request is reported as the value accepted by the kernel. `HFT_BENCH_CPUS`
can pin the sender and receiver threads; affinity does not reserve cores.

This measures the local kernel UDP path, syscalls, loopback scheduling, parsing,
and harness timestamping. It excludes a physical NIC, wire latency, exchange
protocol complexity, and production packet rates. Datagram loss is reported;
it is not silently counted as delivered throughput. These results should not
be compared directly with vendor or industry figures measured on dedicated
hardware using different feeds and timestamp boundaries.

## Optional DPDK receiver

The DPDK target is disabled by default and requires the DPDK development package
and `pkg-config`:

```sh
cmake -S . -B build-dpdk -DCMAKE_BUILD_TYPE=Release \
  -DHFT_CPP_BUILD_DPDK_FEED_HANDLER=ON
cmake --build build-dpdk --target dpdk_feed_handler
```

Pass EAL arguments to select a lcore and a configured Ethernet port, for
example `sudo ./build-dpdk/projects/8-feed-handler/dpdk_feed_handler -l 2 -a
0000:03:00.0`. The program polls RX bursts, obtains packet buffers from a DPDK
mempool, extracts IPv4 UDP payloads, and reuses the same message decoder and
sequence tracker.

CI compiles this optional target against Ubuntu's DPDK package. It does not run
the receiver: meaningful runtime testing needs a supported NIC/PMD, deliberate
VFIO/IOMMU and hugepage setup, and documented CPU/NUMA placement. Do not bind or
reassign a host NIC without explicit provisioning. DPDK's busy-poll path will
consume a core continuously. No kernel-bypass performance result is claimed.

## Design and measurement notes

- The kernel UDP path is the portable baseline: normal socket semantics and
  networking tools remain available, with syscall and kernel-stack costs.
- DPDK is isolated behind an opt-in CMake option so the default build has no
  DPDK dependency. Its poll-mode API offers control over packet processing but
  moves device, memory, and CPU ownership into the application.
- The parser avoids unaligned structure casts and dynamic allocation. Integer
  byte reads make wire endianness explicit and keep malformed lengths bounded.
- Sequence tracking uses unsigned 32-bit modular distance. Forward gaps are
  counted; old packets do not move the expected sequence backwards.

Follow-up: replay a documented market-data distribution into the parser and
order book, then test the DPDK receiver on a provisioned NIC and compare both
paths with identical packets and timestamp boundaries.
