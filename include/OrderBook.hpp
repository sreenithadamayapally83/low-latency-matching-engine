#ifndef ORDER_BOOK_HPP
#define ORDER_BOOK_HPP

#include "Types.hpp"
#include "FixedArena.hpp"
#include <array>
#include <vector>
#include <algorithm>
#include <cstdint>

struct PriceLevel {
    uint32_t price{0};
    uint32_t total_volume{0};
    Order* head{nullptr};
    Order* tail{nullptr};

    void append(Order* order) noexcept {
        order->next = nullptr;
        order->prev = tail;
        if (tail) {
            tail->next = order;
        } else {
            head = order;
        }
        tail = order;
        total_volume += order->qty;
    }

    void remove(Order* order) noexcept {
        if (order->prev) {
            order->prev->next = order->next;
        } else {
            head = order->next;
        }

        if (order->next) {
            order->next->prev = order->prev;
        } else {
            tail = order->prev;
        }

        total_volume -= order->qty;
        order->prev = nullptr;
        order->next = nullptr;
    }
};

template <size_t MaxOrders = 1000000, uint32_t MaxPriceLevels = 20000>
class OrderBook {
public:
    OrderBook() : order_index_(MaxOrders + 1, nullptr) {}

    Order* create_order(uint64_t id, uint32_t price, uint32_t qty, Side side, OrderType type) noexcept {
        Order* order = arena_.allocate();
        if (!order) [[unlikely]] return nullptr;

        order->order_id = id;
        order->price = price;
        order->qty = qty;
        order->side = side;
        order->type = type;
        order->prev = nullptr;
        order->next = nullptr;
        return order;
    }

    void free_order(Order* order) noexcept {
        if (!order) return;
        if (order->order_id < order_index_.size()) {
            order_index_[order->order_id] = nullptr;
        }
        arena_.deallocate(order);
    }

    // Returns true if accepted/processed, false if rejected (invalid price/qty or arena full)
    bool add_order(uint64_t id, uint32_t price, uint32_t qty, Side side, OrderType type) noexcept {
        if (qty == 0) [[unlikely]] return false;
        if (type == OrderType::LIMIT && (price == 0 || price >= MaxPriceLevels)) [[unlikely]] {
            return false;
        }

        Order* order = create_order(id, price, qty, side, type);
        if (!order) [[unlikely]] return false;

        if (side == Side::BUY) {
            match_buy(order);
        } else {
            match_sell(order);
        }
        return true;
    }

    // O(1) cancellation of resting limit orders via direct order_id table + intrusive pointers
    bool cancel_order(uint64_t id) noexcept {
        if (id >= order_index_.size() || order_index_[id] == nullptr) {
            return false;
        }

        Order* order = order_index_[id];
        const uint32_t price = order->price;

        if (order->side == Side::BUY) {
            PriceLevel& level = bids_[price];
            level.remove(order);
            if (level.head == nullptr && price == best_bid_price_) {
                update_best_bid();
            }
        } else {
            PriceLevel& level = asks_[price];
            level.remove(order);
            if (level.head == nullptr && price == best_ask_price_) {
                update_best_ask();
            }
        }

        free_order(order);
        ++canceled_orders_;
        return true;
    }

private:
    void match_buy(Order* order) noexcept {
        const uint32_t limit_price = (order->type == OrderType::MARKET) ? (MaxPriceLevels - 1) : order->price;

        while (order->qty > 0 && best_ask_price_ > 0 && best_ask_price_ <= limit_price) {
            PriceLevel& level = asks_[best_ask_price_];
            Order* current = level.head;

            while (current && order->qty > 0) {
                Order* next_order = current->next;
                uint32_t match_qty = std::min(order->qty, current->qty);

                order->qty -= match_qty;
                current->qty -= match_qty;
                level.total_volume -= match_qty;
                matched_volume_ += match_qty;
                ++trade_count_;

                if (current->qty == 0) {
                    level.remove(current);
                    free_order(current);
                }

                current = next_order;
            }

            if (level.head == nullptr) {
                update_best_ask();
            }
        }

        if (order->qty > 0 && order->type == OrderType::LIMIT) {
            bids_[order->price].price = order->price;
            bids_[order->price].append(order);
            if (order->order_id < order_index_.size()) {
                order_index_[order->order_id] = order;
            }
            if (order->price > best_bid_price_) {
                best_bid_price_ = order->price;
            }
        } else {
            // Either fully filled OR unfilled remainder of MARKET order -> return slot to arena
            free_order(order);
        }
    }

    void match_sell(Order* order) noexcept {
        const uint32_t limit_price = (order->type == OrderType::MARKET) ? 1 : order->price;

        while (order->qty > 0 && best_bid_price_ > 0 && best_bid_price_ >= limit_price) {
            PriceLevel& level = bids_[best_bid_price_];
            Order* current = level.head;

            while (current && order->qty > 0) {
                Order* next_order = current->next;
                uint32_t match_qty = std::min(order->qty, current->qty);

                order->qty -= match_qty;
                current->qty -= match_qty;
                level.total_volume -= match_qty;
                matched_volume_ += match_qty;
                ++trade_count_;

                if (current->qty == 0) {
                    level.remove(current);
                    free_order(current);
                }

                current = next_order;
            }

            if (level.head == nullptr) {
                update_best_bid();
            }
        }

        if (order->qty > 0 && order->type == OrderType::LIMIT) {
            asks_[order->price].price = order->price;
            asks_[order->price].append(order);
            if (order->order_id < order_index_.size()) {
                order_index_[order->order_id] = order;
            }
            if (best_ask_price_ == 0 || order->price < best_ask_price_) {
                best_ask_price_ = order->price;
            }
        } else {
            free_order(order);
        }
    }

    void update_best_ask() noexcept {
        for (uint32_t p = best_ask_price_ + 1; p < MaxPriceLevels; ++p) {
            if (asks_[p].head != nullptr) {
                best_ask_price_ = p;
                return;
            }
        }
        best_ask_price_ = 0;
    }

    void update_best_bid() noexcept {
        if (best_bid_price_ == 0) return;
        for (uint32_t p = best_bid_price_ - 1; p > 0; --p) {
            if (bids_[p].head != nullptr) {
                best_bid_price_ = p;
                return;
            }
        }
        best_bid_price_ = 0;
    }

public:
    [[nodiscard]] uint32_t best_bid() const noexcept { return best_bid_price_; }
    [[nodiscard]] uint32_t best_ask() const noexcept { return best_ask_price_; }
    [[nodiscard]] uint32_t bid_volume_at(uint32_t price) const noexcept {
        return (price < MaxPriceLevels) ? bids_[price].total_volume : 0;
    }
    [[nodiscard]] uint32_t ask_volume_at(uint32_t price) const noexcept {
        return (price < MaxPriceLevels) ? asks_[price].total_volume : 0;
    }
    [[nodiscard]] uint64_t trade_count() const noexcept { return trade_count_; }
    [[nodiscard]] uint64_t matched_volume() const noexcept { return matched_volume_; }
    [[nodiscard]] uint64_t canceled_orders() const noexcept { return canceled_orders_; }
    [[nodiscard]] size_t free_arena_slots() const noexcept { return arena_.free_capacity(); }

private:
    FixedArena<MaxOrders> arena_;
    std::vector<Order*> order_index_;
    std::array<PriceLevel, MaxPriceLevels> bids_{};
    std::array<PriceLevel, MaxPriceLevels> asks_{};
    uint32_t best_bid_price_{0};
    uint32_t best_ask_price_{0};
    uint64_t trade_count_{0};
    uint64_t matched_volume_{0};
    uint64_t canceled_orders_{0};
};

#endif
