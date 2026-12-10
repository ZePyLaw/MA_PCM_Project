#pragma once

#include <algorithm>
#include <atomic>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <exception>
#include <iostream>
#include <stdexcept>
#include <thread>
#include <vector>

#ifdef __linux__
#include <pthread.h>
#include <sched.h>
#endif

#include "backoff.hpp"
#include "chase_lev_deque.hpp"
#include "task.hpp"
#include "work_pool.hpp"
#include "worker_context.hpp"

/*****************************************************************
  ParallelTaskRunner: a fixed pool of std::thread workers.
  Scheduler::Central uses the shared lock-free WorkPool ready stack.
  Scheduler::Stealing uses one Chase-Lev deque per worker, plus the
  shared ready stack for initial injection and bounded-deque overflow.

  Worker loop:
    f = pool.pop()
    f is a Split frame: n = split(children)
        n == 0 -> solve(), then complete(f)
        n  > 0 -> remaining = n, push the n sub-tasks as one chain,
                  sub-task 0 on top: with one thread the tasks are
                  explored in the same depth-first order as
                  DirectTaskRunner (same bounds found at the same time)
    f is a Merge frame: merge(children), then complete(f)
    no local/shared/stealable tasks and pool closed -> stop

  complete(f): recycle f; decrement the parent's `remaining`
  (acq_rel). Only the worker that brings it to 0 goes on, so merge()
  is called exactly once and after all the sub-tasks:
    - MergePolicy::Queued (default): the parent is scheduled as a
      Merge task through the selected scheduler and processed by
      whichever worker retrieves it.
    - MergePolicy::Inline: the worker calls merge() itself, then
      completes the parent (and so on up the tree). Saves one
      push/pop per split, but runs the merge outside the pool.
  When the root completes, the pool is closed (termination).

  Memory orders: `remaining` fetch_sub is acq_rel so that the merging
  worker sees the results written by every sub-task; the pool stacks
  publish frames with release/acquire (see tagged_index_stack.hpp).
 *****************************************************************/

enum class MergePolicy { Queued, Inline };
enum class Scheduler { Central, Stealing };

class ParallelTaskRunner : public TaskRunner {
public:
	using Clock = std::chrono::steady_clock;

	struct Stats {
		std::uint64_t tasks = 0;   // Split frames processed
		std::uint64_t splits = 0;  // tasks that were split
		std::uint64_t solves = 0;  // tasks solved directly
		std::uint64_t merges = 0;  // merge() calls
	};

	/*************************************************************
	  Per-worker profile (set_profiling(true); a few clock reads
	  per task, so keep it off for the reference measurements).
	  Instants, in seconds since the start of run():
	    enter  the thread starts its loop (thread creation cost)
	    first  it gets its first task          (ramp-up)
	    last   it finishes its last task       (tail = wall - last)
	    exit   it leaves the loop (pool closed)
	  Durations, in seconds:
	    split    in Task::split()
	    solve    in Task::solve()
	    push     allocating frames + pushing the sub-tasks
	    merge    in Task::merge() (Merge frames)
	    complete recycling the frame, parent counter, queued merge
	             push or inline merges
	  Counters: empty_pops (pop() found nothing: waiting for
	  work), push_retries / pop_retries (failed CAS on the shared
	  stacks: contention).
	 *************************************************************/
	struct Profile {
		double enter = 0, first = -1, last = 0, exit = 0;
		double split = 0, solve = 0, push = 0, merge = 0, complete = 0;
		std::uint64_t tasks = 0, empty_pops = 0, push_retries = 0, pop_retries = 0;
		double busy() const { return split + solve + push + merge + complete; }
	};

	static std::uint32_t default_capacity(int threads) {
		return std::max<std::uint32_t>(1u << 16, std::uint32_t(threads) * 2048u);
	}

	explicit ParallelTaskRunner(int threads,
	                            MergePolicy merge = MergePolicy::Queued,
	                            std::uint32_t capacity = 0,
	                            bool pin = false,
	                            Scheduler scheduler = Scheduler::Central)
		: _threads(check_threads(threads)),
		  _merge(merge),
		  _pin(pin),
		  _scheduler(scheduler),
		  _pool(capacity ? capacity : default_capacity(threads)),
		  _workers(threads) {
		for (Worker& w : _workers)
			w.cache.reserve(4 * WorkPool::BATCH);
		if (_scheduler == Scheduler::Stealing) {
			_deques.reserve(threads);
			for (int i = 0; i < threads; ++i)
				_deques.push_back(std::make_unique<ChaseLevDeque>());
		}
	}

	int threads() const { return _threads; }
	void set_profiling(bool on) { _profiling = on; }
	const Profile& profile(int worker) const { return _workers[worker].prof; }

	void run(Task* root) override {
		for (Worker& w : _workers) {
			w.cache.clear();
			w.stats = Stats{};
			w.prof = Profile{};
			w.victim_cursor = 0;
		}
		_pool.reset();
		for (auto& dq : _deques)
			dq->reset();

		TaskRunner::startTimer();
		_t0 = Clock::now();

		std::uint32_t r = _pool.alloc(_workers[0].cache);
		Frame& rf = _pool.frame(r);
		rf.task = root;
		rf.parent = WorkPool::NIL;
		rf.phase = Frame::Phase::Split;
		_pool.push(r);

		std::vector<std::thread> threads;
		threads.reserve(_threads);
		for (int i = 0; i < _threads; ++i)
			threads.emplace_back(&ParallelTaskRunner::worker_loop, this, i);
		for (std::thread& t : threads)
			t.join();

		TaskRunner::stopTimer();
	}

	Stats stats() const {
		Stats s;
		for (const Worker& w : _workers) {
			s.tasks += w.stats.tasks;
			s.splits += w.stats.splits;
			s.solves += w.stats.solves;
			s.merges += w.stats.merges;
		}
		return s;
	}

private:
	static constexpr unsigned IDLE_SPIN_MAX = 1u << 10;

	// Per-worker data, one cache line apart (no false sharing).
	struct alignas(64) Worker {
		WorkPool::LocalCache cache;
		Stats stats;
		Profile prof;
		std::uint32_t victim_cursor = 0;
	};

	double since_start(Clock::time_point t) const {
		return std::chrono::duration<double>(t - _t0).count();
	}
	static double seconds(Clock::time_point a, Clock::time_point b) {
		return std::chrono::duration<double>(b - a).count();
	}

	static int check_threads(int threads) {
		if (threads < 1)
			throw std::invalid_argument("ParallelTaskRunner: threads must be >= 1");
		return threads;
	}

	void worker_loop(int id) {
		tl_worker_id = id;
		if (_pin)
			pin_to_cpu(id);
		Worker& w = _workers[id];
		tl_stack_contention = StackContention{};
		if (_profiling)
			w.prof.enter = since_start(Clock::now());
		Backoff idle(IDLE_SPIN_MAX);
		try {
			for (;;) {
				std::uint32_t f = pop_work(id);
				if (f != WorkPool::NIL) {
					idle.reset();
					if (_profiling)
						process_profiled(f, w);
					else
						process(f, w);
				} else if (_pool.closed()) {
					break;
				} else {
					++w.prof.empty_pops;
					idle.idle();
				}
			}
			w.prof.push_retries = tl_stack_contention.push_retries;
			w.prof.pop_retries = tl_stack_contention.pop_retries;
			if (_profiling)
				w.prof.exit = since_start(Clock::now());
		} catch (const std::exception& e) {
			// A worker cannot report an error to the others without
			// waiting for them: stop the whole program.
			std::cerr << "worker " << id << ": " << e.what() << std::endl;
			std::abort();
		}
	}

	void process(std::uint32_t f, Worker& w) {
		Frame& fr = _pool.frame(f);

		if (fr.phase == Frame::Phase::Merge) {
			fr.task->merge(&fr.children);
			++w.stats.merges;
			complete(f, w);
			return;
		}

		++w.stats.tasks;
		fr.children.clear();
		int n = fr.task->split(&fr.children);
		if (n == 0) {
			fr.task->solve();
			++w.stats.solves;
			complete(f, w);
			return;
		}
		++w.stats.splits;
		push_subtasks(f, fr, n, w);
	}

	// Same as process(), with the time of each phase recorded.
	void process_profiled(std::uint32_t f, Worker& w) {
		Profile& p = w.prof;
		Frame& fr = _pool.frame(f);
		Clock::time_point t0 = Clock::now(), t1, t2;
		if (p.first < 0)
			p.first = since_start(t0);
		++p.tasks;

		if (fr.phase == Frame::Phase::Merge) {
			fr.task->merge(&fr.children);
			++w.stats.merges;
			t1 = Clock::now();
			p.merge += seconds(t0, t1);
			complete(f, w);
			t2 = Clock::now();
			p.complete += seconds(t1, t2);
			p.last = since_start(t2);
			return;
		}

		++w.stats.tasks;
		fr.children.clear();
		int n = fr.task->split(&fr.children);
		t1 = Clock::now();
		p.split += seconds(t0, t1);
		if (n == 0) {
			fr.task->solve();
			++w.stats.solves;
			t2 = Clock::now();
			p.solve += seconds(t1, t2);
			complete(f, w);
			Clock::time_point t3 = Clock::now();
			p.complete += seconds(t2, t3);
			p.last = since_start(t3);
			return;
		}
		++w.stats.splits;
		push_subtasks(f, fr, n, w);
		t2 = Clock::now();
		p.push += seconds(t1, t2);
		p.last = since_start(t2);
	}

	void push_subtasks(std::uint32_t f, Frame& fr, int n, Worker& w) {
		// Completion waits for every child, whether locally popped or stolen.
		fr.remaining.store(n, std::memory_order_relaxed);

		if (_scheduler == Scheduler::Stealing) {
			// Push in reverse order: the owner takes child 0 first (LIFO).
			// The final push is the last access to fr: its children may
			// complete and recycle the parent immediately after publication.
			for (int i = n - 1; i >= 0; --i) {
				std::uint32_t c = _pool.alloc(w.cache);
				Frame& cf = _pool.frame(c);
				cf.task = fr.children[i];
				cf.parent = f;
				cf.phase = Frame::Phase::Split;
				push_local(c);
			}
			return;
		}

		std::uint32_t first = WorkPool::NIL;
		std::uint32_t prev = WorkPool::NIL;
		for (int i = 0; i < n; ++i) {
			std::uint32_t c = _pool.alloc(w.cache);
			Frame& cf = _pool.frame(c);
			cf.task = fr.children[i];
			cf.parent = f;
			cf.phase = Frame::Phase::Split;
			if (prev == WorkPool::NIL)
				first = c;
			else
				_pool.frame(prev).next.store(c, std::memory_order_relaxed);
			prev = c;
		}
		// From here on, other workers may complete the sub-tasks and
		// merge or recycle `fr`: it must not be touched any more.
		_pool.push_chain(first, prev);
	}

	void complete(std::uint32_t f, Worker& w) {
		for (;;) {
			std::uint32_t p = _pool.frame(f).parent;
			_pool.release(f, w.cache);
			if (p == WorkPool::NIL) {
				_pool.close(); // the root is complete: no work left
				return;
			}
			Frame& pf = _pool.frame(p);
			if (pf.remaining.fetch_sub(1, std::memory_order_acq_rel) != 1)
				return; // other sub-tasks of p are still running
			if (_merge == MergePolicy::Queued) {
				pf.phase = Frame::Phase::Merge;
				push_local(p);
				return;
			}
			pf.task->merge(&pf.children);
			++w.stats.merges;
			f = p;
		}
	}

	// The shared WorkPool ready stack is also an overflow/injection queue.
	// It is rarely used after startup in stealing mode.
	void push_local(std::uint32_t f) {
		if (_scheduler == Scheduler::Stealing &&
		    _deques[tl_worker_id]->push_bottom(f))
			return;
		_pool.push(f);
	}

	std::uint32_t pop_work(int id) {
		if (_scheduler == Scheduler::Central)
			return _pool.pop();
		std::uint32_t f = _deques[id]->pop_bottom();
		if (f != WorkPool::NIL)
			return f;
		f = _pool.pop();
		if (f != WorkPool::NIL)
			return f;
		if (_threads < 2)
			return WorkPool::NIL;
		// Rotate victims so a suspended owner cannot hide work.
		Worker& w = _workers[id];
		const int limit = std::min(8, _threads - 1);
		for (int k = 0; k < limit; ++k) {
			int victim = (id + 1 + (w.victim_cursor++ % (_threads - 1))) % _threads;
			f = _deques[victim]->steal_top();
			if (f != WorkPool::NIL)
				return f;
		}
		return WorkPool::NIL;
	}

	// Pins worker `id` to the id-th CPU the process may use (Linux).
	// On a Xeon Phi the first 64 CPU numbers are distinct cores, so
	// this fills every core before using hyper-threads.
	static void pin_to_cpu(int id) {
#ifdef __linux__
		cpu_set_t allowed;
		CPU_ZERO(&allowed);
		if (sched_getaffinity(0, sizeof(allowed), &allowed) != 0)
			return;
		int count = CPU_COUNT(&allowed);
		if (count == 0)
			return;
		int wanted = id % count;
		for (int cpu = 0; cpu < CPU_SETSIZE; ++cpu) {
			if (!CPU_ISSET(cpu, &allowed))
				continue;
			if (wanted-- == 0) {
				cpu_set_t one;
				CPU_ZERO(&one);
				CPU_SET(cpu, &one);
				pthread_setaffinity_np(pthread_self(), sizeof(one), &one);
				return;
			}
		}
#else
		(void)id;
#endif
	}

	int _threads;
	MergePolicy _merge;
	bool _pin;
	Scheduler _scheduler;
	std::vector<std::unique_ptr<ChaseLevDeque>> _deques;
	bool _profiling = false;
	Clock::time_point _t0;
	WorkPool _pool;
	std::vector<Worker> _workers;
};
