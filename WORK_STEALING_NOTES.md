# Experimental Chase-Lev scheduler (branch feature/alex-work-stealing)

This is a **trial**, not a benchmarked optimization or a formally verified implementation.
It preserves Maxime's central scheduler and adds a separate mode for comparisons.

## What changed

- `src/chase_lev_deque.hpp`: bounded owner-bottom / thief-top deque, with an atomic slot array.
- `ParallelTaskRunner`: `Scheduler::Stealing` uses one deque per worker; the original shared ready stack remains a fallback and entry point for the root frame.
- `src/main.cpp`: `-m stealing` chooses Chase-Lev; `-m parallel` remains the original central stack.
- `tests/test_chase_lev.cpp`: 100,000 unique jobs, one owner and six thieves.
- `tests/test_stealing_runner.cpp`: synthetic trees with both merge policies.

## Verify locally

```sh
make -j8 all
make test-stealing
./build/tsp data/dj11.tsp -n 11 -m stealing -t 8 -d 5 -e 3014
./build/tsp data/dj11.tsp -n 11 -m parallel -t 8 -d 5 -e 3014
```

On the reserved Xeon Phi, compare **on the same instance**, with `-b global`,
`-g queued`, `-e` set to the known optimum, identical compiler flags, and
minimum three repetitions. Run 64, 128 and 256 workers at depths 4, 5 and 6.
The original 15-city test is too short for a final 10–15 minute sequential baseline.
Do not run long benchmarks unless you have an exclusive reservation.

## Constraints and outstanding work

- The deque uses a preallocated power-of-two ring of 8,192 indices per worker.
  When full, the frame is pushed to the existing shared stack; no work is dropped.
- WorkPool and frame recycling are unchanged. No allocation occurs in deque operations.
- `push_bottom` and `pop_bottom` may only be called by the owner, and all workers
  may call `steal_top`. The root frame is injected through the old shared ready stack.
- Last-item races use CAS on `top`; other operations use atomic publication and fences.
- The existing `push_retries`/`pop_retries` profile columns do not count deque
  steals and are **not directly comparable** between `parallel` and `stealing`.
- Passing functional tests and sanitizers does not prove correctness. The
  fixed-size deque, memory orders, fallbacks, 256-thread pressure and memory
  reclamation deserve independent review before merging.

## References

- Lê, Pop, Cohen, Zappa Nardelli (2013), Correct and Efficient Work-Stealing for Weak Memory Models.
- Chase & Lev (2005), Dynamic Circular Work-Stealing Deque.
