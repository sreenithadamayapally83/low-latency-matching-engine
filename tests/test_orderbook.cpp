#include <gtest/gtest.h>
#include "../include/OrderBook.hpp"

TEST(OrderBookTest, RestingLimitOrdersUpdateBestBidAndBestAsk) {
    OrderBook<128, 1000> book;
    EXPECT_EQ(book.best_bid(), 0u);
    EXPECT_EQ(book.best_ask(), 0u);

    EXPECT_TRUE(book.add_order(1, 100, 10, Side::BUY, OrderType::LIMIT));
    EXPECT_TRUE(book.add_order(2, 102, 15, Side::BUY, OrderType::LIMIT));
    EXPECT_TRUE(book.add_order(3, 105, 20, Side::SELL, OrderType::LIMIT));
    EXPECT_TRUE(book.add_order(4, 104, 25, Side::SELL, OrderType::LIMIT));

    EXPECT_EQ(book.best_bid(), 102u);
    EXPECT_EQ(book.best_ask(), 104u);
    EXPECT_EQ(book.trade_count(), 0u);
    EXPECT_EQ(book.free_arena_slots(), 124u);
}

TEST(OrderBookTest, ExactMatchClearsBothOrdersAndReclaimsArenaSlots) {
    OrderBook<64, 1000> book;
    book.add_order(1, 100, 50, Side::SELL, OrderType::LIMIT);
    book.add_order(2, 100, 50, Side::BUY, OrderType::LIMIT);

    EXPECT_EQ(book.trade_count(), 1u);
    EXPECT_EQ(book.matched_volume(), 50u);
    EXPECT_EQ(book.best_bid(), 0u);
    EXPECT_EQ(book.best_ask(), 0u);
    EXPECT_EQ(book.free_arena_slots(), 64u);
}

TEST(OrderBookTest, PartialFillLeavesRemainderOnBookAtCorrectLevel) {
    OrderBook<64, 1000> book;
    book.add_order(1, 200, 30, Side::SELL, OrderType::LIMIT);
    book.add_order(2, 200, 100, Side::BUY, OrderType::LIMIT);

    EXPECT_EQ(book.trade_count(), 1u);
    EXPECT_EQ(book.matched_volume(), 30u);
    EXPECT_EQ(book.best_ask(), 0u);
    EXPECT_EQ(book.best_bid(), 200u);
    EXPECT_EQ(book.bid_volume_at(200), 70u);
    EXPECT_EQ(book.free_arena_slots(), 63u);
}

TEST(OrderBookTest, EnforcesPriceTimeFIFOPriorityAtSamePriceLevel) {
    OrderBook<64, 1000> book;
    // Two sells at price 150: ID 1 arrives first (qty 10), ID 2 arrives second (qty 20)
    book.add_order(1, 150, 10, Side::SELL, OrderType::LIMIT);
    book.add_order(2, 150, 20, Side::SELL, OrderType::LIMIT);

    // Incoming buy of qty 10 must completely fill ID 1, leaving ID 2 active
    book.add_order(3, 150, 10, Side::BUY, OrderType::LIMIT);

    EXPECT_EQ(book.matched_volume(), 10u);
    EXPECT_EQ(book.ask_volume_at(150), 20u);
    // ID 1 is filled (cannot cancel); ID 2 is still resting (can cancel)
    EXPECT_FALSE(book.cancel_order(1));
    EXPECT_TRUE(book.cancel_order(2));
    EXPECT_EQ(book.best_ask(), 0u);
    EXPECT_EQ(book.free_arena_slots(), 64u);
}

TEST(OrderBookTest, MultiLevelSweepWalksBookInPricePriorityOrder) {
    OrderBook<64, 1000> book;
    book.add_order(1, 101, 10, Side::SELL, OrderType::LIMIT);
    book.add_order(2, 102, 15, Side::SELL, OrderType::LIMIT);
    book.add_order(3, 105, 20, Side::SELL, OrderType::LIMIT);

    // Aggressive buy at 103 sweeps 101 (10) and 102 (15), leaves 5 resting at 103
    book.add_order(4, 103, 30, Side::BUY, OrderType::LIMIT);

    EXPECT_EQ(book.matched_volume(), 25u);
    EXPECT_EQ(book.trade_count(), 2u);
    EXPECT_EQ(book.best_ask(), 105u);
    EXPECT_EQ(book.best_bid(), 103u);
    EXPECT_EQ(book.bid_volume_at(103), 5u);
}

TEST(OrderBookTest, CancelOrderRemovesMiddleHeadTailAndUpdatesBestPrices) {
    OrderBook<64, 1000> book;
    book.add_order(1, 100, 10, Side::BUY, OrderType::LIMIT);
    book.add_order(2, 100, 20, Side::BUY, OrderType::LIMIT);
    book.add_order(3, 100, 30, Side::BUY, OrderType::LIMIT);
    book.add_order(4, 99,  40, Side::BUY, OrderType::LIMIT);

    EXPECT_EQ(book.bid_volume_at(100), 60u);
    EXPECT_TRUE(book.cancel_order(2)); // Middle removal
    EXPECT_EQ(book.bid_volume_at(100), 40u);
    EXPECT_TRUE(book.cancel_order(1)); // Head removal
    EXPECT_TRUE(book.cancel_order(3)); // Tail removal -> level 100 empty -> best_bid drops to 99

    EXPECT_EQ(book.best_bid(), 99u);
    EXPECT_EQ(book.canceled_orders(), 3u);
    EXPECT_FALSE(book.cancel_order(2)); // Double cancel safely returns false
}

TEST(OrderBookTest, MarketOrderExecutesAcrossBookAndNeverRestsUnfilledRemainder) {
    OrderBook<64, 1000> book;
    book.add_order(1, 500, 10, Side::SELL, OrderType::LIMIT);

    // Market buy for 25 fills 10 and discards remaining 15 without resting on bid book
    EXPECT_TRUE(book.add_order(2, 0, 25, Side::BUY, OrderType::MARKET));
    EXPECT_EQ(book.matched_volume(), 10u);
    EXPECT_EQ(book.best_ask(), 0u);
    EXPECT_EQ(book.best_bid(), 0u);
    EXPECT_EQ(book.free_arena_slots(), 64u); // Zero leaked arena slots
}

TEST(OrderBookTest, RejectsInvalidZeroQtyOrOutOfBoundsPriceWithoutLeakingArena) {
    OrderBook<16, 500> book;
    EXPECT_FALSE(book.add_order(1, 100, 0, Side::BUY, OrderType::LIMIT));
    EXPECT_FALSE(book.add_order(2, 0, 10, Side::BUY, OrderType::LIMIT));
    EXPECT_FALSE(book.add_order(3, 500, 10, Side::SELL, OrderType::LIMIT));
    EXPECT_EQ(book.free_arena_slots(), 16u);
}

TEST(OrderBookTest, ArenaExhaustionFailsGracefullyWithoutCrash) {
    OrderBook<2, 500> book;
    EXPECT_TRUE(book.add_order(1, 100, 10, Side::BUY, OrderType::LIMIT));
    EXPECT_TRUE(book.add_order(2, 101, 10, Side::BUY, OrderType::LIMIT));
    EXPECT_FALSE(book.add_order(3, 102, 10, Side::BUY, OrderType::LIMIT));
    EXPECT_EQ(book.free_arena_slots(), 0u);
}
