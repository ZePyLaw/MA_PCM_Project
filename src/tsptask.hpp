#pragma once

#include <atomic>
#include <climits>
#include <cstdint>
#include <iostream>
#include <memory>
#include <stdexcept>
#include <string>
#include <vector>

#include "tspgraph.hpp"
#include "task.hpp"
#include "worker_context.hpp"

// NOTE: this header uses C++17 inline variables.

/*****************************************************************
  TSPPath class, used in TSPTask  (unchanged from tsptask-v4)
  Should call (static) TSPPath::setup() using a TSPGraph before
  creating TSPPath objects.
  Methods:
    maximise() sets the distance of path to maximum possible
    size() gets the number of nodes in path
    full() gets the size of a path with all nodes (== graph size)
    distance() gets the distance of the path
    contains(i) determines if path contains the node i
    tail() gets node in path tail
    push(node) adds node (and respective distance) to path tail
    pop() drops node ad path tail
 *****************************************************************/

class TSPSet {
public:
	TSPSet(): _bits(0) {}
	void reset() { _bits = 0; }
	void set(int node) { _bits |= (uint64_t(1) << node); }
	void reset(int node) { _bits &= ~(uint64_t(1) << node); }
	bool test(int node) const { return (_bits & (uint64_t(1) << node)) != 0; }
private:
	uint64_t _bits;
};

class TSPPath {
public:
	static const int FIRST_NODE = 0;
	static const int MAX_GRAPH = 32;
private:
	static inline TSPGraph* _graph = nullptr;
	// one extra slot: a full path gets FIRST_NODE pushed again at the end
	int _node[MAX_GRAPH + 1];
	int _size;
	int _distance;
	TSPSet _contents;
public:
	static void setup(TSPGraph *graph) {
		if (graph == nullptr)
			throw std::runtime_error("Null graph.");
		if (graph->size() > MAX_GRAPH)
			throw std::runtime_error("Graph bigger than MAX_GRAPH");
		_graph = graph;
	}
	static int full() { // the size of a full path
		if (_graph == nullptr)
			throw std::runtime_error("TSPPath::setup() not called.");
		return _graph->size();
	}

	TSPPath() {
		_node[0] = FIRST_NODE;
		_size = 1;
		_distance = 0;
		_contents.reset();
		_contents.set(FIRST_NODE);
	}

	void maximise() { _distance = INT_MAX; }
	int size() const { return _size; }
	int distance() const { return _distance; }
	bool contains(int i) const { return _contents.test(i); }
	int tail() const { return _node[_size-1]; }

	void push(int node) {
		if (node < 0 || node >= _graph->size())
			throw std::runtime_error("Node outside graph.");
		_distance += _graph->distance(tail(), node);
		_contents.set(node);
		_node[_size ++] = node;
	}

	void pop() {
		if (_size < 2)
			throw std::runtime_error("Empty path to pop().");
		_size --;
		int oldtail = _node[_size];
		int newtail = _node[_size-1];
		if (oldtail != FIRST_NODE)
			_contents.reset(oldtail);
		_distance -= _graph->distance(newtail, oldtail);
	}

	void write(std::ostream& os) const {
		os << "{" << _distance << ": ";
		for (int i=0; i<_size; i++) {
			if (i) os << ", ";
			os << _node[i];
		}
		os << "}";
	}
};

inline std::ostream& operator<<(std::ostream& os, const TSPPath& t) {
	t.write(os);
	return os;
}

class TSPTask;

/*****************************************************************
  TSPAllocator: reuses TSPTask objects instead of new/delete.

  Thread safety: every thread has its own free list (thread_local),
  so nothing is shared and no synchronisation is needed. A task
  allocated by one thread can be freed by another one (merge() runs
  on whichever worker gets the merge); it simply moves to that
  thread's list. Each list is capped (extra tasks are deleted) so
  that unbalanced allocations and frees cannot make it grow forever.
 *****************************************************************/

class TSPAllocator {
public:
	TSPAllocator() = default;
	TSPAllocator(const TSPAllocator&) = delete;
	TSPAllocator& operator=(const TSPAllocator&) = delete;

	TSPTask* reusealloc(TSPTask* task, int node);
	void reusefree(TSPTask* task);

private:
	static constexpr std::size_t MAX_CACHED = 1024;
	struct FreeList {
		std::vector<TSPTask*> tasks;
		~FreeList(); // deletes what is left when the thread ends
	};
	static FreeList& local() {
		static thread_local FreeList list;
		return list;
	}
};

// single shared instance (one definition across all translation units)
inline TSPAllocator tspAllocator;

/*****************************************************************
  Bound and best circuit, shared by all the tasks.

  BoundMode::Global (one bound for the program): an atomic<int> with
    the length of the best circuit known by any thread. Lowered with
    a CAS loop (atomic minimum). All accesses are `relaxed`: a thread
    that reads an old (larger) value only prunes less, which is still
    correct; the final result is read after join(), which
    synchronises with every worker.
  BoundMode::PerThread (one bound per thread): each thread prunes
    with the best circuit it has found itself. No sharing at all.

  In both modes, each thread stores its best circuit in its own slot
  (TSPThreadState, one cache line apart). In Global mode a thread
  writes its slot only when its CAS lowered the global bound, so the
  best slot always holds the circuit whose length is the bound.
  result() takes the minimum over the slots, after the run.
  No mutex anywhere.

  Each slot also counts the nodes explored by its thread (calls of
  the recursive search), to compare the work done by different runs
  (parallel branch-and-bound can explore more, or fewer, nodes than
  the sequential search).
 *****************************************************************/

enum class BoundMode { Global, PerThread };

inline const char* to_string(BoundMode m) {
	return m == BoundMode::Global ? "global" : "thread";
}

// The global bound, alone on its cache line.
struct alignas(64) TSPSharedBound {
	std::atomic<int> value{INT_MAX};
};

struct alignas(64) TSPThreadState {
	TSPPath best;
	std::uint64_t nodes = 0;
	TSPThreadState() { best.maximise(); }
};

/*****************************************************************
  TSPTask class, extends Task
  Should call (static) TSPPath::setup() using a TSPGraph, then
  TSPTask::configure(), before creating TSPTask objects.
  Methods:
    configure(threads, mode) prepares one slot per thread, resets
      the result; call it before every run (not during a run)
    reusealloc()/reusefree() replace new/delete (reuse tasks)
    cutoff(c) sets a cutoff size (from the end of a full path)
    result() gets the best path after the run
    reset_result() forgets the best path, call it before running the
      same problem again
    explored_nodes() total number of nodes explored by the last run
 *****************************************************************/

/*****************************************************************
  Alignment of TSPTask objects. solve() modifies _path (inside the
  task object) at every node of the search. Sub-tasks created by one
  split() are allocated next to each other and then solved at the
  same time by different threads: without alignment, two of them
  share a cache line at their boundary (false sharing). 64 = one task
  per cache line boundary; build with -DPCM_TASK_ALIGN=8 to measure
  the effect (make DEFS=-DPCM_TASK_ALIGN=8).
 *****************************************************************/
#ifndef PCM_TASK_ALIGN
#define PCM_TASK_ALIGN 64
#endif

class alignas(PCM_TASK_ALIGN) TSPTask : public Task {

private:
	static inline TSPSharedBound _bound;
	static inline std::unique_ptr<TSPThreadState[]> _states;
	static inline int _nstates = 0;
	static inline BoundMode _mode = BoundMode::Global;

	TSPPath _path;
	int _cutoff_size;

	static TSPThreadState& state() {
		int id = tl_worker_id;
		if (id < 0 || id >= _nstates)
			throw std::runtime_error("TSPTask::configure() not called for "
				+ std::to_string(id + 1) + " threads");
		return _states[id];
	}

	template <bool GLOBAL>
	static int bound(const TSPThreadState& st) {
		if constexpr (GLOBAL)
			return _bound.value.load(std::memory_order_relaxed);
		else
			return st.best.distance();
	}

	static int bound(const TSPThreadState& st, BoundMode m) {
		return m == BoundMode::Global ? bound<true>(st) : bound<false>(st);
	}

	// _path is a full circuit (back to FIRST_NODE)
	template <bool GLOBAL>
	void record(TSPThreadState& st) {
		int d = _path.distance();
		if constexpr (GLOBAL) {
			int cur = _bound.value.load(std::memory_order_relaxed);
			while (d < cur) {
				if (_bound.value.compare_exchange_weak(cur, d,
						std::memory_order_relaxed, std::memory_order_relaxed)) {
					st.best = _path;
					return;
				}
			}
		} else {
			if (d < st.best.distance())
				st.best = _path;
		}
	}

	// The sequential branch-and-bound of tsptask-v4 (same order, same
	// pruning tests), with the bound read through bound<GLOBAL>().
	template <bool GLOBAL>
	void search(TSPThreadState& st) {
		++st.nodes;
		if (_path.distance() >= bound<GLOBAL>(st))
			return; // cannot beat the best path
		if (_path.size() == TSPPath::full()) {
			_path.push(TSPPath::FIRST_NODE); // last node = first node
			if (_path.distance() < bound<GLOBAL>(st))
				record<GLOBAL>(st);
			_path.pop();
		} else {
			for (int i=0; i<TSPPath::full(); i++) {
				if (!_path.contains(i)) {
					_path.push(i);
					if (_path.distance() < bound<GLOBAL>(st))
						search<GLOBAL>(st);
					_path.pop();
				}
			}
		}
	}

public:
	TSPTask() { _cutoff_size = TSPPath::full(); }
	~TSPTask() override = default;

	void reuse(TSPTask* task, int node) {
		_path = task->_path;
		_cutoff_size = task->_cutoff_size;
		_path.push(node);
	}

	// cutoff set, expressed as a distance from full path
	void cutoff(int c) { _cutoff_size = TSPPath::full() - c; }

	// Not thread-safe: call it before a run, never during one.
	static void configure(int threads, BoundMode mode) {
		if (threads < 1)
			throw std::invalid_argument("TSPTask::configure(): threads must be >= 1");
		_states.reset(new TSPThreadState[threads]);
		_nstates = threads;
		_mode = mode;
		_bound.value.store(INT_MAX, std::memory_order_relaxed);
	}

	static void reset_result() { configure(_nstates > 0 ? _nstates : 1, _mode); }

	static TSPPath best_path() {
		TSPPath best;
		best.maximise();
		for (int i = 0; i < _nstates; ++i)
			if (_states[i].best.distance() < best.distance())
				best = _states[i].best;
		return best;
	}

	static std::uint64_t explored_nodes() {
		std::uint64_t n = 0;
		for (int i = 0; i < _nstates; ++i)
			n += _states[i].nodes;
		return n;
	}

	static std::uint64_t explored_nodes(int thread) {
		return thread >= 0 && thread < _nstates ? _states[thread].nodes : 0;
	}

	TSPPath result() const { return best_path(); }

	// Task interface implementation: split, merge, solve, write

	int split(TaskCollection* collection) override {
		collection->clear();
		if (_path.size() >= _cutoff_size) return 0;
		TSPThreadState& st = state();
		int count = 0;
		for (int i=0; i<TSPPath::full(); i++) {
			if (!_path.contains(i)) {
				TSPTask* t = tspAllocator.reusealloc(this, i);
				if (t->_path.distance() >= bound(st, _mode)) {
					tspAllocator.reusefree(t); // cannot beat the best path
					continue;
				}
				collection->push(t);
				count ++;
			}
		}
		return count;
	}

	// Results are kept in the per-thread slots, so merging only
	// has to recycle the sub-tasks.
	void merge(TaskCollection* collection) override {
		while (collection->size()) {
			TSPTask* t = (TSPTask*) collection->pop();
			tspAllocator.reusefree(t);
		}
	}

	void solve() override {
		TSPThreadState& st = state();
		if (_mode == BoundMode::Global)
			search<true>(st);
		else
			search<false>(st);
	}

	void write(std::ostream& os) const override {
		os << "Task(c=" << _cutoff_size << ')' << _path;
	}
};

inline TSPAllocator::FreeList::~FreeList() {
	for (TSPTask* t : tasks)
		delete t;
}

inline TSPTask* TSPAllocator::reusealloc(TSPTask* task, int node) {
	std::vector<TSPTask*>& list = local().tasks;
	TSPTask* p = nullptr;
	if (list.empty()) {
		p = new TSPTask();
	} else {
		p = list.back();
		list.pop_back();
	}
	p->reuse(task, node);
	return p;
}

inline void TSPAllocator::reusefree(TSPTask* task) {
	std::vector<TSPTask*>& list = local().tasks;
	if (list.size() < MAX_CACHED)
		list.push_back(task);
	else
		delete task;
}
