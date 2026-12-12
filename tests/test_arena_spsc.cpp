#include <gtest/gtest.h>
#include <thread>
#include <vector>
#include <cstdint>
#include "../include/Types.hpp"
#include "../include/FixedArena.hpp"
#include "../include/SPSCQueue.hpp"
#include "../include/ThreadUtils.hpp"

static_assert(sizeof(Order) == 64, "Order must fit in a single 64-byte cache line");
static_assert(alignof(Order) == 64, "Order must be 64-byte cache-line aligned");

TEST(TypesAndLayoutTest, OrderStructIsCacheLineAligned) {
    EXPECT_EQ(sizeof(Order), 64u);
    EXPECT_EQ(alignof(Order), 64u);
}

TEST(FixedArenaTest, AllocatesUpToCapacityAndReturnsNullWhenExhausted) {
    FixedArena<4> arena;
    EXPECT_EQ(arena.total_capacity(), 4u);
    EXPECT_EQ(arena.free_capacity(), 4u);

    Order* o1 = arena.allocate();
    Order* o2 = arena.allocate();
    Order* o3 = arena.allocate();
    Order* o4 = arena.allocate();
    ASSERT_NE(o1, nullptr);
    ASSERT_NE(o2, nullptr);
    ASSERT_NE(o3, nullptr);
    ASSERT_NE(o4, nullptr);
    EXPECT_EQ(arena.free_capacity(), 0u);

    // Exhausted arena returns nullptr without throwing or allocating heap
    EXPECT_EQ(arena.allocate(), nullptr);

    arena.deallocate(o2);
    EXPECT_EQ(arena.free_capacity(), 1u);
    Order* reused = arena.allocate();
    EXPECT_EQ(reused, o2);
}

TEST(SPSCQueueTest, SingleThreadPushPopAndCapacityLimit) {
    SPSCQueue<uint64_t, 4> q;
    EXPECT_TRUE(q.empty());

    EXPECT_TRUE(q.emplace(10ULL));
    EXPECT_TRUE(q.emplace(20ULL));
    EXPECT_TRUE(q.emplace(30ULL));
    EXPECT_TRUE(q.emplace(40ULL));
    EXPECT_FALSE(q.emplace(50ULL)); // Full at capacity 4

    uint64_t val = 0;
    EXPECT_TRUE(q.pop(val)); EXPECT_EQ(val, 10ULL);
    EXPECT_TRUE(q.pop(val)); EXPECT_EQ(val, 20ULL);
    EXPECT_TRUE(q.emplace(50ULL)); // Wrap-around succeeds after pop

    EXPECT_TRUE(q.pop(val)); EXPECT_EQ(val, 30ULL);
    EXPECT_TRUE(q.pop(val)); EXPECT_EQ(val, 40ULL);
    EXPECT_TRUE(q.pop(val)); EXPECT_EQ(val, 50ULL);
    EXPECT_FALSE(q.pop(val)); // Empty again
    EXPECT_TRUE(q.empty());
}

TEST(SPSCQueueTest, ConcurrentProducerConsumerPreservesExactOrderSequence) {
    constexpr size_t kCount = 200000;
    SPSCQueue<Order, 1024> q;

    std::thread producer([&]() {
        for (size_t i = 1; i <= kCount; ++i) {
            Order o{};
            o.order_id = i;
            o.price = static_cast<uint32_t>(100 + (i % 50));
            o.qty = static_cast<uint32_t>(i % 10 + 1);
            o.side = (i % 2 == 0) ? Side::BUY : Side::SELL;
            o.type = OrderType::LIMIT;
            while (!q.emplace(o)) {
                ThreadUtils::cpu_relax();
            }
        }
    });

    std::vector<uint64_t> receivedIds;
    receivedIds.reserve(kCount);

    std::thread consumer([&]() {
        Order out{};
        while (receivedIds.size() < kCount) {
            if (q.pop(out)) {
                EXPECT_EQ(out.price, static_cast<uint32_t>(100 + (out.order_id % 50)));
                EXPECT_EQ(out.qty, static_cast<uint32_t>(out.order_id % 10 + 1));
                receivedIds.push_back(out.order_id);
            } else {
                ThreadUtils::cpu_relax();
            }
        }
    });

    producer.join();
    consumer.join();

    ASSERT_EQ(receivedIds.size(), kCount);
    for (size_t i = 0; i < kCount; ++i) {
        EXPECT_EQ(receivedIds[i], i + 1);
    }
}

TEST(ThreadUtilsTest, PinningToCoreZeroSucceedsAndInvalidCoreFailsGracefully) {
    EXPECT_TRUE(ThreadUtils::pin_thread_to_core(0));
    EXPECT_FALSE(ThreadUtils::pin_thread_to_core(-1));
    EXPECT_FALSE(ThreadUtils::pin_thread_to_core(9999));
}
