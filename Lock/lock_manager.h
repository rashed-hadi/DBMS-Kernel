// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once
#include <algorithm>
#include <atomic>
#include <condition_variable>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

#include <Include/types.h>

namespace dbms_kernel {

struct LockRequest {
  enum Mode {
    // Lock modes
    NL, // Not locked
    XL, // Exclusive lock
    SH, // Shared lock
  };

  // Requested mode
  uint64_t mode;

  // The transaction that's requesting the lock
  Transaction *requester;

  // Whethert the lock is granted to [requester]
  std::atomic<bool> granted;

  LockRequest() : mode(Mode::NL), requester(nullptr), granted(false) {}
  explicit LockRequest(Transaction *t)
      : mode(Mode::NL), requester(t), granted(false) {}
  LockRequest(Transaction *t, Mode m, bool granted)
      : mode(m), requester(t), granted(granted) {}
  ~LockRequest() {}
};

struct LockHead {
  // Current mode of the lock
  LockRequest::Mode current_mode;

  // Request queue
  std::list<LockRequest> requests;

  // Latch protecting the lock head (inluding the request queue)
  std::mutex latch;

  std::condition_variable cv;

  LockHead() : current_mode(LockRequest::Mode::NL) {}
  ~LockHead() {}
};

struct LockManager {
  static LockManager *instance;

  inline static LockManager *Get() { return instance; }
  inline static void Initialize() { LockManager::instance = new LockManager; }
  inline static void Uninitialize() {
    delete LockManager::instance;
    LockManager::instance = nullptr;
  }

  LockManager() {}
  LockManager(LockManager const &) = delete;
  void operator=(LockManager const &) = delete;
  ~LockManager();
  inline std::unordered_map<uint64_t, LockHead *> &GetLockTableRef() {
    return lock_table;
  }

  // Request to lock a record
  // @tx: the transaction that is trying to lock a record
  // @rid: reference to the RID of the record to be locked
  // @mode: requested lock mode, must be XL or SH
  // @try_lock: behave like a try lock if true
  bool AcquireLock(Transaction *tx, RID &rid, LockRequest::Mode mode,
                   bool try_lock);

  // Release a lock being held by the calling transaction
  // @tx: the transaction that is trying to release the lock on a record
  // @rid: reference to the RID of the locked record
  bool ReleaseLock(Transaction *tx, RID &rid);

  // Lock table that maps RIDs (RID.value) to lock heads
  std::unordered_map<uint64_t, LockHead *> lock_table;

  // Latch protecting the lock table
  std::mutex latch;
};

}  // namespace dbms_kernel
