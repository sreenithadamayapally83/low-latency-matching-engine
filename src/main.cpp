#include <iostream>
#include <iomanip>
#include <vector>
#include <algorithm>
#include <chrono>
#include <thread>
#include <numeric>
#include <atomic>
#include <mutex>
#include <queue>
#include <map>
#include <deque>
#include <memory>

#include "Types.hpp"
#include "FixedArena.hpp"
#include "SPSCQueue.hpp"
#include "ThreadUtils.hpp"
#include "OrderBook.hpp"

struct BenchmarkStats {
    double total_sec{0.0};
    double throughput{0.0};
    double mean_ns{0.0};
    uint64_t p50_ns{0};
    uint64_t p90_ns{0};
    uint64_t p99_ns{0};
    uint64_t p999_ns{0};
    uint64_t trades{0};
};

BenchmarkStats compute_stats(std::vector<uint64_t>& latencies_ns, double total_sec, uint64_t trades) {
    const size_t n = latencies_ns.size();
    std::sort(latencies_ns.begin(), latencies_ns.end());
    uint64_t sum = std::accumulate(latencies_ns.begin(), latencies_ns.end(), 0ULL);

    BenchmarkStats s;
    s.total_sec = total_sec;
    s.throughput = static_cast<double>(n) / total_sec;
    s.mean_ns = static_cast<double>(sum) / static_cast<double>(n);
    s.p50_ns = latencies_ns[static_cast<size_t>(n * 0.50)];
    s.p90_ns = latencies_ns[static_cast<size_t>(n * 0.90)];
    s.p99_ns = latencies_ns[static_cast<size_t>(n * 0.99)];
    s.p999_ns = latencies_ns[static_cast<size_t>(n * 0.999)];
    s.trades = trades;
    return s;
}

// Baseline implementation: std::mutex queue + std::map<uint32_t, std::deque<std::unique_ptr<Order>>>
BenchmarkStats run_mutex_map_baseline(const std::vector<Order>& test_orders) {
    const size_t num_orders = test_orders.size();
    std::mutex mtx;
    std::queue<Order> q;
    std::atomic<bool> start_flag{false};

    std::map<uint32_t, std::deque<std::unique_ptr<Order>>, std::greater<uint32_t>> bids;
    std::map<uint32_t, std::deque<std::unique_ptr<Order>>> asks;
    uint64_t trade_count = 0;

    std::vector<uint64_t> latencies_ns;
    latencies_ns.reserve(num_orders);

    std::thread consumer([&]() {
        while (!start_flag.load(std::memory_order_acquire)) {
            std::this_thread::yield();
        }
        size_t processed = 0;
        while (processed < num_orders) {
            Order ord;
            bool has_order = false;
            {
                std::lock_guard<std::mutex> lock(mtx);
                if (!q.empty()) {
                    ord = q.front();
                    q.pop();
                    has_order = true;
                }
            }
            if (!has_order) {
                std::this_thread::yield();
                continue;
            }

            auto t0 = std::chrono::steady_clock::now();
            auto node = std::make_unique<Order>(ord);

            if (node->side == Side::BUY) {
                while (node->qty > 0 && !asks.empty() && asks.begin()->first <= node->price) {
                    auto& dq = asks.begin()->second;
                    while (!dq.empty() && node->qty > 0) {
                        uint32_t m = std::min(node->qty, dq.front()->qty);
                        node->qty -= m;
                        dq.front()->qty -= m;
                        ++trade_count;
                        if (dq.front()->qty == 0) dq.pop_front();
                    }
                    if (dq.empty()) asks.erase(asks.begin());
                }
                if (node->qty > 0) bids[node->price].push_back(std::move(node));
            } else {
                while (node->qty > 0 && !bids.empty() && bids.begin()->first >= node->price) {
                    auto& dq = bids.begin()->second;
                    while (!dq.empty() && node->qty > 0) {
                        uint32_t m = std::min(node->qty, dq.front()->qty);
                        node->qty -= m;
                        dq.front()->qty -= m;
                        ++trade_count;
                        if (dq.front()->qty == 0) dq.pop_front();
                    }
                    if (dq.empty()) bids.erase(bids.begin());
                }
                if (node->qty > 0) asks[node->price].push_back(std::move(node));
            }

            auto t1 = std::chrono::steady_clock::now();
            latencies_ns.push_back(
                std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()
            );
            ++processed;
        }
    });

    start_flag.store(true, std::memory_order_release);
    auto bench_start = std::chrono::steady_clock::now();

    for (size_t i = 0; i < num_orders; ++i) {
        std::lock_guard<std::mutex> lock(mtx);
        q.push(test_orders[i]);
    }

    consumer.join();
    auto bench_end = std::chrono::steady_clock::now();
    double total_sec = std::chrono::duration<double>(bench_end - bench_start).count();

    return compute_stats(latencies_ns, total_sec, trade_count);
}

BenchmarkStats run_lockfree_engine(const std::vector<Order>& test_orders) {
    constexpr size_t QUEUE_CAPACITY = 8192;
    const size_t num_orders = test_orders.size();

    SPSCQueue<Order, QUEUE_CAPACITY> queue;
    std::vector<uint64_t> latencies_ns;
    latencies_ns.reserve(num_orders);

    auto book = std::make_unique<OrderBook<1000100, 20000>>();
    std::atomic<bool> start_flag{false};

    std::thread engine_thread([&]() {
        int core_id = (std::thread::hardware_concurrency() > 1) ? 1 : 0;
        ThreadUtils::pin_thread_to_core(core_id);

        while (!start_flag.load(std::memory_order_acquire)) {
            ThreadUtils::cpu_relax();
        }

        Order order;
        size_t processed = 0;
        while (processed < num_orders) {
            if (queue.pop(order)) {
                auto t0 = std::chrono::steady_clock::now();
                book->add_order(order.order_id, order.price, order.qty, order.side, order.type);
                auto t1 = std::chrono::steady_clock::now();

                latencies_ns.push_back(
                    std::chrono::duration_cast<std::chrono::nanoseconds>(t1 - t0).count()
                );
                ++processed;
            } else {
                ThreadUtils::cpu_relax();
            }
        }
    });

    ThreadUtils::pin_thread_to_core(0);
    start_flag.store(true, std::memory_order_release);
    auto bench_start = std::chrono::steady_clock::now();

    for (size_t i = 0; i < num_orders; ++i) {
        while (!queue.emplace(test_orders[i])) {
            ThreadUtils::cpu_relax();
        }
    }

    engine_thread.join();
    auto bench_end = std::chrono::steady_clock::now();
    double total_sec = std::chrono::duration<double>(bench_end - bench_start).count();

    return compute_stats(latencies_ns, total_sec, book->trade_count());
}

int main() {
    constexpr size_t NUM_ORDERS = 1000000;
    std::cout << "==============================================================================\n";
    std::cout << "  HFT LOW-LATENCY MATCHING ENGINE BENCHMARK (C++20, " << NUM_ORDERS << " Orders)\n";
    std::cout << "==============================================================================\n";

    std::vector<Order> test_orders(NUM_ORDERS);
    for (size_t i = 0; i < NUM_ORDERS; ++i) {
        test_orders[i].order_id = i + 1;
        test_orders[i].price = 10000 + static_cast<uint32_t>(i % 20);
        test_orders[i].qty = 10;
        test_orders[i].side = (i % 2 == 0) ? Side::BUY : Side::SELL;
        test_orders[i].type = OrderType::LIMIT;
    }

    std::cout << "[1/2] Running Baseline (std::mutex + std::map + heap allocation)...\n";
    BenchmarkStats base = run_mutex_map_baseline(test_orders);

    std::cout << "[2/2] Running Lock-Free SPSC + FixedArena + Intrusive OrderBook...\n";
    BenchmarkStats opt = run_lockfree_engine(test_orders);

    std::cout << std::fixed << std::setprecision(2);
    std::cout << "\n| Engine Architecture | Throughput (ord/s) | Mean (ns) | P50 (ns) | P90 (ns) | P99 (ns) | P99.9 (ns) | Trades |\n";
    std::cout << "| :--- | :---: | :---: | :---: | :---: | :---: | :---: | :---: |\n";
    std::cout << "| **std::mutex + std::map (Heap)** | "
              << static_cast<uint64_t>(base.throughput) << " | "
              << base.mean_ns << " | " << base.p50_ns << " | " << base.p90_ns << " | "
              << base.p99_ns << " | " << base.p999_ns << " | " << base.trades << " |\n";
    std::cout << "| **Lock-Free SPSC + FixedArena** | "
              << static_cast<uint64_t>(opt.throughput) << " | "
              << opt.mean_ns << " | " << opt.p50_ns << " | " << opt.p90_ns << " | "
              << opt.p99_ns << " | " << opt.p999_ns << " | " << opt.trades << " |\n";

    double speedup = opt.throughput / base.throughput;
    std::cout << "\nNet Throughput Speedup: " << speedup << "x faster than std::mutex + std::map baseline\n";
    return 0;
}
