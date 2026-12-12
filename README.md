# Sub-Microsecond C++20 Low-Latency Order Matching Engine

[![C++20 Low-Latency & Sanitizer CI](https://github.com/sreenithadamayapally83/low-latency-matching-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/sreenithadamayapally83/low-latency-matching-engine/actions/workflows/ci.yml)
![Language](https://img.shields.io/badge/C%2B%2B-20-blue)
![Platform](https://img.shields.io/badge/Platform-Windows%20(Win32)%20%7C%20Linux%20(POSIX)-lightgrey)
![License](https://img.shields.io/badge/License-MIT-green)

A deterministic, lock-free **Limit Order Book and Order Matching Engine** built in modern C++20, engineered with **zero-allocation arena memory pooling**, **cache-line-aligned SPSC lock-free ring buffers**, **intrusive doubly-linked price levels**, and **cross-platform hardware CPU core pinning** (`Win32` & `POSIX`).

---

## System Architecture

```text
+-------------------------------------------------------------------------+
|                  Producer / Market Gateway Thread (Core 0)              |
|   - Emplaces 64B cache-aligned Order structs via SPSCQueue::emplace()   |
+------------------------------------+------------------------------------+
                                     |  Lock-Free Atomic Ring Buffer
                                     |  (alignas(64), acquire/release)
                                     v
+-------------------------------------------------------------------------+
|               Core Matching Engine Thread (Pinned to Core 1)            |
|   - Busy-spins with x86 PAUSE (_mm_pause) to avoid OS context switches  |
+------------------------------------+------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|               O(1) Price-Time Priority OrderBook<MaxOrders>             |
|   - Direct-Indexed Price Arrays + Intrusive Doubly-Linked FIFO Queues   |
|   - Direct order_index_[order_id] Table -> O(1) cancel_order(id)        |
+------------------------------------+------------------------------------+
                                     |
                                     v
+-------------------------------------------------------------------------+
|                 FixedArena<MaxOrders> Pre-Allocated Pool                |
|   - O(1) free-list allocate() / deallocate() with zero runtime heap     |
+-------------------------------------------------------------------------+

## Head-to-Head Benchmark Results (1,000,000 Orders)

Benchmarked back-to-back on identical 1,000,000-order workloads (`Release -O3`, Windows x86_64):

| Engine Architecture | Throughput (ord/s) | Mean (ns) | P50 (ns) | P90 (ns) | P99 (ns) | P99.9 (ns) | Matched Trades |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| **std::mutex + std::map (Heap)** | 2,215,184 | 203.72 | 200 | 200 | 500 | 1,900 | 450,000 |
| **Lock-Free SPSC + FixedArena** | **7,050,714** | **76.73** | **100** | **100** | **100** | **600** | **450,000** |

- **3.18x Higher Throughput:** Sustains **7.05M orders/sec** vs. **2.22M orders/sec** by eliminating mutex contention and heap node allocations.
- **5x Lower P99 Latency:** Compresses 99th-percentile matching latency from **500 ns** down to **100 ns** (P99.9 from **1,900 ns** to **600 ns**).
- **100% Deterministic Execution:** Both engines execute the exact same **450,000 matched trades**.

---

## Build, Test & Sanitizer Verification

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build
ctest --test-dir build --output-on-failure
./build/matching_engine
```

### Automated CI Matrix (`.github/workflows/ci.yml`)
1. **Windows Native (`windows-latest`):** Win32 `SetThreadAffinityMask` + 14 GoogleTests.
2. **Linux ThreadSanitizer (`-fsanitize=thread`):** Verifies acquire/release ordering across the 200K-message concurrent `SPSCQueue` stress test.
3. **Linux ASan + UBSan (`-fsanitize=address,undefined`):** Verifies zero out-of-bounds price indexing or memory leaks.

## Bugs Found & Fixed During Verification

1. **Cross-Platform CPU Pinning PAL (`ThreadUtils.hpp`):** Replaced Linux-only `pthread_setaffinity_np` with `#ifdef _WIN32` (`SetThreadAffinityMask`) / `#else` (`pthread_setaffinity_np`).
2. **Arena Slot Leak on Unfilled Market Orders (`OrderBook.hpp`):** Returned unfilled `OrderType::MARKET` remainders to `FixedArena` via `free_order()`.
3. **Out-of-Bounds Price Indexing & O(1) Cancellation (`OrderBook.hpp`):** Added price/qty bounds guards and direct-indexed `order_index_` + intrusive list `cancel_order()`.
4. **Acquire/Release Synchronization Barrier (`main.cpp`):** Upgraded consumer `start_flag.load` to `memory_order_acquire`.

## Scope & Current Limitations
- Single-instrument order book with integer tick levels `[1, MaxPriceLevels - 1]` and a 1:1 SPSC gateway-to-engine thread topology.

## License
Released under the [MIT License](LICENSE).
