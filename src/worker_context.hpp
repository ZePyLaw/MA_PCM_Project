#pragma once

/*****************************************************************
  Identity of the calling worker thread.
  ParallelTaskRunner sets it when a worker starts (0 .. threads-1).
  It stays 0 in the main thread, so sequential runners (Direct,
  Partitioned) use slot 0.
  The variable is trivially initialised, so accessing it costs a
  plain TLS load (no lazy-initialisation wrapper).
 *****************************************************************/

inline thread_local int tl_worker_id = 0;
