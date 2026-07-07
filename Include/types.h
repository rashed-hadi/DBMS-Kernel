// DBMS Kernel
// Author - Rashed Hadi

#pragma once
#include <atomic>
#include <list>
#include <mutex>

#include <glog/logging.h>

namespace dbms_kernel {

// Page ID - a 64-bit integer
// Structure of the Page ID:
// |---32 bits--|--16 bits--|--16 bits--|
// |  File ID   | Page Num  |  Unused  |
struct PageId {
  // Represents an Invalid ID
  static const uint64_t kInvalidValue = ~uint64_t{0};

  uint64_t value;

  // Constructors
  PageId() : value(kInvalidValue) {}
  PageId(int file_id, uint32_t page_num) {
    value = (((uint64_t)file_id) << 32UL) | (((uint64_t)page_num) << 16UL);
  }
  explicit PageId(uint64_t value) : value(value) {
    LOG_IF(FATAL, !IsValid()) << "Invalid value";
  }

  inline bool IsValid() { return value != kInvalidValue; }
  inline uint32_t GetPageNum() const { return (value & 0xffffffff) >> 16; }
  inline uint32_t GetFileId() const { return value >> 32UL; }
};

// Record ID - Same as PageId, but uses the 8 LSBs for slot id
struct RID : PageId {
  // Constructors
  explicit RID(uint64_t v) { value = v; }
  RID() { value = kInvalidValue; }
  RID(PageId page_id, uint16_t slot_id) { value = page_id.value | slot_id; }

  inline uint32_t GetSlotId() { return value & 0xffff; }
  inline bool IsValid() { return value != kInvalidValue; }
};

inline bool operator==(const RID &lhs, const RID &rhs) {
  return lhs.value == rhs.value;
}

inline bool operator!=(const RID &lhs, const RID &rhs) { return !(lhs == rhs); }

struct Transaction {
  const static uint32_t kStateInProgress = 2;
  const static uint32_t kStateCommitted = 1;
  const static uint32_t kStateAborted = 3;
  const static uint64_t kInvalidTimestamp = ~uint64_t{0};

  //  Latch protecting the transaction
  std::mutex t_latch;

  // active transactions latch
  std::mutex active_tx_latch;

  // Timestamp counter
  static std::atomic<uint64_t> ts_counter;

  // Active transactions list
  static std::list<Transaction *> active_transactions;

  // Transaction timestamp. Smaller == older.
  std::atomic<uint64_t> timestamp;

  // List of the RID of records which the transaction currently locked.
  std::list<RID> locks;

  // State of the transaction, must be one of the kState* values
  uint32_t state;

  Transaction() : timestamp(ts_counter.fetch_add(1)), state(kStateInProgress) {
    std::lock_guard<std::mutex> guard(active_tx_latch);
    this->active_transactions.push_back(this);
  }

  // Commit()/Abort() already remove committed/aborted transactions from
  // active_transactions; this covers transactions destroyed while still
  // in progress, so a dangling pointer is never left in the static list
  ~Transaction() {
    std::lock_guard<std::mutex> guard(active_tx_latch);
    active_transactions.remove(this);
  }

  // Abort the transaction
  // Returns the timestamp of this transaction.
  // If the operation fails, return invalid timestamp (kInvalidTimestamp)
  uint64_t Abort();

  // Commit the transaction
  // Returns true/false if the operation succeeded/failed.
  bool Commit();

  inline uint64_t GetTimestamp() { return timestamp; }
  inline bool IsAborted() { return state == kStateAborted; }
  inline bool IsCommitted() { return state == kStateCommitted; }
  inline bool IsInProgress() { return state == kStateInProgress; }
};
}  // namespace dbms_kernel
