// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include <cstdint>
#include <mutex>
#include <unistd.h>
#include <yase_internal.h>

namespace yase {

struct LogRecord {
  enum Type {
    Insert,    // Insert log record
    Update,    // Update log record
    Delete,    // Delete log record
    Commit,    // Commit log record
    Abort,     // Abort log record
    End,       // End log record
    DirUpdate, // Directory page free_slots update
  };

  // RID of the record being modified; unused (0) for commit/abort/end records
  uint64_t rid;
  // Transaction ID that wrote this record
  uint64_t tid;
  Type type;
  uint32_t payload_size;
  char payload[0];

  LogRecord(uint64_t rid, uint64_t tid, Type type, uint32_t payload_size)
      : rid(rid), tid(tid), type(type), payload_size(payload_size) {}

  // Checksum (record LSN) follows the payload
  inline uint64_t GetChecksum() {
    return *(uint64_t *)((char *)payload + payload_size);
  }
};

// logging facility
struct LogManager {
  typedef uint64_t LSN;

  static LogManager *instance;

  // Log buffer size in bytes
  uint32_t logbuf_size;

  // Log buffer
  char *logbuf;

  // Offset of the next free byte in the log buffer
  uint32_t logbuf_offset;

  // Latch protecting the log buffer
  std::mutex logbuf_latch;

  // File descriptor for log file
  int fd;

  // Durable LSN
  LSN durable_lsn;

  // Current LSN
  LSN current_lsn;

  // Constructor
  // @log_filename: file name for the persistent log
  // @logbuf_mb: log buffer size in MB
  LogManager(const char *log_filename, uint32_t logbuf_mb);
  ~LogManager();

  inline static void Initialize(const char *log_filename, uint32_t logbuf_mb) {
    LogManager::instance = new LogManager(log_filename, logbuf_mb);
  }
  inline static void Uninitialize() {
    delete instance;
    instance = nullptr;
  }
  inline static LogManager *Get() { return instance; }

  // Log an insert operation
  // @tid: ID of the transaction performing the insert
  // @rid: RID of the new record
  // @record: new record
  // @length: size of the data record
  bool LogInsert(uint64_t tid, RID rid, const char *record, uint32_t length);

  // Log an update operation
  // @tid: ID of the transaction performing the update
  // @rid: RID of the updated record
  // @before: pointer to before image
  // @after: pointer to after image
  // @length: size of the data record
  bool LogUpdate(uint64_t tid, RID rid, const char *before, const char *after,
                 uint32_t length);

  // Log a delete operation
  // @tid: ID of the transaction performing the delete
  // @rid: RID of the deleted record
  // @before: pointer to before image
  // @length: size of data record
  bool LogDelete(uint64_t tid, RID rid, const char *before, uint32_t length);

  // Log a commit operation
  // @tid: ID of the committing transaction
  bool LogCommit(uint64_t tid);

  // Log an abort operation
  // @tid: ID of the aborting transaction
  bool LogAbort(uint64_t tid);

  // Write an end log record
  // @tid: ID of the completing transaction
  bool LogEnd(uint64_t tid);

  // payload struct for dir update
  struct DirUpdatePayload {
    uint32_t entry_idx;
    uint16_t old_free_slots;
    bool old_allocated;
    bool old_created;
    uint16_t new_free_slots;
    bool new_allocated;
    bool new_created;
  };

  // Log a directory page entry update
  // @tid: ID of the transaction performing the update
  // @dir_pid: PageId of the directory page being modified
  // @entry_idx: index of the entry within the directory page
  // @old_free_slots / @old_allocated / @old_created: before image
  // @new_free_slots / @new_allocated / @new_created: after image
  bool LogDirUpdate(uint64_t tid, PageId dir_pid, uint32_t entry_idx,
                    uint16_t old_free_slots, bool old_allocated,
                    bool old_created, uint16_t new_free_slots,
                    bool new_allocated, bool new_created);

  // Return the durable LSN
  inline LSN GetDurableLSN() { return durable_lsn; }

  // Return the current LSN
  inline LSN GetCurrentLSN() { return current_lsn; }

  // Flush the log
  bool Flush();

  // Read a single log record from the log file at the given byte offset.
  // Sets *next_offset to the start of the following record on success.
  // Returns nullptr at end of file or on read error.
  // @offset: byte offset in the log file to read from
  // @next_offset: output parameter set to the offset of the next record
  LogRecord *ReadRecord(uint64_t offset, uint64_t *next_offset);

  // after recovery wipe old log and reset log file offsets
  bool TruncateLog();
};

} // namespace yase
