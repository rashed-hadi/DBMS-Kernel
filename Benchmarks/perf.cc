// DBMS - Database Management System
// Author - Rashed Hadi

#include <iomanip>
#include "perf.h"

namespace dbms_kernal {

PerformanceTest::PerformanceTest(uint32_t threads, uint32_t seconds) {
  // Initialize environment using passed in parameters and default values
  this->bench_start_barrier = false;
  this->thread_start_barrier = 0;
  this->shutdown = false;
  this->nthreads = threads;
  this->seconds = seconds;
  ncommits.resize(threads, 0);
  naborts.resize(threads, 0);
}

PerformanceTest::~PerformanceTest() {
  // Destructor - nothing needed here
}

void PerformanceTest::Run() {
  // Entrance function to run benchmarks using worker threads.
  // 1. Start threads and initialize the commit/abort stats for each thread to 0
  // 2. Wait (busy-spin) for all threads to become ready using the thread start barrier
  // 3. Allow worker threads to go ahead (toggle benchmark start barrier)
  // 4. Sleep for the benchmark duration
  // 5. Issue a 'stop' signal to all threads using the shutdown variable and join all threads

  //create worker threads and make them wait and yeild so main thread can run
  for (uint32_t i = 0; i < this->nthreads; ++i) {
    //init thread counters
    this->ncommits[i] = 0;
    this->naborts[i] = 0;
    //add thread to list
    this->workers.emplace_back(new std::thread([this, i](){
      // Run the benchmark for this thread
      this->WorkerRun(i);
    }));
  }

  // Wait for all threads to be ready
  while (thread_start_barrier.load() < nthreads) {
  }

  bench_start_barrier.store(true);
  // once we are here all ready so set start to true

  // sleep main thread for the duration of the benchmark
  std::this_thread::sleep_for(std::chrono::seconds(seconds));

  // signal threads to stop and join them
  shutdown.store(true);
  for (auto& worker_thread : workers) {
    if (worker_thread && worker_thread->joinable()) {
      worker_thread->join();
      delete worker_thread;
    }
  }
  //clear list of threads
  workers.clear();

  // 6. Show stats
  std::cout << "=====================" << std::endl;
  std::cout << "Thread,Commits/s,Aborts/s: " << std::endl;

  std::cout << std::fixed;
  std::cout << std::setprecision(3);

  uint32_t total_commits = 0, total_aborts = 0;
  for (uint32_t i = 0; i < ncommits.size(); ++i) {
    std::cout << i << "," << ncommits[i] / (float)seconds << "," << naborts[i] / (float)seconds;
    total_commits += ncommits[i];
    total_aborts += naborts[i];
    std::cout << std::endl;
  }

  std::cout << "---------------------" << std::endl;
  std::cout << "All," << total_commits / (float)seconds << "," << total_aborts / (float)seconds << std::endl;
}

}  // namespace dbms_kernal
