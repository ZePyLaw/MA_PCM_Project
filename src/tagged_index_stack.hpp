#pragma once

#include <atomic>
#include <cstdint>

#include "backoff.hpp"

inline constexpr std::uint32_t NIL_INDEX = 0xFFFFFFFFu;

// Contention counters of the calling thread: number of failed CAS
// (retries) on any TaggedIndexStack. Only the failure path updates
// them, and they are thread_local, so they cost nothing when there is
// no contention and are never shared.
struct StackContention {
	std::uint64_t push_retries = 0;
	std::uint64_t pop_retries = 0;
};
inline thread_local StackContention tl_stack_contention;

/*****************************************************************
  TaggedIndexStack<Node>: lock-free LIFO (Treiber stack).

  The elements are nodes of an array owned elsewhere (WorkPool),
  identified by 32-bit indices. Node must have a member
      std::atomic<std::uint32_t> next;

  Head = ONE 64-bit word:   [ tag : 32 bits | index : 32 bits ]
  - A single-word CAS is lock-free on every 64-bit GCC target.
    (A 16-byte CAS goes through libatomic and GCC does not report
    it as lock-free, which is why we do not use a tagged pointer.)
  - ABA: every successful CAS increments the tag. A pop that took
    its snapshot (index A, tag t), then was delayed while A was
    popped and pushed again, fails its CAS because the tag is no
    longer t. A false success would need exactly 2^32 successful
    operations on this stack between the load and the CAS of one
    pop, which cannot happen in practice.
  - Memory reclamation: nodes are never returned to the system
    while the stack is in use, so reading nodes[i].next through a
    stale index always reads valid memory. `next` is atomic, so this
    read is not a data race either (it may be concurrent with a
    push of the same node by another thread).

  Memory orders:
  - push_chain: CAS `release`. It publishes everything the pusher
    wrote into the nodes (including `next`) before the push.
  - pop / take_all: load and CAS `acquire`. The popper sees what
    was written before the matching push. Every successful CAS on
    the head is a read-modify-write, so it extends the release
    sequence of all earlier pushes: an acquire on any later value
    synchronises with them.
  - `next` is accessed `relaxed`: its ordering comes from the
    release/acquire pair on the head.

  Define PCM_DISABLE_ABA_TAG to keep the tag constant (only to show
  that tests/test_stack.cpp detects the ABA problem).
 *****************************************************************/

template <class Node>
class alignas(64) TaggedIndexStack {
public:
	static constexpr std::uint32_t NIL = NIL_INDEX;
	static_assert(std::atomic<std::uint64_t>::is_always_lock_free,
		"64-bit atomics must be lock-free");

	explicit TaggedIndexStack(Node* nodes = nullptr) : _nodes(nodes) {}
	TaggedIndexStack(const TaggedIndexStack&) = delete;
	TaggedIndexStack& operator=(const TaggedIndexStack&) = delete;

	static constexpr bool is_lock_free() {
		return std::atomic<std::uint64_t>::is_always_lock_free;
	}

	// Only when no other thread uses the stack.
	void attach(Node* nodes) { _nodes = nodes; }
	void reset() { _head.store(pack(NIL, 0), std::memory_order_relaxed); }

	// Snapshot only: may be outdated as soon as it returns.
	bool empty() const {
		return index(_head.load(std::memory_order_relaxed)) == NIL;
	}

	void push(std::uint32_t node) { push_chain(node, node); }

	// Pushes the chain first -> ... -> last, already linked through
	// `next`, with a single CAS. `first` becomes the top of the stack.
	void push_chain(std::uint32_t first, std::uint32_t last) {
		Backoff backoff(CAS_BACKOFF_MAX);
		std::uint64_t old = _head.load(std::memory_order_relaxed);
		for (;;) {
			_nodes[last].next.store(index(old), std::memory_order_relaxed);
			if (_head.compare_exchange_weak(old, pack(first, next_tag(old)),
					std::memory_order_release, std::memory_order_relaxed))
				return;
			++tl_stack_contention.push_retries;
			backoff.pause();
		}
	}

	// Removes the top node; returns NIL if the stack is empty.
	std::uint32_t pop() {
		Backoff backoff(CAS_BACKOFF_MAX);
		std::uint64_t old = _head.load(std::memory_order_acquire);
		for (;;) {
			std::uint32_t top = index(old);
			if (top == NIL)
				return NIL;
			std::uint32_t next = _nodes[top].next.load(std::memory_order_relaxed);
			if (_head.compare_exchange_weak(old, pack(next, next_tag(old)),
					std::memory_order_acquire, std::memory_order_acquire))
				return top;
			++tl_stack_contention.pop_retries;
			backoff.pause();
		}
	}

	// Removes the whole stack and returns its first node (the chain
	// stays linked through `next`), or NIL if empty. It never reads
	// `next` before its CAS, so ABA cannot affect it.
	std::uint32_t take_all() {
		Backoff backoff(CAS_BACKOFF_MAX);
		std::uint64_t old = _head.load(std::memory_order_acquire);
		for (;;) {
			if (index(old) == NIL)
				return NIL;
			if (_head.compare_exchange_weak(old, pack(NIL, next_tag(old)),
					std::memory_order_acquire, std::memory_order_acquire))
				return index(old);
			backoff.pause();
		}
	}

private:
	static constexpr unsigned CAS_BACKOFF_MAX = 64;

	static constexpr std::uint64_t pack(std::uint32_t idx, std::uint32_t tag) {
		return (std::uint64_t(tag) << 32) | idx;
	}
	static constexpr std::uint32_t index(std::uint64_t w) { return std::uint32_t(w); }
	static constexpr std::uint32_t tag(std::uint64_t w) { return std::uint32_t(w >> 32); }
	static constexpr std::uint32_t next_tag(std::uint64_t w) {
#ifdef PCM_DISABLE_ABA_TAG
		return tag(w);
#else
		return tag(w) + 1; // wraps around modulo 2^32
#endif
	}

	// The head and the (read-only) node array share one cache line,
	// which nothing else uses (alignas(64) on the class).
	std::atomic<std::uint64_t> _head{pack(NIL, 0)};
	Node* _nodes;
};
