// DBMS - Database Management System
// Author - Rashed Hadi

#include "perf.h"
namespace dbms_kernal {

struct SkipLockedBench : public PerformanceTest {
  // A point read-only transaction
  bool TxUpdate();

  // A scan transaction
  bool TxScan();

  // Load the table to prepare for running benchmark tests
  void Load();

  // Benchmark worker function
  // @thread_id: id of thread to run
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

}  // namespace dbms_kernal

