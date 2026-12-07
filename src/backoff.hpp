#pragma once

#include <thread>

#if defined(__x86_64__) || defined(__i386__)
#include <immintrin.h>
inline void cpu_relax() noexcept { _mm_pause(); }
#else
inline void cpu_relax() noexcept {}
#endif

/*****************************************************************
  Exponential backoff, local to one thread (no shared state).
  - pause(): after a failed CAS, spin for an exponentially growing
    number of pause instructions, so that contending threads stop
    hammering the same cache line at the same moment. It only delays
    the caller: other threads are never prevented from progressing,
    so the structures using it stay lock-free.
  - idle(): when no task is available. Spin like pause() until the
    maximum is reached, then give the core away with yield(); this
    matters when there are more threads than cores (local tests).
 *****************************************************************/

class Backoff {
public:
	explicit Backoff(unsigned max_spins) noexcept : _spins(1), _max(max_spins) {}

	void pause() noexcept {
		for (unsigned i = 0; i < _spins; ++i)
			cpu_relax();
		if (_spins < _max)
			_spins <<= 1;
	}

	void idle() noexcept {
		if (_spins < _max)
			pause();
		else
			std::this_thread::yield();
	}

	void reset() noexcept { _spins = 1; }

private:
	unsigned _spins;
	unsigned _max;
};
