#include "perf.h"
namespace yase {

struct SkipLockedBench : public PerformanceTest {
  // A point read-only transaction
  // Returns true if committed, false otherwise
  bool TxUpdate();

  // A scan transaction
  // Returns true if committed, false otherwise
  bool TxScan();

  // Load the table to prepare for running benchmark tests
  void Load();

  // Benchmark worker function
  void WorkerRun(uint32_t thread_id) override;

  // Constructor
  SkipLockedBench();

  // Destructor
  ~SkipLockedBench();

  // Index structure
  SkipList *index;

  // Actual table structure
  Table *table;
};

}  // namespace yase

