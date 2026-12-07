#pragma once

#include <algorithm>
#include <atomic>
#include <cstdint>
#include <cstdio>
#include <cstdlib>
#include <memory>
#include <vector>

#include "tagged_index_stack.hpp"
#include "task.hpp"

/*****************************************************************
  Frame: one task in the shared structure, plus what is needed to
  call merge() exactly once, after all its sub-tasks.
  - task      the user task (not owned)
  - parent    index of the parent frame (NIL for the root)
  - remaining sub-tasks not completed yet; the worker that brings it
              to 0 is the only one that triggers the merge
  - phase     Split: split()/solve() must be called;
              Merge: all sub-tasks are done, merge() must be called
  - children  collection filled by split() and emptied by merge()
  - next      link used by the stacks (ready stack or free list)
  Frames are 64-byte aligned so that two frames never share a cache
  line (remaining is modified by several threads).
 *****************************************************************/

struct alignas(64) Frame {
	enum class Phase : std::uint8_t { Split, Merge };

	std::atomic<std::uint32_t> next{NIL_INDEX};
	std::uint32_t parent = NIL_INDEX;
	std::atomic<int> remaining{0};
	Phase phase = Phase::Split;
	Task* task = nullptr;
	TaskStack children{0};
};

/*****************************************************************
  WorkPool: the lock-free structure shared by all the workers.

  - ready:   TaggedIndexStack of frames waiting to be processed.
             Every worker takes its tasks from here, and only here.
             Sub-tasks are pushed as one chain (one CAS per split).
  - closed:  set when the root task is complete. A worker stops when
             pop() finds the ready stack empty AND the pool is closed.
             The root can only complete after all its descendants, so
             no task can be pending or running at that moment.
  - frames:  fixed array; indices are recycled through
             * a per-worker cache (no sharing at all), and
             * a shared free list (second TaggedIndexStack) that
               receives and gives frames by batches of BATCH, so the
               shared list is touched once every BATCH frees.
             New frames come from a bump counter (_fresh).
  No lock anywhere: every shared operation is a single CAS loop or a
  fetch_add.
 *****************************************************************/

class WorkPool {
public:
	static constexpr std::uint32_t NIL = NIL_INDEX;
	static constexpr std::size_t BATCH = 64;
	using LocalCache = std::vector<std::uint32_t>;

	explicit WorkPool(std::uint32_t capacity)
		: _frames(new Frame[capacity]), _capacity(capacity) {
		_ready.attach(_frames.get());
		_free.attach(_frames.get());
	}

	std::uint32_t capacity() const { return _capacity; }
	Frame& frame(std::uint32_t i) { return _frames[i]; }

	// Only when no worker is running.
	void reset() {
		_ready.reset();
		_free.reset();
		_closed.value.store(false, std::memory_order_relaxed);
		_fresh.value.store(0, std::memory_order_relaxed);
	}

	// --- ready tasks ---------------------------------------------
	void push(std::uint32_t f) { _ready.push(f); }
	void push_chain(std::uint32_t first, std::uint32_t last) { _ready.push_chain(first, last); }
	std::uint32_t pop() { return _ready.pop(); }

	// --- termination ---------------------------------------------
	// release/acquire: not needed for the results (join() already
	// synchronises), but keeps the flag meaningful on its own.
	void close() { _closed.value.store(true, std::memory_order_release); }
	bool closed() const { return _closed.value.load(std::memory_order_acquire); }

	// --- frame allocation ----------------------------------------
	std::uint32_t alloc(LocalCache& cache) {
		if (cache.empty())
			refill(cache);
		std::uint32_t f = cache.back();
		cache.pop_back();
		return f;
	}

	void release(std::uint32_t f, LocalCache& cache) {
		cache.push_back(f);
		if (cache.size() >= 2 * BATCH) {
			// give the BATCH most recent frames back, as one chain
			std::size_t start = cache.size() - BATCH;
			for (std::size_t k = start; k + 1 < cache.size(); ++k)
				_frames[cache[k]].next.store(cache[k + 1], std::memory_order_relaxed);
			_free.push_chain(cache[start], cache.back());
			cache.resize(start);
		}
	}

private:
	void refill(LocalCache& cache) {
		// 1) everything in the shared free list, in one CAS
		for (std::uint32_t f = _free.take_all(); f != NIL;) {
			std::uint32_t n = _frames[f].next.load(std::memory_order_relaxed);
			cache.push_back(f);
			f = n;
		}
		if (!cache.empty())
			return;
		// 2) a batch of never-used frames
		std::uint32_t first = _fresh.value.fetch_add(BATCH, std::memory_order_relaxed);
		if (first >= _capacity) {
			std::fprintf(stderr,
				"WorkPool: all %u frames are in use; increase the capacity (-k)\n",
				_capacity);
			std::abort();
		}
		std::uint32_t end = std::uint32_t(std::min<std::uint64_t>(
			std::uint64_t(first) + BATCH, _capacity));
		for (std::uint32_t i = end; i-- > first;)
			cache.push_back(i);
	}

	struct alignas(64) PaddedFlag { std::atomic<bool> value{false}; };
	struct alignas(64) PaddedCounter { std::atomic<std::uint32_t> value{0}; };

	std::unique_ptr<Frame[]> _frames;
	std::uint32_t _capacity;
	TaggedIndexStack<Frame> _ready;
	TaggedIndexStack<Frame> _free;
	PaddedFlag _closed;
	PaddedCounter _fresh;
};
