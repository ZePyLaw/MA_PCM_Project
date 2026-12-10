// Exercise a single-owner Chase-Lev deque with concurrent thieves.
#include "../src/chase_lev_deque.hpp"

#include <atomic>
#include <cstdint>
#include <iostream>
#include <thread>
#include <vector>

int main() {
    constexpr int N = 100000;
    constexpr int THIEVES = 6;
    ChaseLevDeque q(1024);
    std::vector<std::atomic<int>> seen(N);
    for (auto& s : seen)
        s.store(0, std::memory_order_relaxed);
    std::atomic<int> received{0};
    std::atomic<int> bad{0};

    auto consume = [&](std::uint32_t item) {
        if (item == ChaseLevDeque::EMPTY)
            return;
        if (item >= N) {
            bad.fetch_add(1, std::memory_order_relaxed);
            return;
        }
        if (seen[item].fetch_add(1, std::memory_order_relaxed) != 0)
            bad.fetch_add(1, std::memory_order_relaxed);
        received.fetch_add(1, std::memory_order_relaxed);
    };

    std::vector<std::thread> thieves;
    for (int j = 0; j < THIEVES; ++j) {
        thieves.emplace_back([&] {
            while (received.load(std::memory_order_relaxed) < N) {
                auto item = q.steal_top();
                if (item == ChaseLevDeque::EMPTY)
                    std::this_thread::yield();
                else
                    consume(item);
            }
        });
    }

    for (int i = 0; i < N; ++i) {
        while (!q.push_bottom(static_cast<std::uint32_t>(i))) {
            auto item = q.pop_bottom();
            if (item != ChaseLevDeque::EMPTY)
                consume(item);
            else
                std::this_thread::yield();
        }
        if ((i & 3) == 0)
            consume(q.pop_bottom());
    }
    while (received.load(std::memory_order_relaxed) < N) {
        auto item = q.pop_bottom();
        if (item != ChaseLevDeque::EMPTY)
            consume(item);
        else
            std::this_thread::yield();
    }
    for (auto& t : thieves)
        t.join();

    bool ok = (received.load() == N && bad.load() == 0);
    for (const auto& s : seen)
        if (s.load() != 1)
            ok = false;
    std::cout << (ok ? "test_chase_lev: PASSED" : "test_chase_lev: FAILED")
              << ", received=" << received << ", errors=" << bad << '\n';
    return ok ? 0 : 1;
}
