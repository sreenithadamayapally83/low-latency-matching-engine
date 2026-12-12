# Low-Latency Lock-Free Order Matching Engine

[![C++20 Low-Latency & Sanitizer CI](https://github.com/sreenithadamayapally83/low-latency-matching-engine/actions/workflows/ci.yml/badge.svg)](https://github.com/sreenithadamayapally83/low-latency-matching-engine/actions/workflows/ci.yml)
![Language](https://img.shields.io/badge/C%2B%2B-20-00599C?logo=cplusplus)
![Platform](https://img.shields.io/badge/Platform-Win32%20%7C%20Linux%20POSIX-lightgrey)
![Throughput](https://img.shields.io/badge/Throughput-7.05M%20orders%2Fsec-brightgreen)

A deterministic **C++20 Limit Order Book & Matching Engine** engineered to eliminate heap allocation, kernel lock contention, and cache-line false sharing on the critical execution path.

---

## System Architecture

```mermaid
flowchart LR
    subgraph Producer["Producer Thread (Core 0)"]
        IN["Order Ingress<br/>NEW / CANCEL"]
    end
    subgraph IPC["Cache-Line Isolated IPC (alignas 64)"]
        SPSC["Lock-Free SPSC Ring Buffer<br/>acquire / release atomics"]
    end
    subgraph Consumer["Matching Engine Thread (Core 1)"]
        ARENA["FixedArena&lt;MaxOrders&gt;<br/>O(1) Pre-Allocated Pool"]
        LOB["Limit Order Book<br/>Direct Price Array + Intrusive FIFO"]
        IDX["order_index_[id]<br/>O(1) Direct Cancellation"]
        ARENA <--> LOB
        IDX <--> LOB
    end
    IN -->|"Zero-Copy Push"| SPSC
    SPSC -->|"Single-Consumer Pop"| LOB
    style Producer fill:#1e293b,stroke:#38bdf8,color:#f8fafc
    style IPC fill:#0f172a,stroke:#22c55e,color:#f8fafc
    style Consumer fill:#1e293b,stroke:#a855f7,color:#f8fafc
```

---

## Head-to-Head Benchmark Results (1,000,000 Orders)

Benchmarked back-to-back on identical 1,000,000-order workloads (`Release -O3`, Windows x86_64):

| Engine Architecture | Throughput (ord/s) | Mean (ns) | P50 (ns) | P90 (ns) | P99 (ns) | P99.9 (ns) | Max (ns) |
| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |
| `std::mutex` + `std::map` (Heap) | 2,215,184 | 203.72 | 200 | 200 | 500 | 1,900 | 450,000 |
| **Lock-Free SPSC + FixedArena** | **7,050,714** | **76.73** | **100** | **100** | **100** | **600** | **213,900** |

- **3.18x Higher Throughput:** Sustains **7.05M orders/sec** vs. **2.22M orders/sec** by eliminating mutex context switches and heap allocation.
- **5x Lower P99 Latency:** Compresses 99th-percentile matching latency from **500 ns** down to **100 ns**.
- **100% Deterministic Execution:** Both engines execute the exact same **450,000 matched trades**.

---

## Build, Test & Sanitizer Verification

```bash
cmake -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build -C Release --output-on-failure
./build/matching_engine
```
