// DBMS - Database Management System
// Author - Rashed Hadi

#include <gflags/gflags.h>
#include <glog/logging.h>
#include <iostream>
#include <thread>

#include <Index/skiplist.h>
#include <Lock/lock_manager.h>
#include <Log/log_manager.h>
#include <Storage/buffer_manager.h>
#include <Storage/table.h>

namespace dbms_kernel {

struct PerformanceTest {
  // Constructor
  // @threads: number of benchmark worker threads
  // @seconds: benchmark duration in seconds
  PerformanceTest(uint32_t threads, uint32_t seconds);

  // Default constructor
  PerformanceTest() {}

  // Destructor
  ~PerformanceTest();

  // Virtual method interface for worker threads
  virtual void WorkerRun(uint32_t thread_id) = 0;

  // Entrance function to run a benchmark
  void Run();

  // One entry per thread to record the number of finished operations
  std::vector<uint64_t> ncommits;
  std::vector<uint64_t> naborts;

  // Benchmark start barrier: worker threads can only proceed if set to true
  std::atomic<bool> bench_start_barrier;

  // Thread start barrier: a counter of "ready-to-start" threads
  std::atomic<uint32_t> thread_start_barrier;

  // Whether the benchmark should stop and worker threads should shutdown
  std::atomic<bool> shutdown;

  // List of all worker threads
  std::vector<std::thread *> workers;

  // Number of worker threads
  uint32_t nthreads;

  // Benchmark duration in seconds
  uint32_t seconds;
};

}  // namespace dbms_kernel
