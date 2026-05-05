// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include <yase_internal.h>
#include "Log/log_manager.h"

namespace yase {

struct RecoveryManager {

  static RecoveryManager *instance;

  RecoveryManager();
  ~RecoveryManager();

  inline static void Initialize() {
    RecoveryManager::instance = new RecoveryManager();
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

  // Roll back all operations belonging to transactions with no commit or end record.
  void Undo();
};

} // namespace yase
