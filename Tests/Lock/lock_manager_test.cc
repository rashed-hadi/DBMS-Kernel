// DBMS Kernel
// Author - Rashed Hadi

#include <assert.h>
#include <atomic>
#include <thread>
#include <vector>

#include <Lock/lock_manager.h>
#include <Log/log_manager.h>
#include <Storage/table.h>
#include <Include/types.h>

#include <glog/logging.h>
#include <gtest/gtest.h>

namespace dbms_kernel {

class LockManagerTests : public ::testing::Test {
 protected:
  LockManager *lockmgr;

  void SetUp() override {
    lockmgr = nullptr;
  }

  void TearDown() override {
    LockManager::Uninitialize();
  }

  void NewLockManager() {
    LockManager::Initialize();
    lockmgr = LockManager::Get();
    ASSERT_TRUE(lockmgr);
  }
};

// ------------
// Construction
// ------------

// Uninitialize with an active lock entry does not crash; Get() returns nullptr afterward
TEST_F(LockManagerTests, UninitializeWithActiveLocks) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);

  // Acquire a lock so the lock table has a live LockHead entry
  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);
  ASSERT_EQ(lockmgr->GetLockTableRef().size(), 1);
  ASSERT_EQ(lockmgr->GetLockTableRef()[rid.value]->current_mode, LockRequest::XL);

  // Uninitialize while the lock is still held — must not crash
  LockManager::Uninitialize();

  // Singleton must be gone
  ASSERT_EQ(LockManager::Get(), nullptr);
}

// TID 0 is reserved for system operations (e.g. Table's initial AllocatePage);
// no real Transaction should ever be assigned timestamp 0, regardless of how
// many transactions were created earlier in the process
TEST_F(LockManagerTests, TimestampNeverZero) {
  Transaction t;
  ASSERT_NE(t.GetTimestamp(), (uint64_t)0);
}

// ------------
// AcquireLock
// ------------

// A single transaction acquires and releases 1000 exclusive locks,
// verifying queue and mode at each step
TEST_F(LockManagerTests, SingleRequesterXL) {
  NewLockManager();

  // Create transactions to acquire and release locks
  Transaction t;

  // Fake RIDs
  std::vector<RID> rids;
  uint64_t kRids = 1000;
  for (uint64_t i = 0; i < kRids; ++i) {
    rids.emplace_back(i + 1);
  }

  // Acquire
  for (uint32_t i = 0; i < rids.size(); ++i) {
    bool acquired = lockmgr->AcquireLock(&t, rids[i], LockRequest::Mode::XL, false);
    ASSERT_TRUE(acquired);

    // Check lock head and queue status
    auto &lh = *lockmgr->GetLockTableRef()[rids[i].value];
    ASSERT_EQ(lh.current_mode, LockRequest::XL);
    ASSERT_EQ(lh.requests.size(), 1);
    ASSERT_EQ(lh.requests.front().mode, LockRequest::XL);
    ASSERT_EQ(lh.requests.front().requester, &t);
    ASSERT_TRUE(lh.requests.front().granted);
  }

  // Release
  for (uint32_t i = 0; i < rids.size(); ++i) {
    //reaquire same lock should return true right away
    bool acquired = lockmgr->AcquireLock(&t, rids[i], LockRequest::Mode::XL, false);
    ASSERT_TRUE(acquired);
    lockmgr->ReleaseLock(&t, rids[i]);

    // Check lock head and queue status
    auto &lh = *lockmgr->GetLockTableRef()[rids[i].value];
    ASSERT_EQ(lh.current_mode, LockRequest::NL);
    ASSERT_EQ(lh.requests.size(), 0);
  }
}

// A single transaction acquires and releases 1000 shared locks, verifying queue and
// mode at each step
TEST_F(LockManagerTests, SingleRequesterSH) {
  NewLockManager();

  // Create transactions to acquire and release locks
  Transaction t;

  // Fake RIDs
  std::vector<RID> rids;
  uint64_t kRids = 1000;
  for (uint64_t i = 0; i < kRids; ++i) {
    rids.emplace_back(i + 1);
  }

  // Acquire
  for (uint32_t i = 0; i < rids.size(); ++i) {
    bool acquired = lockmgr->AcquireLock(&t, rids[i], LockRequest::Mode::SH, false);
    ASSERT_TRUE(acquired);

    // Check lock head and queue status
    auto &lh = *lockmgr->GetLockTableRef()[rids[i].value];
    ASSERT_EQ(lh.current_mode, LockRequest::SH);
    ASSERT_EQ(lh.requests.size(), 1);
    ASSERT_EQ(lh.requests.front().mode, LockRequest::SH);
    ASSERT_EQ(lh.requests.front().requester, &t);
    ASSERT_TRUE(lh.requests.front().granted);
  }

  // Release
  for (uint32_t i = 0; i < rids.size(); ++i) {
    // request the same lock should grant
    bool acquired = lockmgr->AcquireLock(&t, rids[i], LockRequest::Mode::SH, false);
    ASSERT_TRUE(acquired);
    lockmgr->ReleaseLock(&t, rids[i]);

    // Check lock head and queue status
    auto &lh = *lockmgr->GetLockTableRef()[rids[i].value];
    ASSERT_EQ(lh.current_mode, LockRequest::NL);
    ASSERT_EQ(lh.requests.size(), 0);
  }
}

// Ten transactions all acquire a shared lock on the same RID; all should be granted simultaneously
TEST_F(LockManagerTests, MultipleSH) {
  NewLockManager();

  // Create 10 transactions
  Transaction tx[10];

  // Fake RIDs
  std::vector<RID> rids;
  uint64_t kRids = 2;
  for (uint64_t i = 0; i < kRids; ++i) {
    rids.emplace_back(i + 1);
  }

  // Acquire
  for (auto &rid : rids) {
    for (auto &t : tx) {
      bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::SH, false);
      ASSERT_TRUE(acquired);
    }
  }

  // Check lock head and queue status
  auto &lt = lockmgr->GetLockTableRef();
  for (auto &rid : rids) {
    auto *lh = lt[rid.value];
    ASSERT_NE(lh, nullptr);
    ASSERT_EQ(lh->current_mode, LockRequest::SH);
    ASSERT_EQ(lh->requests.size(), 10);
    for (auto it = lh->requests.begin(); it != lh->requests.end(); it++) {
      ASSERT_TRUE(it->granted);
      ASSERT_EQ(it->mode, LockRequest::SH);
    }
  }

  // Release
  for (auto &rid : rids) {
    for (auto &t : tx) {
      bool success = lockmgr->ReleaseLock(&t, rid);
      ASSERT_TRUE(success);
    }
  }
}

// Acquiring the same SH lock twice by the same transaction should succeed without blocking
TEST_F(LockManagerTests, AlreadyAcquired) {
  NewLockManager();

  Transaction t;

  // Fake RID
  RID rid(0xbeef);

  // T1 acquires in S mode
  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // Do it again
  acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);
}

// Acquiring the same XL lock twice by the same transaction returns true; queue has exactly 1 entry
TEST_F(LockManagerTests, AlreadyAcquiredXL) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);

  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);
  ASSERT_EQ(lockmgr->GetLockTableRef()[rid.value]->requests.size(), 1);

  // Re-acquire same XL lock — idempotent, must not add a second entry
  acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);
  ASSERT_EQ(lockmgr->GetLockTableRef()[rid.value]->requests.size(), 1);
}

// AcquireLock returns false when transaction pointer is null
TEST_F(LockManagerTests, AcquireLock_NullTx) {
  NewLockManager();

  RID rid(0xbeef);
  bool acquired = lockmgr->AcquireLock(nullptr, rid, LockRequest::Mode::XL, false);
  ASSERT_FALSE(acquired);
}

// AcquireLock returns false when RID is default-constructed (kInvalidValue)
TEST_F(LockManagerTests, AcquireLock_InvalidRID) {
  NewLockManager();

  Transaction t;
  RID invalid_rid;  // default constructor sets value = kInvalidValue
  ASSERT_FALSE(invalid_rid.IsValid());

  bool acquired = lockmgr->AcquireLock(&t, invalid_rid, LockRequest::Mode::XL, false);
  ASSERT_FALSE(acquired);
}

// try_lock=true grants the lock immediately when the RID has no existing holders
TEST_F(LockManagerTests, TryLock_GrantedWhenFree) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);

  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, true);
  ASSERT_TRUE(acquired);

  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_TRUE(lh->requests.front().granted);
  ASSERT_EQ(lh->current_mode, LockRequest::XL);
}

// try_lock=true SH is granted when the last queue entry is already a granted SH
TEST_F(LockManagerTests, TryLock_SHCompatibleWithSH) {
  NewLockManager();

  Transaction t1, t2;
  RID rid(0xbeef);

  // T1 holds SH
  bool acquired = lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // T2 try_lock SH — back of queue is granted SH, so must succeed immediately
  acquired = lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::SH, true);
  ASSERT_TRUE(acquired);

  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 2);
  for (auto &req : lh->requests) {
    ASSERT_TRUE(req.granted);
    ASSERT_EQ(req.mode, LockRequest::SH);
  }
}

// try_lock=true XL returns false immediately when any holder exists, without waiting
TEST_F(LockManagerTests, TryLock_XLBlockedByHolder) {
  NewLockManager();

  Transaction t1, t2;
  RID rid(0xbeef);

  // T1 holds SH — any existing holder blocks an incoming XL
  bool acquired = lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // T2 try_lock XL — must fail immediately, not wait
  acquired = lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::XL, true);
  ASSERT_FALSE(acquired);

  // Queue must still have only T1's entry
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_EQ(lh->requests.front().requester, &t1);
  ASSERT_EQ(lh->requests.front().mode, LockRequest::SH);
}

// try_lock=true SH returns false when XL is the last entry in the queue
TEST_F(LockManagerTests, TryLock_SHBlockedByXLHolder) {
  NewLockManager();

  Transaction t1, t2;
  RID rid(0xbeef);

  // T1 holds XL
  bool acquired = lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);

  // T2 try_lock SH — back of queue is XL, compatibility check fails, must return false
  acquired = lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::SH, true);
  ASSERT_FALSE(acquired);

  // Queue must still have only T1's entry
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_EQ(lh->requests.front().requester, &t1);
  ASSERT_EQ(lh->requests.front().mode, LockRequest::XL);

}

// XL held by T1; T2 requests SH, enters queue as not-granted; T1 releases; T2 is granted
TEST_F(LockManagerTests, XLBlocksSH_WaitAndGrant) {
  NewLockManager();

  // T2 created first so it has a lower timestamp (older) — wait-die will let it wait
  Transaction t2, t1;
  ASSERT_LT(t2.GetTimestamp(), t1.GetTimestamp());

  RID rid(0xbeef);

  // T1 acquires XL
  bool acquired = lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);

  // T2 requests SH in a thread — older than T1, so wait-die allows it to wait
  std::atomic<bool> t2_result{false};
  std::thread t2_thread([&]() {
    t2_result = lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::SH, false);
  });

  // Wait for T2 to enter the queue
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  while (true) {
    lh->latch.lock();
    size_t sz = lh->requests.size();
    lh->latch.unlock();
    if (sz == 2) break;
  }

  // Verify T2 is waiting (not granted)
  lh->latch.lock();
  ASSERT_EQ(lh->requests.back().requester, &t2);
  ASSERT_FALSE(lh->requests.back().granted);
  lh->latch.unlock();

  // T1 releases — T2 should be promoted
  lockmgr->ReleaseLock(&t1, rid);
  t2_thread.join();

  ASSERT_TRUE(t2_result);
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_TRUE(lh->requests.front().granted);
  ASSERT_EQ(lh->requests.front().requester, &t2);
}

// Same tx holds SH and attempts XL upgrade; wait-die self-detects (own ts >= own ts),
// returns false; original SH queue entry is preserved
TEST_F(LockManagerTests, LockUpgrade_SHToXL) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);

  // Acquire SH
  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // Attempt XL upgrade — wait-die: t.ts >= t.ts is true, so t dies immediately
  acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_FALSE(acquired);

  // Original SH entry must still be intact
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_EQ(lh->requests.front().mode, LockRequest::SH);
  ASSERT_TRUE(lh->requests.front().granted);
}

// ------------
// ReleaseLock
// ------------

// Releasing an already-released lock should return false
TEST_F(LockManagerTests, AlreadyReleased) {
  NewLockManager();

  Transaction t;

  // Fake RID
  RID rid(0xbeef);

  // T1 acquires in X mode
  bool success = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(success);

  // Release it
  success = lockmgr->ReleaseLock(&t, rid);
  ASSERT_TRUE(success);

  // Do it again
  success = lockmgr->ReleaseLock(&t, rid);
  ASSERT_FALSE(success);
}

// Release the sole holder; queue becomes empty and current_mode resets to NL
TEST_F(LockManagerTests, ReleaseLock_SoleHolder) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);

  bool acquired = lockmgr->AcquireLock(&t, rid, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);

  bool released = lockmgr->ReleaseLock(&t, rid);
  ASSERT_TRUE(released);

  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 0);
  ASSERT_EQ(lh->current_mode, LockRequest::NL);
}

// Release one SH holder from three; remaining two stay granted and mode stays SH
TEST_F(LockManagerTests, ReleaseLock_PartialSH) {
  NewLockManager();

  Transaction t1, t2, t3;
  RID rid(0xbeef);

  lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::SH, false);
  lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::SH, false);
  lockmgr->AcquireLock(&t3, rid, LockRequest::Mode::SH, false);

  bool released = lockmgr->ReleaseLock(&t1, rid);
  ASSERT_TRUE(released);

  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), 2);
  ASSERT_EQ(lh->current_mode, LockRequest::SH);
  for (auto &req : lh->requests) {
    ASSERT_TRUE(req.granted);
    ASSERT_EQ(req.mode, LockRequest::SH);
  }
}

// Release promotes the front waiting request; granted flips to true and current_mode updates
TEST_F(LockManagerTests, ReleaseLock_PromotesWaiting) {
  NewLockManager();

  // T2 older so wait-die lets it wait behind T1
  Transaction t2, t1;
  RID rid(0xbeef);

  lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::XL, false);

  std::atomic<bool> t2_result{false};
  std::thread t2_thread([&]() {
    t2_result = lockmgr->AcquireLock(&t2, rid, LockRequest::Mode::XL, false);
  });

  // Wait for T2 to enter the queue as not-granted
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  while (true) {
    lh->latch.lock();
    size_t sz = lh->requests.size();
    lh->latch.unlock();
    if (sz == 2) break;
  }

  // Release T1 — ReleaseLock must promote T2
  bool released = lockmgr->ReleaseLock(&t1, rid);
  ASSERT_TRUE(released);
  t2_thread.join();

  ASSERT_TRUE(t2_result);
  ASSERT_EQ(lh->requests.size(), 1);
  ASSERT_TRUE(lh->requests.front().granted);
  ASSERT_EQ(lh->current_mode, LockRequest::XL);
  ASSERT_EQ(lh->requests.front().requester, &t2);
}

// ReleaseLock returns false when transaction pointer is null
TEST_F(LockManagerTests, ReleaseLock_NullTx) {
  NewLockManager();

  RID rid(0xbeef);
  bool released = lockmgr->ReleaseLock(nullptr, rid);
  ASSERT_FALSE(released);
}

// ReleaseLock returns false when RID is default-constructed (kInvalidValue)
TEST_F(LockManagerTests, ReleaseLock_InvalidRID) {
  NewLockManager();

  Transaction t;
  RID invalid_rid;
  ASSERT_FALSE(invalid_rid.IsValid());

  bool released = lockmgr->ReleaseLock(&t, invalid_rid);
  ASSERT_FALSE(released);
}

// ReleaseLock returns false when the RID has no entry in the lock table
TEST_F(LockManagerTests, ReleaseLock_UnknownRID) {
  NewLockManager();

  Transaction t;
  RID rid(0xbeef);  // never acquired — no entry in lock table

  bool released = lockmgr->ReleaseLock(&t, rid);
  ASSERT_FALSE(released);
}

// -----------
// Transaction
// -----------

// Transaction lock list tracks all acquired RIDs in insertion order
TEST_F(LockManagerTests, TransactionLockList) {
  NewLockManager();

  // Fake RID
  RID rid1(0xbeef);
  RID rid2(0xfeed);
  RID rid3(0xdeed);

  // Acquire some locks by a tx
  Transaction t;
  bool success = lockmgr->AcquireLock(&t, rid1, LockRequest::Mode::SH, false);
  ASSERT_TRUE(success);

  success = lockmgr->AcquireLock(&t, rid2, LockRequest::Mode::XL, false);
  ASSERT_TRUE(success);

  success = lockmgr->AcquireLock(&t, rid3, LockRequest::Mode::SH, false);
  ASSERT_TRUE(success);

  ASSERT_EQ(t.locks.size(), 3);
  auto iter = t.locks.begin();
  ASSERT_EQ(iter->value, rid1.value);
  ASSERT_EQ((++iter)->value, rid2.value);
  ASSERT_EQ((++iter)->value, rid3.value);
}

// Commit should succeed, log the commit, release all locks, and set state to committed
TEST_F(LockManagerTests, TransactionCommit) {
  NewLockManager();

  // Creation, should be in progress
  Transaction t;
  ASSERT_TRUE(t.IsInProgress());

  // Acquire lock
  RID rid1(0xbeef);
  bool success = lockmgr->AcquireLock(&t, rid1, LockRequest::Mode::SH, false);
  ASSERT_TRUE(success);

  // Should still be in progress
  ASSERT_TRUE(t.IsInProgress());

  // Commit
  success = t.Commit();
  ASSERT_TRUE(success);
  ASSERT_TRUE(t.IsCommitted());
}

// Transaction should appear in active_transactions while in progress and be removed after commit
TEST_F(LockManagerTests, ActiveTransactions) {
  NewLockManager();

  // Creation, should be in progress
  Transaction *t = new Transaction;
  ASSERT_TRUE(t->IsInProgress());

  // Should exist in the active transactions list
  bool found = false;
  for (auto &at : Transaction::active_transactions) {
    if (at == t) {
      found = true;
    }
  }
  ASSERT_TRUE(found);

  // Acquire lock
  RID rid1(0xbeef);
  bool success = lockmgr->AcquireLock(t, rid1, LockRequest::Mode::SH, false);
  ASSERT_TRUE(success);

  // Should still be in progress
  ASSERT_TRUE(t->IsInProgress());

  // Commit
  success = t->Commit();
  ASSERT_TRUE(success);
  ASSERT_TRUE(t->IsCommitted());

  // Should not exist in the active transactions list
  found = false;
  for (auto &at : Transaction::active_transactions) {
    if (at == t) {
      found = true;
    }
  }
  ASSERT_FALSE(found);
  delete t;
}

// Abort sets state to aborted and removes the transaction from active_transactions
TEST_F(LockManagerTests, TransactionAbort) {
  NewLockManager();

  Transaction *t = new Transaction;
  ASSERT_TRUE(t->IsInProgress());

  // Verify present in active transactions
  bool found = false;
  for (auto &at : Transaction::active_transactions) {
    if (at == t) {
      found = true;
    }
  }
  ASSERT_TRUE(found);

  uint64_t ts = t->Abort();
  ASSERT_NE(ts, Transaction::kInvalidTimestamp);
  ASSERT_TRUE(t->IsAborted());

  // Must be removed from active transactions after abort
  found = false;
  for (auto &at : Transaction::active_transactions) {
    if (at == t) {
      found = true;
    }
  }
  ASSERT_FALSE(found);
  delete t;
}

// Abort releases all held locks; each lock head has an empty queue and current_mode == NL
TEST_F(LockManagerTests, TransactionAbortReleasesLocks) {
  NewLockManager();

  Transaction t;
  RID rid1(0xbeef);
  RID rid2(0xfeed);
  RID rid3(0xdeed);

  lockmgr->AcquireLock(&t, rid1, LockRequest::Mode::XL, false);
  lockmgr->AcquireLock(&t, rid2, LockRequest::Mode::SH, false);
  lockmgr->AcquireLock(&t, rid3, LockRequest::Mode::XL, false);
  ASSERT_EQ(t.locks.size(), 3);

  uint64_t ts = t.Abort();
  ASSERT_NE(ts, Transaction::kInvalidTimestamp);
  ASSERT_TRUE(t.IsAborted());

  // All lock heads must be empty with mode NL
  auto &lt = lockmgr->GetLockTableRef();
  for (auto *rid : {&rid1, &rid2, &rid3}) {
    auto *lh = lt[rid->value];
    ASSERT_EQ(lh->requests.size(), 0);
    ASSERT_EQ(lh->current_mode, LockRequest::NL);
  }
}

// Committing an already-committed transaction returns true (early-exit, no re-logging)
TEST_F(LockManagerTests, TransactionDoubleCommit) {
  NewLockManager();

  Transaction t;
  bool success = t.Commit();
  ASSERT_TRUE(success);
  ASSERT_TRUE(t.IsCommitted());

  // Second commit must still return true via the early-exit path
  success = t.Commit();
  ASSERT_TRUE(success);
  ASSERT_TRUE(t.IsCommitted());
}

// Aborting an already-aborted transaction returns kInvalidTimestamp
TEST_F(LockManagerTests, TransactionDoubleAbort) {
  NewLockManager();

  Transaction t;
  uint64_t ts = t.Abort();
  ASSERT_NE(ts, Transaction::kInvalidTimestamp);
  ASSERT_TRUE(t.IsAborted());

  // Second abort must return kInvalidTimestamp via the early-exit path
  ts = t.Abort();
  ASSERT_EQ(ts, Transaction::kInvalidTimestamp);
}

// -----------
// Concurrency
// -----------

// T1 holds SH, T2 waits for XL, T3 waits behind T2; verifies locks are granted in FIFO order
TEST_F(LockManagerTests, FIFO) {
  NewLockManager();

  Transaction t3;
  Transaction t2;
  Transaction t1;

  // Fake RID
  RID rid(0xbeef);

  // T1 acquires in S mode
  bool acquired = lockmgr->AcquireLock(&t1, rid, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // T2 acquires in X mode - will wait
  auto t2_thd = [&]() {
    bool success = LockManager::Get()->AcquireLock(&t2, rid, LockRequest::Mode::XL, false);
    ASSERT_TRUE(success);
  };
  std::thread t2_thread(t2_thd);

  // Wait for t2 to line up in the queue
  auto &lt = lockmgr->GetLockTableRef();
  auto *lh = lt[rid.value];
  uint32_t count = 0;
  while (count != 2) {
    lh->latch.lock();
    count = lh->requests.size();
    lh->latch.unlock();
  }

  // T3 acquires in S mode - should wait too
  auto t3_thd = [&]() {
    bool success = LockManager::Get()->AcquireLock(&t3, rid, LockRequest::Mode::SH, false);
    ASSERT_TRUE(success);
  };
  std::thread t3_thread(t3_thd);

  // Similarly wait for t3 to line up in the queue
  lt = lockmgr->GetLockTableRef();
  lh = lt[rid.value];

  while (count != 3) {
    lh->latch.lock();
    count = lh->requests.size();
    lh->latch.unlock();
  }

  // Check lock head and queue status
  lt = lockmgr->GetLockTableRef();
  lh = lt[rid.value];
  ASSERT_NE(lh, nullptr);
  ASSERT_EQ(lh->current_mode, LockRequest::SH);
  LOG_IF(FATAL, lh->requests.size() != 3);
  ASSERT_EQ(lh->requests.size(), 3);
  uint32_t n = 0;
  for (auto it = lh->requests.begin(); it != lh->requests.end(); it++) {
    if (n == 0) {
      ASSERT_TRUE(it->granted);
      ASSERT_EQ(it->requester, &t1);
      ASSERT_EQ(it->mode, LockRequest::SH);
    } else {
      ASSERT_FALSE(it->granted);
      if (n == 1) {
        ASSERT_EQ(it->mode, LockRequest::XL);
        ASSERT_EQ(it->requester, &t2);
      } else {
        ASSERT_EQ(it->mode, LockRequest::SH);
        ASSERT_EQ(it->requester, &t3);
      }
    }
    ++n;
  }

  // T1 releases lock so T2 can grab the lock
  bool success = lockmgr->ReleaseLock(&t1, rid);
  ASSERT_TRUE(success);

  // Wait for T2 to finish acquiring the lock
  t2_thread.join();

  // Release for T2 so T3 can be granted the lock
  success = lockmgr->ReleaseLock(&t2, rid);
  ASSERT_TRUE(success);

  // Wait for T3 to finish acquiring the lock
  t3_thread.join();

  // Release for T3
  success = lockmgr->ReleaseLock(&t3, rid);
  ASSERT_TRUE(success);
}

// Wait-Die: younger transaction (T2) aborts when it cannot acquire a lock held by older T1
TEST_F(LockManagerTests, DeadlockWaitDie) {
  NewLockManager();

  // Create two transactions to acquire and release locks
  Transaction t1;
  Transaction t2;

  ASSERT_TRUE(t2.GetTimestamp() > t1.GetTimestamp());

  // Fake RID
  RID rid1(0xbeef);
  RID rid2(0xdead);

  // T1 locks rid1 in SH mode
  bool acquired = lockmgr->AcquireLock(&t1, rid1, LockRequest::Mode::SH, false);
  ASSERT_TRUE(acquired);

  // T2 locks rid2 in XL mode
  acquired = lockmgr->AcquireLock(&t2, rid2, LockRequest::Mode::XL, false);
  ASSERT_TRUE(acquired);

  ASSERT_TRUE(t1.IsInProgress());
  ASSERT_TRUE(t2.IsInProgress());

  auto ddl_thread = [&](LockManager *lm,
                        Transaction *t,
                        RID *rid,
                        LockRequest::Mode mode,
                        bool try_lock) {
    if (!lm->AcquireLock(t, *rid, mode, try_lock)) {
      bool success = t->Abort();
      ASSERT_TRUE(success);
    }
  };

  // Start two threads to create a deadlock
  // T1 is older (smaller timestamp), so it will wait
  std::thread thread1(ddl_thread, lockmgr, &t1, &rid2, LockRequest::Mode::SH, false);

  // T2 is younger, so it will not wait
  std::thread thread2(ddl_thread, lockmgr, &t2, &rid1, LockRequest::Mode::XL, false);

  thread1.join();
  thread2.join();

  // T2 should have been aborted
  ASSERT_TRUE(t2.IsAborted());
  t1.Commit();
  ASSERT_TRUE(t1.IsCommitted());
}

// N threads concurrently try-lock XL on the same RID; no two hold it simultaneously
TEST_F(LockManagerTests, ConcurrentTryLockXL_NoTornState) {
  NewLockManager();

  const int N = 8;
  Transaction txs[N];
  RID rid(0xbeef);
  std::atomic<int> held{0};
  std::atomic<int> max_concurrent{0};
  std::vector<std::thread> threads;

  for (int i = 0; i < N; i++) {
    threads.emplace_back([&, i]() {
      if (lockmgr->AcquireLock(&txs[i], rid, LockRequest::Mode::XL, true)) {
        int current = ++held;
        int expected = max_concurrent.load();
        while (current > expected) {
          max_concurrent.compare_exchange_weak(expected, current);
          expected = max_concurrent.load();
        }
        std::this_thread::sleep_for(std::chrono::milliseconds(1));
        --held;
        lockmgr->ReleaseLock(&txs[i], rid);
      }
    });
  }

  for (auto &th : threads) th.join();
  ASSERT_LE(max_concurrent.load(), 1);
}

// N threads concurrently acquire SH on the same RID; all N succeed
TEST_F(LockManagerTests, ConcurrentSHAcquire_AllGranted) {
  NewLockManager();

  const int N = 16;
  Transaction txs[N];
  RID rid(0xbeef);
  std::atomic<int> success_count{0};
  std::vector<std::thread> threads;

  for (int i = 0; i < N; i++) {
    threads.emplace_back([&, i]() {
      if (lockmgr->AcquireLock(&txs[i], rid, LockRequest::Mode::SH, false)) {
        ++success_count;
      }
    });
  }

  for (auto &th : threads) th.join();
  ASSERT_EQ(success_count.load(), N);

  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  ASSERT_EQ(lh->requests.size(), (size_t)N);
  for (auto &req : lh->requests) {
    ASSERT_TRUE(req.granted);
    ASSERT_EQ(req.mode, LockRequest::SH);
  }
}

// 8 SH threads and 4 XL threads all try-lock on the same RID simultaneously;
// SH and XL are never held at the same time
TEST_F(LockManagerTests, ConcurrentSHXLContention) {
  NewLockManager();

  const int N_SH = 8;
  const int N_XL = 4;
  const int N = N_SH + N_XL;
  Transaction txs[N];
  RID rid(0xbeef);
  std::vector<std::thread> threads;

  for (int i = 0; i < N_SH; i++) {
    threads.emplace_back([&, i]() {
      lockmgr->AcquireLock(&txs[i], rid, LockRequest::Mode::SH, true);
    });
  }
  for (int i = 0; i < N_XL; i++) {
    threads.emplace_back([&, i]() {
      lockmgr->AcquireLock(&txs[N_SH + i], rid, LockRequest::Mode::XL, true);
    });
  }

  for (auto &th : threads) th.join();

  // Queue must never contain both a granted SH and a granted XL
  auto *lh = lockmgr->GetLockTableRef()[rid.value];
  bool has_xl = false, has_sh = false;
  for (auto &req : lh->requests) {
    if (req.granted) {
      if (req.mode == LockRequest::XL) has_xl = true;
      if (req.mode == LockRequest::SH) has_sh = true;
    }
  }
  ASSERT_FALSE(has_xl && has_sh);
}

}  // namespace dbms_kernel

int main(int argc, char **argv) {
  dbms_kernel::LogManager::Initialize("log_file", 1);
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  int result = RUN_ALL_TESTS();
  dbms_kernel::LogManager::Uninitialize();
  remove("log_file");
  return result;
}

