// Stress tests for TaggedIndexStack (the lock-free stack of WorkPool).
//
// 1. ABA stress: very few nodes, many threads, each thread pops two
//    nodes and pushes them back in the opposite order: the textbook
//    ABA pattern. Afterwards every node must be in the stack exactly
//    once. Compiled with -DPCM_DISABLE_ABA_TAG this test fails (nodes
//    lost or duplicated), which shows that the tag is what makes the
//    stack correct (make aba-demo).
// 2. Producers / consumers with chains: every node pushed (as part of
//    a chain) is popped exactly once.
// 3. Free-list usage: push_chain + take_all, nothing lost.
//
// Usage: test_stack [threads] [scale]  (defaults: 2 x hardware threads, 1)

#include "../src/tagged_index_stack.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

namespace {

struct Node {
	std::atomic<std::uint32_t> next{NIL_INDEX};
};

using Stack = TaggedIndexStack<Node>;

// Pops everything (at most limit nodes) and checks that each of the
// n nodes was seen exactly once.
bool drain_and_check(Stack& s, std::uint32_t n, const char* name) {
	std::vector<int> seen(n, 0);
	std::uint32_t count = 0;
	for (std::uint32_t i; (i = s.pop()) != Stack::NIL;) {
		if (i >= n || ++count > n) { // a cycle would loop forever
			std::cerr << name << ": ERROR corrupted stack (index " << i
			          << ", count " << count << ")\n";
			return false;
		}
		++seen[i];
	}
	int errors = 0;
	for (std::uint32_t i = 0; i < n; ++i)
		if (seen[i] != 1)
			++errors;
	if (errors) {
		std::cerr << name << ": ERROR " << errors << " of " << n
		          << " nodes lost or duplicated\n";
		return false;
	}
	return true;
}

bool aba_stress(int threads, int iterations) {
	const std::uint32_t n = 4; // few nodes: maximal reuse
	std::vector<Node> nodes(n);
	Stack s(nodes.data());
	for (std::uint32_t i = 0; i < n; ++i)
		s.push(i);

	std::atomic<bool> go{false};
	std::vector<std::thread> ts;
	for (int t = 0; t < threads; ++t)
		ts.emplace_back([&] {
			while (!go.load(std::memory_order_acquire))
				std::this_thread::yield();
			for (int k = 0; k < iterations; ++k) {
				std::uint32_t a = s.pop();
				std::uint32_t b = s.pop();
				if (a != Stack::NIL) s.push(a);
				if (b != Stack::NIL) s.push(b);
			}
		});
	go.store(true, std::memory_order_release);
	for (auto& t : ts)
		t.join();
	bool ok = drain_and_check(s, n, "aba_stress");
	if (ok)
		std::cout << "OK aba_stress: " << threads << " threads x " << iterations
		          << " pop/pop/push/push on " << n << " nodes\n";
	return ok;
}

bool producers_consumers(int threads, int per_producer) {
	const int producers = (threads + 1) / 2;
	const int consumers = threads - producers > 0 ? threads - producers : 1;
	const std::uint32_t n = std::uint32_t(producers * per_producer);
	std::vector<Node> nodes(n);
	std::vector<std::atomic<int>> seen(n);
	Stack s(nodes.data());
	std::atomic<int> producers_left{producers};

	std::vector<std::thread> ts;
	for (int p = 0; p < producers; ++p)
		ts.emplace_back([&, p] {
			std::uint32_t base = std::uint32_t(p * per_producer);
			std::uint32_t i = 0;
			while (i < std::uint32_t(per_producer)) {
				// chains of 1..7 nodes, linked in order
				std::uint32_t len = 1 + (i % 7);
				if (i + len > std::uint32_t(per_producer))
					len = std::uint32_t(per_producer) - i;
				std::uint32_t first = base + i, last = base + i + len - 1;
				for (std::uint32_t k = first; k < last; ++k)
					nodes[k].next.store(k + 1, std::memory_order_relaxed);
				s.push_chain(first, last);
				i += len;
			}
			producers_left.fetch_sub(1, std::memory_order_release);
		});
	for (int c = 0; c < consumers; ++c)
		ts.emplace_back([&] {
			for (;;) {
				std::uint32_t i = s.pop();
				if (i != Stack::NIL) {
					seen[i].fetch_add(1, std::memory_order_relaxed);
				} else if (producers_left.load(std::memory_order_acquire) == 0) {
					if ((i = s.pop()) == Stack::NIL)
						break;
					seen[i].fetch_add(1, std::memory_order_relaxed);
				} else {
					std::this_thread::yield();
				}
			}
		});
	for (auto& t : ts)
		t.join();
	int errors = 0;
	for (std::uint32_t i = 0; i < n; ++i)
		if (seen[i].load() != 1)
			++errors;
	if (errors) {
		std::cerr << "producers_consumers: ERROR " << errors << " of " << n
		          << " nodes not popped exactly once\n";
		return false;
	}
	std::cout << "OK producers_consumers: " << producers << " producers, "
	          << consumers << " consumers, " << n << " nodes popped exactly once\n";
	return true;
}

bool free_list_usage(int threads, int iterations) {
	const std::uint32_t per_thread = 64;
	const std::uint32_t n = std::uint32_t(threads) * per_thread;
	std::vector<Node> nodes(n);
	Stack s(nodes.data());
	std::vector<std::thread> ts;
	for (int t = 0; t < threads; ++t)
		ts.emplace_back([&, t] {
			std::vector<std::uint32_t> mine;
			for (std::uint32_t k = 0; k < per_thread; ++k)
				mine.push_back(std::uint32_t(t) * per_thread + k);
			for (int it = 0; it < iterations; ++it) {
				// give everything back as one chain...
				if (!mine.empty()) {
					for (std::size_t k = 0; k + 1 < mine.size(); ++k)
						nodes[mine[k]].next.store(mine[k + 1], std::memory_order_relaxed);
					s.push_chain(mine.front(), mine.back());
					mine.clear();
				}
				// ...and take whatever is there
				for (std::uint32_t f = s.take_all(); f != Stack::NIL;) {
					std::uint32_t next = nodes[f].next.load(std::memory_order_relaxed);
					mine.push_back(f);
					f = next;
				}
			}
			if (!mine.empty()) {
				for (std::size_t k = 0; k + 1 < mine.size(); ++k)
					nodes[mine[k]].next.store(mine[k + 1], std::memory_order_relaxed);
				s.push_chain(mine.front(), mine.back());
			}
		});
	for (auto& t : ts)
		t.join();
	bool ok = drain_and_check(s, n, "free_list_usage");
	if (ok)
		std::cout << "OK free_list_usage: " << threads << " threads, " << n
		          << " nodes, push_chain/take_all\n";
	return ok;
}

} // namespace

int main(int argc, char** argv) {
	unsigned hw = std::thread::hardware_concurrency();
	int threads = argc > 1 ? std::atoi(argv[1]) : int(hw ? 2 * hw : 8);
	int scale = argc > 2 ? std::atoi(argv[2]) : 1;
	if (threads < 2) threads = 2;
	if (scale < 1) scale = 1;

	std::cout << "64-bit atomics lock-free: " << std::boolalpha
	          << Stack::is_lock_free() << "\n";

	// Fixed TOTAL amount of work, shared by the threads: with many
	// threads (512 on the Xeon Phi) every operation hits the same
	// contended cache line, so a fixed per-thread amount explodes.
	auto per_thread = [&](long total) {
		long v = total / scale / threads;
		return int(v < 1000 ? 1000 : v);
	};
	bool ok = Stack::is_lock_free();
	ok &= aba_stress(threads, per_thread(3200000));
	ok &= producers_consumers(threads, per_thread(1600000));
	ok &= free_list_usage(threads, per_thread(320000));
	std::cout << (ok ? "test_stack: PASSED\n" : "test_stack: FAILED\n");
	return ok ? 0 : 1;
}
