#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <exception>
#include <fstream>
#include <iostream>
#include <memory>
#include <string>
#include <thread>
#include <vector>

#include "parallel_task_runner.hpp"
#include "tsptask.hpp"

/*****************************************************************
  Solves a TSP problem by branch-and-bound.

  Usage: tsp <file.tsp> [options]
    -n N      keep the first N cities of the file (default: all, <= 32)
    -m MODE   direct | partitioned | parallel | stealing | all  (default: all)
              direct      DirectTaskRunner (sequential reference)
              partitioned PartitionedTaskStackRunner (sequential split)
              parallel    ParallelTaskRunner (shared lock-free pool)
              stealing    ParallelTaskRunner (per-worker Chase-Lev deques)
              all         the three, results compared
    -t T      worker threads for parallel (default: hardware threads)
    -d D      split depth: the first D levels of the tree are split
              into tasks, deeper levels are solved sequentially
              (TSPTask::cutoff(N-1-D)); default 3
    -b B      global | thread: one bound for the program, or one per
              thread (default: global)
    -g G      queued | inline: merge executed as a task taken from
              the pool, or directly by the last sub-task (default:
              queued)
    -e DIST   expected length of the shortest circuit; every run is
              checked against it (default: the direct run, if any)
    -r R      repetitions (default 1)
    -p        pin worker i to the i-th allowed CPU (Linux)
    -k K      frame capacity of the pool (default: automatic)
    -P FILE   profile the parallel runs: print a `prof` summary line
              (where the time goes, see print_profile()) and write one
              line per worker to FILE (`-` = summary only)
    -q        print only CSV lines
    -H        print the CSV header and exit

  Every run prints one CSV line (see csv_header()). The measured time
  goes from the creation of the threads to the end of the resolution,
  after the file is read and the distance matrix computed.
  Exit status: 0 = ok, 1 = usage or runtime error, 2 = wrong result.
 *****************************************************************/

namespace {

struct Options {
	std::string file;
	int cities = 0; // 0: all
	std::string mode = "all";
	int threads = 0; // 0: hardware threads
	int depth = 3;
	BoundMode bound = BoundMode::Global;
	MergePolicy merge = MergePolicy::Queued;
	long expected = -1;
	int reps = 1;
	bool pin = false;
	long capacity = 0;
	bool quiet = false;
	std::string profile; // empty: no profiling
};

const char* csv_header() {
	return "csv,mode,file,cities,threads,depth,bound,merge,pin,rep,"
	       "time_s,distance,check,nodes,tasks,splits,solves,merges";
}

[[noreturn]] void usage(const char* prog, const std::string& error = "") {
	if (!error.empty())
		std::cerr << "error: " << error << "\n";
	std::cerr << "Usage: " << prog << " <file.tsp> [-n cities] [-m direct|partitioned|parallel|stealing|all]\n"
	          << "       [-t threads] [-d depth] [-b global|thread] [-g queued|inline]\n"
	          << "       [-e expected] [-r reps] [-p] [-k capacity] [-P file|-] [-q] [-H]\n";
	std::exit(1);
}

long parse_long(const char* prog, const char* s, const char* what, long lo, long hi) {
	char* end = nullptr;
	long v = std::strtol(s, &end, 10);
	if (*s == '\0' || *end != '\0' || v < lo || v > hi)
		usage(prog, std::string(what) + " must be an integer between "
			+ std::to_string(lo) + " and " + std::to_string(hi));
	return v;
}

Options parse(int argc, char** argv) {
	Options o;
	const char* prog = argv[0];
	for (int i = 1; i < argc; ++i) {
		std::string a = argv[i];
		auto value = [&](const char* what) -> const char* {
			if (i + 1 >= argc)
				usage(prog, std::string("missing value for ") + what);
			return argv[++i];
		};
		if (a == "-H") {
			std::cout << csv_header() << "\n";
			std::exit(0);
		} else if (a == "-n") {
			o.cities = int(parse_long(prog, value("-n"), "cities", 1, TSPPath::MAX_GRAPH));
		} else if (a == "-m") {
			o.mode = value("-m");
			if (o.mode != "direct" && o.mode != "partitioned" && o.mode != "parallel" && o.mode != "stealing" && o.mode != "all")
				usage(prog, "unknown mode " + o.mode);
		} else if (a == "-t") {
			o.threads = int(parse_long(prog, value("-t"), "threads", 1, 4096));
		} else if (a == "-d") {
			o.depth = int(parse_long(prog, value("-d"), "depth", 0, TSPPath::MAX_GRAPH));
		} else if (a == "-b") {
			std::string b = value("-b");
			if (b == "global") o.bound = BoundMode::Global;
			else if (b == "thread") o.bound = BoundMode::PerThread;
			else usage(prog, "unknown bound " + b);
		} else if (a == "-g") {
			std::string g = value("-g");
			if (g == "queued") o.merge = MergePolicy::Queued;
			else if (g == "inline") o.merge = MergePolicy::Inline;
			else usage(prog, "unknown merge policy " + g);
		} else if (a == "-e") {
			o.expected = parse_long(prog, value("-e"), "expected", 0, INT_MAX);
		} else if (a == "-r") {
			o.reps = int(parse_long(prog, value("-r"), "reps", 1, 1000));
		} else if (a == "-p") {
			o.pin = true;
		} else if (a == "-k") {
			o.capacity = parse_long(prog, value("-k"), "capacity", 1024, 0x7FFFFFFFL);
		} else if (a == "-P") {
			o.profile = value("-P");
		} else if (a == "-q") {
			o.quiet = true;
		} else if (!a.empty() && a[0] == '-') {
			usage(prog, "unknown option " + a);
		} else if (o.file.empty()) {
			o.file = a;
		} else {
			usage(prog, "more than one file given");
		}
	}
	if (o.file.empty())
		usage(prog);
	if (o.threads == 0) {
		unsigned hw = std::thread::hardware_concurrency();
		o.threads = hw ? int(hw) : 1;
	}
	return o;
}

struct Run {
	const char* mode;
	int threads;
	double time;
	TSPPath best;
	std::uint64_t nodes;
	ParallelTaskRunner::Stats stats;
};

// Returns false if the result is wrong.
bool report(const Options& o, int cities, int rep, const Run& r, long expected) {
	const char* check = "na";
	bool ok = true;
	if (expected >= 0) {
		ok = (r.best.distance() == expected);
		check = ok ? "ok" : "MISMATCH";
	}
	if (!o.quiet) {
		std::cout << r.mode << " (" << r.threads << " thr): " << r.best
		          << " t:" << r.time << " nodes:" << r.nodes;
		if (r.stats.tasks)
			std::cout << " tasks:" << r.stats.tasks << " s:" << r.stats.solves
			          << "/" << r.stats.splits;
		std::cout << std::endl;
	}
	std::cout << "csv," << r.mode << ',' << o.file << ',' << cities << ','
	          << r.threads << ',' << o.depth << ',' << to_string(o.bound) << ','
	          << (o.merge == MergePolicy::Queued ? "queued" : "inline") << ','
	          << (o.pin ? 1 : 0) << ',' << rep << ',' << r.time << ','
	          << r.best.distance() << ',' << check << ',' << r.nodes << ','
	          << r.stats.tasks << ',' << r.stats.splits << ',' << r.stats.solves
	          << ',' << r.stats.merges << std::endl;
	if (!ok)
		std::cerr << "MISMATCH: " << r.mode << " found " << r.best.distance()
		          << ", expected " << expected << "\n";
	return ok;
}

/*****************************************************************
  Profile summary of one parallel run (one `prof` CSV line).
  For every worker, the wall time W splits exactly into
    startup  from the start of run() to its first task (thread
             creation + waiting for the first tasks to appear)
    busy     inside tasks (split + solve + push + merge + complete)
    middle   waiting for work between its first and last task
    tail     from its last task to the end (waiting for the others)
  Columns (percentages of threads x W, or of the total busy time):
    startup% busy% middle% tail%       -> where the time goes
    split% solve% push% merge% complete% (of busy) -> task overhead
    spawn_ms     when the last thread started its loop
    first_ms     median time until a worker gets its first task
    imbalance    max(busy) / mean(busy) over the workers
    retries/task failed CAS per task (contention on the stacks)
    empty/thread pops that found nothing, per thread
    Mnodes/s     explored nodes per second of solve(), per thread:
                 compared with 1 thread, a lower value means each
                 thread computes slower (shared cores, false sharing,
                 memory) rather than waiting
 *****************************************************************/
const char* profile_header() {
	return "prof,threads,depth,pin,wall_s,startup%,busy%,middle%,tail%,"
	       "split%,solve%,push%,merge%,complete%,spawn_ms,first_ms,"
	       "imbalance,retries/task,empty/thread,Mnodes/s";
}

void print_profile(const Options& o, const ParallelTaskRunner& r, std::ofstream* out, int rep) {
	const int t = r.threads();
	const double wall = r.duration();
	double startup = 0, busy = 0, middle = 0, tail = 0;
	double split = 0, solve = 0, push = 0, merge = 0, complete = 0;
	double spawn = 0, max_busy = 0;
	std::uint64_t tasks = 0, retries = 0, empty = 0, nodes = 0;
	std::vector<double> firsts;
	for (int i = 0; i < t; ++i) {
		const ParallelTaskRunner::Profile& p = r.profile(i);
		const double b = p.busy();
		const double first = p.first < 0 ? p.exit : p.first;
		const double last = p.first < 0 ? p.exit : p.last;
		startup += first;
		busy += b;
		middle += std::max(0.0, (last - first) - b);
		tail += wall - last;
		split += p.split; solve += p.solve; push += p.push;
		merge += p.merge; complete += p.complete;
		spawn = std::max(spawn, p.enter);
		max_busy = std::max(max_busy, b);
		firsts.push_back(first);
		tasks += p.tasks;
		retries += p.push_retries + p.pop_retries;
		empty += p.empty_pops;
		const std::uint64_t ni = TSPTask::explored_nodes(i);
		nodes += ni;
		if (out)
			*out << rep << ',' << t << ',' << o.depth << ',' << (o.pin ? 1 : 0) << ','
			     << i << ',' << p.enter << ',' << p.first << ',' << p.last << ','
			     << p.exit << ',' << p.split << ',' << p.solve << ',' << p.push << ','
			     << p.merge << ',' << p.complete << ',' << p.tasks << ','
			     << p.empty_pops << ',' << p.push_retries << ',' << p.pop_retries
			     << ',' << ni << '\n';
	}
	std::sort(firsts.begin(), firsts.end());
	const double total = wall * t;
	auto pct = [](double x, double of) { return of > 0 ? 100.0 * x / of : 0.0; };
	std::cout << "prof," << t << ',' << o.depth << ',' << (o.pin ? 1 : 0) << ','
	          << wall << ',' << pct(startup, total) << ',' << pct(busy, total) << ','
	          << pct(middle, total) << ',' << pct(tail, total) << ','
	          << pct(split, busy) << ',' << pct(solve, busy) << ',' << pct(push, busy) << ','
	          << pct(merge, busy) << ',' << pct(complete, busy) << ','
	          << spawn * 1e3 << ',' << firsts[firsts.size() / 2] * 1e3 << ','
	          << (busy > 0 ? max_busy / (busy / t) : 0) << ','
	          << (tasks ? double(retries) / double(tasks) : 0) << ','
	          << double(empty) / t << ','
	          << (solve > 0 ? double(nodes) / solve / 1e6 : 0) << std::endl;
}

} // namespace

int main(int argc, char** argv) {
	Options o = parse(argc, argv);

	try {
		// on the heap: TSPPath keeps a pointer to it in a static member
		auto graph = std::make_unique<TSPGraph>(o.file);
		if (o.cities > 0) {
			if (o.cities > graph->size())
				usage(argv[0], "the file has only " + std::to_string(graph->size()) + " cities");
			graph->resize(o.cities);
		}
		TSPPath::setup(graph.get()); // throws if more than MAX_GRAPH cities
		const int n = graph->size();
		if (o.depth > n - 1)
			o.depth = n - 1;
		const int cutoff = n - 1 - o.depth; // split while path size <= depth

		const bool direct = (o.mode == "direct" || o.mode == "all");
		const bool partit = (o.mode == "partitioned" || o.mode == "all");
		const bool stealing = (o.mode == "stealing");
		const bool parallel = (o.mode == "parallel" || o.mode == "all" || stealing);

		if (o.quiet == false)
			std::cout << "# " << o.file << ": " << n << " cities, depth " << o.depth
			          << ", bound " << to_string(o.bound) << ", "
			          << (parallel ? std::to_string(o.threads) + " threads" : "sequential")
			          << std::endl;

		// Built once, outside the measured time (allocates the pool).
		std::unique_ptr<ParallelTaskRunner> runner;
		if (parallel) {
			runner = std::make_unique<ParallelTaskRunner>(o.threads, o.merge,
				std::uint32_t(o.capacity), o.pin,
				stealing ? Scheduler::Stealing : Scheduler::Central);
			runner->set_profiling(!o.profile.empty());
		}
		std::unique_ptr<std::ofstream> profile_out;
		if (parallel && !o.profile.empty()) {
			std::cout << profile_header() << std::endl;
			if (o.profile != "-") {
				profile_out = std::make_unique<std::ofstream>(o.profile);
				if (!*profile_out)
					throw std::runtime_error("cannot write " + o.profile);
				*profile_out << "rep,threads,depth,pin,worker,enter,first,last,exit,"
				                "split,solve,push,merge,complete,tasks,empty_pops,"
				                "push_retries,pop_retries,nodes\n";
			}
		}

		long expected = o.expected;
		bool all_ok = true;

		for (int rep = 1; rep <= o.reps; ++rep) {
			if (direct) {
				TSPTask::configure(1, BoundMode::Global);
				TSPTask task;
				DirectTaskRunner r;
				r.run(&task);
				Run run{"direct", 1, r.duration(), task.result(),
				        TSPTask::explored_nodes(), {}};
				if (expected < 0)
					expected = run.best.distance();
				all_ok &= report(o, n, rep, run, expected);
			}
			if (partit) {
				TSPTask::configure(1, o.bound);
				TSPTask task;
				task.cutoff(cutoff);
				PartitionedTaskStackRunner r(TSPPath::MAX_GRAPH);
				r.run(&task);
				ParallelTaskRunner::Stats s;
				s.tasks = std::uint64_t(r.splits() + r.solves());
				s.splits = std::uint64_t(r.splits());
				s.solves = std::uint64_t(r.solves());
				s.merges = s.splits;
				Run run{"partitioned", 1, r.duration(), task.result(),
				        TSPTask::explored_nodes(), s};
				all_ok &= report(o, n, rep, run, expected);
			}
			if (parallel) {
				TSPTask::configure(o.threads, o.bound);
				TSPTask task;
				task.cutoff(cutoff);
				runner->run(&task);
				Run run{stealing ? "stealing" : "parallel", o.threads, runner->duration(), task.result(),
				        TSPTask::explored_nodes(), runner->stats()};
				all_ok &= report(o, n, rep, run, expected);
				if (!o.profile.empty())
					print_profile(o, *runner, profile_out.get(), rep);
			}
		}
		return all_ok ? 0 : 2;
	} catch (const std::exception& e) {
		std::cerr << "error: " << e.what() << "\n";
		return 1;
	}
}
