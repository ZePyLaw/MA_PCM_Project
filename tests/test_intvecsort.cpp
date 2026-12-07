// Parallel sort with IntVecSortTask: merge() builds the result from
// the sub-task results, so it checks that merge() sees the data
// written by every sub-task, for several thread counts and both
// merge policies. The result must equal std::sort.
//
// Usage: test_intvecsort [size]   (default 200000)

#include "../src/intvecsorttask.hpp"
#include "../src/parallel_task_runner.hpp"

#include <algorithm>
#include <cstdlib>
#include <iostream>
#include <thread>
#include <vector>

int main(int argc, char** argv) {
	int size = argc > 1 ? std::atoi(argv[1]) : 200000;
	if (size < 1) size = 1;
	unsigned hw = std::thread::hardware_concurrency();
	int p = hw ? int(hw) : 4;

	IntVecSortTask original;
	original.randomize(size);
	std::vector<int> expected = original.result();
	std::sort(expected.begin(), expected.end());

	bool ok = true;
	for (MergePolicy mp : {MergePolicy::Queued, MergePolicy::Inline}) {
		for (int n : {1, 2, p, 4 * p}) {
			IntVecSortTask task = original;
			ParallelTaskRunner runner(n, mp);
			runner.run(&task);
			if (task.result() != expected) {
				std::cerr << "ERROR threads=" << n << ": result differs from std::sort\n";
				ok = false;
			} else {
				std::cout << "OK sort " << size << " ints, " << n << " threads, "
				          << (mp == MergePolicy::Queued ? "queued" : "inline")
				          << " merge, t=" << runner.duration() << "s, tasks="
				          << runner.stats().tasks << "\n";
			}
		}
	}
	std::cout << (ok ? "test_intvecsort: PASSED\n" : "test_intvecsort: FAILED\n");
	return ok ? 0 : 1;
}
