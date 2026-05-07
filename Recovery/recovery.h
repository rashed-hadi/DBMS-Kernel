// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include "Log/log_manager.h"
#include "Storage/buffer_manager.h"
#include <unordered_map>
#include <Include/types.h>

namespace dbms_kernal {

struct RecoveryManager {

  static RecoveryManager *instance;

  // enum to track transaction state
  enum TxState { InFlight, Commited, Ended };

  // transaction table to map status
  std::unordered_map<uint64_t, TxState> tx_table;

  RecoveryManager();
  ~RecoveryManager();

  inline static void Initialize() {
    RecoveryManager::instance = new RecoveryManager();
    instance->Analyze();
    instance->Redo();
    instance->Undo();
    BufferManager::Get()->FlushAllDirtyPages();
    LogManager::Get()->TruncateLog();
  }
  inline static void Uninitialize() {
    delete instance;
    instance = nullptr;
  }
  inline static RecoveryManager *Get() { return instance; }

  // Scan the log and build the transaction table: which transactions
  // committed, aborted, or were in-flight at the time of the crash.
  void Analyze();

  // Replay all operations belonging to committed transactions.
  void Redo();

  // Roll back all operations belonging to transactions with no commit or end
  // record.
  void Undo();
};

}  // namespace dbms_kernal
