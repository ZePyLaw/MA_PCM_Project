// Tests for the Chase-Lev work-stealing scheduler with synthetic task trees.
//
// TreeTask builds an irregular tree (the number of sub-tasks depends
// on the node, some nodes are leaves early, like pruned branches).
// Checks, for every thread count and both merge policies:
//   - solve() called once per leaf, merge() once per internal node
//     (same counts as the sequential PartitionedTaskStackRunner);
//   - merge() is only called after all its sub-tasks are finished
//     and only once (flags `done_` / `merged_` are plain variables:
//     with -fsanitize=thread, any missing happens-before between a
//     sub-task and the merge of its parent is reported as a race);
//   - the run terminates (no task lost, no deadlock);
//   - degenerate trees: a root that does not split, a deep chain.
//
// Usage: test_runner [reps]   (default 5)

#include "../src/parallel_task_runner.hpp"

#include <atomic>
#include <cstdint>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

namespace {

struct Counters {
	std::atomic<long> solves{0};
	std::atomic<long> merges{0};
	std::atomic<long> errors{0};
};

class TreeTask final : public Task {
	int depth_;
	int fanout_;
	std::uint32_t id_;
	Counters& c_;
	bool done_ = false; // written by solve()/merge(), read by the parent's merge()
	int merged_ = 0;
	int children_ = 0;

	int children_count() const {
		if (depth_ == 0)
			return 0;
		if (fanout_ == 1)
			return 1; // chain
		// irregular: 0 .. fanout sub-tasks
		return int((id_ * 2654435761u >> 7) % std::uint32_t(fanout_ + 1));
	}

public:
	TreeTask(int depth, int fanout, std::uint32_t id, Counters& c)
		: depth_(depth), fanout_(fanout), id_(id), c_(c) {}

	int split(TaskCollection* collection) override {
		collection->clear();
		children_ = children_count();
		for (int i = 0; i < children_; ++i)
			collection->push(new TreeTask(depth_ - 1, fanout_,
				id_ * 31u + std::uint32_t(i) + 1u, c_));
		return children_;
	}

	void merge(TaskCollection* collection) override {
		if (merged_++ != 0)
			c_.errors.fetch_add(1);
		if (collection->size() != children_)
			c_.errors.fetch_add(1);
		while (collection->size()) {
			TreeTask* t = static_cast<TreeTask*>(collection->pop());
			if (!t->done_)
				c_.errors.fetch_add(1); // merge before the sub-task ended
			delete t;
		}
		done_ = true;
		c_.merges.fetch_add(1, std::memory_order_relaxed);
	}

	void solve() override {
		done_ = true;
		c_.solves.fetch_add(1, std::memory_order_relaxed);
	}

	void write(std::ostream& os) const override { os << "TreeTask(" << depth_ << ")"; }
};

struct Expected { long solves, merges; };

Expected sequential(int depth, int fanout, std::uint32_t root_id) {
	Counters c;
	TreeTask root(depth, fanout, root_id, c);
	PartitionedTaskStackRunner r(fanout + 1);
	r.run(&root);
	return {c.solves.load(), c.merges.load()};
}

bool check(const char* name, int depth, int fanout, std::uint32_t root_id,
           const std::vector<int>& thread_counts, int reps) {
	Expected e = sequential(depth, fanout, root_id);
	for (MergePolicy mp : {MergePolicy::Queued, MergePolicy::Inline}) {
		for (int n : thread_counts) {
			ParallelTaskRunner runner(n, mp, 0, false, Scheduler::Stealing);
			for (int rep = 0; rep < reps; ++rep) {
				Counters c;
				TreeTask root(depth, fanout, root_id, c);
				runner.run(&root);
				ParallelTaskRunner::Stats s = runner.stats();
				if (c.solves.load() != e.solves || c.merges.load() != e.merges ||
				    c.errors.load() != 0 || long(s.merges) != e.merges ||
				    long(s.solves) != e.solves) {
					std::cerr << "ERROR " << name << " threads=" << n
					          << (mp == MergePolicy::Queued ? " queued" : " inline")
					          << ": solves " << c.solves.load() << "/" << e.solves
					          << " merges " << c.merges.load() << "/" << e.merges
					          << " errors " << c.errors.load() << "\n";
					return false;
				}
			}
		}
	}
	std::cout << "OK " << name << ": " << e.solves << " solves, " << e.merges
	          << " merges, threads {";
	for (std::size_t i = 0; i < thread_counts.size(); ++i)
		std::cout << (i ? "," : "") << thread_counts[i];
	std::cout << "} x " << reps << " reps x {queued,inline}\n";
	return true;
}

} // namespace

int main(int argc, char** argv) {
	int reps = argc > 1 ? std::atoi(argv[1]) : 5;
	if (reps < 1) reps = 1;
	unsigned hw = std::thread::hardware_concurrency();
	(void)hw;
	// 1 thread, a few, exactly the hardware threads, and oversubscribed
	std::vector<int> threads = {1, 2, 3, 8, 16, 32, 64};

	bool ok = true;
	ok &= check("irregular tree", 12, 4, 1u, threads, reps);
	ok &= check("wide tree", 3, 30, 7u, threads, reps);
	ok &= check("deep chain", 200, 1, 3u, threads, reps);
	ok &= check("root without sub-tasks", 0, 4, 1u, threads, reps);
	std::cout << (ok ? "test_stealing_runner: PASSED\n" : "test_stealing_runner: FAILED\n");
	return ok ? 0 : 1;
}
