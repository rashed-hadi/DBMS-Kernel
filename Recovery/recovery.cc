// DBMS - Database Management System
// Author - Rashed Hadi

#include "Recovery/recovery.h"
#include "Log/log_manager.h"

namespace yase {

RecoveryManager *RecoveryManager::instance = nullptr;

RecoveryManager::RecoveryManager() {}

RecoveryManager::~RecoveryManager() {}

// fill out transaction map by reading old log
void RecoveryManager::Analyze() {

  LogManager *lm = LogManager::Get();

  uint64_t offset = 0;
  uint64_t next_offset = 0;

  // loop over records adding to the tx map
  LogRecord *curr_record = lm->ReadRecord(offset, &next_offset);
  while (curr_record != nullptr) {
    // get the type and tid
    LogRecord::Type curr_type = curr_record->type;
    uint64_t curr_tid = curr_record->tid;

    // if not in map, insert as InFlight
    if (tx_table.count(curr_tid) == 0) {
      tx_table[curr_tid] = InFlight;
    }

    // if a commit record update map
    if (curr_type == LogRecord::Commit) {
      tx_table[curr_tid] = Commited;
    }

    // if a end record update map
    if (curr_type == LogRecord::End) {
      tx_table[curr_tid] = Ended;
    }

    // free the heap-allocated record before moving to next
    delete[] curr_record;

    // get next record
    curr_record = lm->ReadRecord(next_offset, &next_offset);
  }
}

void RecoveryManager::Redo() {}

void RecoveryManager::Undo() {}

}  // namespace yase
