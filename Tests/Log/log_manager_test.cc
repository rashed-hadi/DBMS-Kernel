// DBMS - Database Management System
// Author - Rashed Hadi

#include <fcntl.h>
#include <assert.h>
#include <iostream>
#include <memory>
#include <cstdio>
#include <thread>

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Log/log_manager.h>

static const uint32_t kMaxRecordSize = 4000;
static thread_local char tls_rec_arena[kMaxRecordSize];

namespace yase {

class LogManagerTests : public ::testing::Test {
 protected:
  LogManager *log;

  void SetUp() override { log = nullptr; }

  void TearDown() override {
    LogManager::Uninitialize();
    system("rm -rf log_file");
  }

  void NewLogManager(uint32_t mb = 1) {
    LogManager::Initialize("log_file", mb);
    log = LogManager::Get();
    ASSERT_TRUE(log);
  }
};

// ----------------
// Construction
// ----------------

// Verify log manager initializes with zero LSNs, empty buffer, and an empty log file on disk
TEST_F(LogManagerTests, Init) {
  NewLogManager();

  ASSERT_EQ(log->GetDurableLSN(), 0);
  ASSERT_EQ(log->GetCurrentLSN(), 0);
  ASSERT_EQ(log->logbuf_offset, 0);
  ASSERT_EQ(log->logbuf_size, 1024 * 1024);

  // Check log file
  struct stat s;
  int ret = stat("log_file", &s);
  ASSERT_EQ(ret, 0);
  ASSERT_EQ(s.st_size, 0);
}

// Get() returns nullptr after Uninitialize
TEST_F(LogManagerTests, UninitializeAndGet) {
  NewLogManager();

  ASSERT_EQ(log->GetDurableLSN(), 0);
  ASSERT_EQ(log->GetCurrentLSN(), 0);
  ASSERT_EQ(log->logbuf_offset, 0);
  ASSERT_EQ(log->logbuf_size, 1024 * 1024);

  LogManager::Uninitialize();
  ASSERT_FALSE(LogManager::Get());
}

// ----------------
// LogInsert
// ----------------

// LogInsert should write a correctly formatted insert record with the right type, payload, and LSN
TEST_F(LogManagerTests, Insert) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  // Fake RID
  yase::RID rid(0xbeef);
  bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Insert);
  ASSERT_EQ(0, memcmp(tls_rec_arena, rec->payload, kRecordSize));
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ((uint64_t)log->current_lsn, log->logbuf_offset);
  ASSERT_EQ(kRecordSize + sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN),
            log->logbuf_offset);
}

// Three consecutive inserts; each record's byte offset and LSN checksum equal the pre-write current_lsn
TEST_F(LogManagerTests, Insert_MultipleLSNOffsets) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t size_per_rec = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize;

  for (uint32_t i = 0; i < 3; ++i) {
    yase::RID rid(i);
    uint64_t pre_lsn = log->GetCurrentLSN();

    bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);

    yase::LogRecord *rec = (yase::LogRecord *)(log->logbuf + pre_lsn);
    ASSERT_EQ(rec->type, yase::LogRecord::Insert);
    ASSERT_EQ(rec->payload_size, kRecordSize);
    ASSERT_EQ(rec->id, rid.value);
    ASSERT_EQ(rec->GetChecksum(), pre_lsn);
    ASSERT_EQ(log->GetCurrentLSN(), pre_lsn + size_per_rec);
  }

  ASSERT_EQ(log->logbuf_offset, 3 * size_per_rec);
}

// Record larger than logbuf_size returns false, buffer unchanged
TEST_F(LogManagerTests, Insert_OversizedRecord) {
  NewLogManager();

  uint32_t saved_offset = log->logbuf_offset;
  uint64_t saved_lsn = log->GetCurrentLSN();

  bool success = log->LogInsert(yase::RID(1), tls_rec_arena, log->logbuf_size);
  ASSERT_FALSE(success);
  ASSERT_EQ(log->logbuf_offset, saved_offset);
  ASSERT_EQ(log->GetCurrentLSN(), saved_lsn);
}

// Null record pointer with length > 0 returns false (needs null guard in implementation)
TEST_F(LogManagerTests, Insert_NullRecord) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t saved_offset = log->logbuf_offset;
  uint64_t saved_lsn = log->GetCurrentLSN();

  bool success = log->LogInsert(yase::RID(1), nullptr, kRecordSize);
  ASSERT_FALSE(success);
  ASSERT_EQ(log->logbuf_offset, saved_offset);
  ASSERT_EQ(log->GetCurrentLSN(), saved_lsn);
}

// length = 0 is valid; record written with payload_size = 0
TEST_F(LogManagerTests, Insert_ZeroLength) {
  NewLogManager();

  yase::RID rid(0xbeef);
  bool success = log->LogInsert(rid, tls_rec_arena, 0);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Insert);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(log->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// ----------------
// LogUpdate
// ----------------

// LogUpdate should write a correctly formatted update record with the right type, payload, and LSN
TEST_F(LogManagerTests, Update) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  // Fake RID
  yase::RID rid(0xbeef);
  bool success = log->LogUpdate(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Update);
  ASSERT_EQ(0, memcmp(tls_rec_arena, rec->payload, kRecordSize));
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ((uint64_t)log->current_lsn, log->logbuf_offset);
  ASSERT_EQ(kRecordSize + sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN),
            log->logbuf_offset);
}

// Record larger than logbuf_size returns false, buffer unchanged
TEST_F(LogManagerTests, Update_OversizedRecord) {
  NewLogManager();

  uint32_t saved_offset = log->logbuf_offset;
  uint64_t saved_lsn = log->GetCurrentLSN();

  bool success = log->LogUpdate(yase::RID(1), tls_rec_arena, log->logbuf_size);
  ASSERT_FALSE(success);
  ASSERT_EQ(log->logbuf_offset, saved_offset);
  ASSERT_EQ(log->GetCurrentLSN(), saved_lsn);
}

// Null record pointer with length > 0 returns false
TEST_F(LogManagerTests, Update_NullRecord) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t saved_offset = log->logbuf_offset;
  uint64_t saved_lsn = log->GetCurrentLSN();

  bool success = log->LogUpdate(yase::RID(1), nullptr, kRecordSize);
  ASSERT_FALSE(success);
  ASSERT_EQ(log->logbuf_offset, saved_offset);
  ASSERT_EQ(log->GetCurrentLSN(), saved_lsn);
}

// length = 0 is valid; payload_size = 0 written
TEST_F(LogManagerTests, Update_ZeroLength) {
  NewLogManager();

  yase::RID rid(0xbeef);
  bool success = log->LogUpdate(rid, tls_rec_arena, 0);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Update);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(log->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// ----------------
// LogDelete
// ----------------

// LogDelete should write a correctly formatted delete record with zero payload size
TEST_F(LogManagerTests, Delete) {
  NewLogManager();

  // Fake RID
  yase::RID rid(0xbeef);
  bool success = log->LogDelete(rid);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Delete);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
}

// Fill buffer to within 23 bytes, call LogDelete; auto-flush triggers, record written
TEST_F(LogManagerTests, Delete_AutoFlush) {
  NewLogManager();

  uint32_t delete_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  // Leave one byte fewer than needed so auto-flush triggers
  log->logbuf_offset = log->logbuf_size - (delete_rec_size - 1);
  log->current_lsn = log->logbuf_offset;

  yase::RID rid(0xbeef);
  bool success = log->LogDelete(rid);
  ASSERT_TRUE(success);

  // Auto-flush should have written the prior buffer contents to disk
  ASSERT_GT(log->durable_lsn, 0);
  // Delete record now sits at the start of the freshly reset buffer
  ASSERT_EQ(log->logbuf_offset, delete_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Delete);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, rid.value);
}

// logbuf_mb = 0 causes logbuf_size = 0; total_size > logbuf_size fires immediately, returns false
TEST_F(LogManagerTests, Delete_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = log->LogDelete(yase::RID(1));
  ASSERT_FALSE(success);
}

// ----------------
// LogCommit
// ----------------

// LogCommit, LogAbort, and LogEnd should each write a correctly formatted
// record with the right TID
TEST_F(LogManagerTests, CommitAbortEnd) {
  NewLogManager();

  // Fake TID
  uint64_t tid1 = 999;
  bool success = log->LogCommit(tid1);
  ASSERT_TRUE(success);

  uint64_t tid2 = 998;
  success = log->LogAbort(tid2);
  ASSERT_TRUE(success);

  uint64_t tid3 = 997;
  success = log->LogEnd(tid3);
  ASSERT_TRUE(success);

  // Verify content
  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Commit);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, tid1);
  ASSERT_EQ(rec->GetChecksum(), 0);

  rec = (yase::LogRecord *)((char *)rec + sizeof(yase::LogRecord) +
         sizeof(yase::LogManager::LSN));
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, tid2);
  ASSERT_EQ(rec->GetChecksum(), sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));

  rec = (yase::LogRecord *)((char *)rec + (sizeof(yase::LogRecord) +
         sizeof(yase::LogManager::LSN)));
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, tid3);
  ASSERT_EQ(rec->GetChecksum(), 2 * (sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN)));
}

// Fill buffer to within 23 bytes, call LogCommit; auto-flush triggers (tests now-fixed bug path)
TEST_F(LogManagerTests, Commit_AutoFlush) {
  NewLogManager();

  uint32_t commit_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  // Leave one byte fewer than needed so auto-flush triggers
  log->logbuf_offset = log->logbuf_size - (commit_rec_size - 1);
  log->current_lsn = log->logbuf_offset;

  bool success = log->LogCommit(999);
  ASSERT_TRUE(success);

  ASSERT_GT(log->durable_lsn, 0);
  ASSERT_EQ(log->logbuf_offset, commit_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Commit);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, (uint64_t)999);
}

// logbuf_mb = 0 causes logbuf_size = 0; total_size > logbuf_size fires immediately, returns false
TEST_F(LogManagerTests, Commit_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = log->LogCommit(999);
  ASSERT_FALSE(success);
}

// ----------------
// LogAbort
// ----------------

// LogAbort should write a correctly formatted abort record with the right TID and zero payload
TEST_F(LogManagerTests, Abort) {
  NewLogManager();

  uint64_t tid = 42;
  bool success = log->LogAbort(tid);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, tid);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(log->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// Fill buffer to within 23 bytes, call LogAbort; auto-flush triggers, returns true
TEST_F(LogManagerTests, Abort_AutoFlush) {
  NewLogManager();

  uint32_t abort_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  log->logbuf_offset = log->logbuf_size - (abort_rec_size - 1);
  log->current_lsn = log->logbuf_offset;

  bool success = log->LogAbort(42);
  ASSERT_TRUE(success);

  ASSERT_GT(log->durable_lsn, 0);
  ASSERT_EQ(log->logbuf_offset, abort_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, (uint64_t)42);
}

// logbuf_mb = 0, returns false immediately
TEST_F(LogManagerTests, Abort_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = log->LogAbort(42);
  ASSERT_FALSE(success);
}

// ----------------
// LogEnd
// ----------------

// LogEnd should write a correctly formatted end record with the right TID and zero payload
TEST_F(LogManagerTests, End) {
  NewLogManager();

  uint64_t tid = 42;
  bool success = log->LogEnd(tid);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, tid);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(log->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// Fill buffer to within 23 bytes, call LogEnd; auto-flush triggers, returns true
TEST_F(LogManagerTests, End_AutoFlush) {
  NewLogManager();

  uint32_t end_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  log->logbuf_offset = log->logbuf_size - (end_rec_size - 1);
  log->current_lsn = log->logbuf_offset;

  bool success = log->LogEnd(42);
  ASSERT_TRUE(success);

  ASSERT_GT(log->durable_lsn, 0);
  ASSERT_EQ(log->logbuf_offset, end_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->id, (uint64_t)42);
}

// logbuf_mb = 0, returns false immediately
TEST_F(LogManagerTests, End_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = log->LogEnd(42);
  ASSERT_FALSE(success);
}

// ----------------
// Flush
// ----------------

// Durable LSN stays 0 until Flush is called; after flush it should equal current LSN
TEST_F(LogManagerTests, InsertOneFlush) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  // Fake RID
  yase::RID rid(100);
  bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Durable LSN should remain 0 - no flush yet
  ASSERT_EQ(log->GetDurableLSN(), 0);

  bool succeed = log->Flush();
  ASSERT_TRUE(succeed);
  ASSERT_EQ(log->GetDurableLSN(),
            (sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize));
  ASSERT_EQ(log->GetDurableLSN(), log->GetCurrentLSN());
}

// Filling the log buffer should trigger an automatic flush; a final flush syncs any remainder
TEST_F(LogManagerTests, FlushDuringInsert) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  // size_per_rec = sizeof(LogRecord) + sizeof(LSN) + kRecordSize = 16 + 8 + 128 = 152 bytes
  // floor(1MB / 152) = floor(1048576 / 152) = 6898
  // Insert 6898 records, shouldn't trigger flush
  for (uint32_t i = 0; i < 6898; ++i) {
    // Fake RID
    yase::RID rid(i);
    bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);
  }
  ASSERT_EQ(log->GetDurableLSN(), 0);

  // Insert one more, should trigger a flush
  yase::RID rid(500);
  bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  uint64_t size_per_rec = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize;
  uint64_t nrecs_on_flush = 1024 * 1024 / size_per_rec;
  ASSERT_EQ(log->GetDurableLSN(), nrecs_on_flush * size_per_rec);

  // Issue a final flush
  bool succeed = log->Flush();
  ASSERT_TRUE(succeed);
  ASSERT_EQ(log->GetDurableLSN(), log->GetCurrentLSN());
}

// Uninitialize should flush any remaining buffer contents to disk before closing the log file
TEST_F(LogManagerTests, ExitFlush) {
  NewLogManager();

  // Write something to the log buffer
  std::string str("test text in logbuf");
  memcpy(log->logbuf, str.c_str(), str.size());
  log->logbuf_offset = str.size();

  // Uninitialize here instead of TearDown to inspect the file before cleanup
  LogManager::Uninitialize();
  log = nullptr;

  // Check log file size and content
  struct stat s;
  int ret = stat("log_file", &s);
  ASSERT_EQ(ret, 0);
  ASSERT_EQ(s.st_size, str.size());

  int fd = open("log_file", O_RDONLY);
  char buf[128];
  ret = read(fd, buf, str.size());
  ASSERT_EQ(ret, str.size());
  ASSERT_EQ(0, memcmp(str.c_str(), buf, str.size()));
  close(fd);
}

// Flush() on an empty buffer returns true immediately, file size stays 0
TEST_F(LogManagerTests, Flush_EmptyBuffer) {
  NewLogManager();

  bool success = log->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(log->GetDurableLSN(), 0);

  struct stat s;
  stat("log_file", &s);
  ASSERT_EQ(s.st_size, 0);
}

// fill→flush→fill→flush; after each flush durable_lsn == current_lsn and is strictly increasing
TEST_F(LogManagerTests, Flush_MultipleCycles) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint64_t prev_durable_lsn = 0;
  for (uint32_t cycle = 0; cycle < 3; ++cycle) {
    yase::RID rid(cycle);
    bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);

    uint64_t expected_durable = log->GetCurrentLSN();
    success = log->Flush();
    ASSERT_TRUE(success);

    ASSERT_EQ(log->GetDurableLSN(), expected_durable);
    ASSERT_GT(log->GetDurableLSN(), prev_durable_lsn);
    prev_durable_lsn = log->GetDurableLSN();
  }
}

// ----------------
// Transaction
// ----------------

// Calling Commit on a transaction should automatically flush the log, advancing durable LSN
TEST_F(LogManagerTests, FlushUponCommit) {
  static const uint32_t kRecordSize = 57;
  NewLogManager();

  // Get a transaction to insert something
  Transaction t;
  yase::RID rid(100);
  bool success = log->LogUpdate(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);
  ASSERT_EQ(log->durable_lsn, 0);
  uint32_t rec_size = sizeof(LogRecord) + sizeof(LogManager::LSN) + kRecordSize;
  ASSERT_EQ(log->current_lsn, rec_size);
  t.Commit();
  uint32_t commit_rec_size = sizeof(LogManager::LSN) + sizeof(LogRecord);
  ASSERT_EQ(log->durable_lsn, rec_size + commit_rec_size);
}

// LogInsert → LogCommit → LogEnd; verify types, RID/TID fields, and LSN checksum increments
TEST_F(LogManagerTests, FullCommitSequence) {
  static const uint32_t kRecordSize = 64;
  NewLogManager();

  Transaction t;
  yase::RID rid(0xbeef);
  uint64_t tid = t.GetTimestamp();

  uint32_t insert_rec_size = sizeof(LogRecord) + sizeof(LogManager::LSN) + kRecordSize;
  uint32_t commit_rec_size = sizeof(LogRecord) + sizeof(LogManager::LSN);
  uint32_t end_rec_size    = sizeof(LogRecord) + sizeof(LogManager::LSN);

  bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Verify Insert record before commit
  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, LogRecord::Insert);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->GetChecksum(), 0);

  // Commit writes LogCommit, flushes, then writes LogEnd
  ASSERT_TRUE(t.Commit());
  ASSERT_TRUE(t.IsCommitted());

  // Insert + Commit were flushed
  ASSERT_EQ(log->GetDurableLSN(), insert_rec_size + commit_rec_size);

  // LogEnd now sits at buffer[0] after the flush reset logbuf_offset
  ASSERT_EQ(log->logbuf_offset, end_rec_size);
  rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, LogRecord::End);
  ASSERT_EQ(rec->id, tid);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->GetChecksum(), log->GetDurableLSN());
  ASSERT_EQ(log->GetCurrentLSN(), log->GetDurableLSN() + end_rec_size);
}

// LogInsert → LogAbort → LogEnd; verify types, RID/TID fields, and LSN checksum increments
TEST_F(LogManagerTests, FullAbortSequence) {
  static const uint32_t kRecordSize = 64;
  NewLogManager();

  Transaction t;
  yase::RID rid(0xbeef);
  uint64_t tid = t.GetTimestamp();

  uint32_t insert_rec_size = sizeof(LogRecord) + sizeof(LogManager::LSN) + kRecordSize;
  uint32_t abort_rec_size  = sizeof(LogRecord) + sizeof(LogManager::LSN);
  uint32_t end_rec_size    = sizeof(LogRecord) + sizeof(LogManager::LSN);

  bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Verify Insert record before abort
  yase::LogRecord *rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, LogRecord::Insert);
  ASSERT_EQ(rec->id, rid.value);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->GetChecksum(), 0);

  // Abort writes LogAbort, flushes, then writes LogEnd
  ASSERT_NE(t.Abort(), Transaction::kInvalidTimestamp);
  ASSERT_TRUE(t.IsAborted());

  // Insert + Abort were flushed
  ASSERT_EQ(log->GetDurableLSN(), insert_rec_size + abort_rec_size);

  // LogEnd now sits at buffer[0] after the flush reset logbuf_offset
  ASSERT_EQ(log->logbuf_offset, end_rec_size);
  rec = (yase::LogRecord *)log->logbuf;
  ASSERT_EQ(rec->type, LogRecord::End);
  ASSERT_EQ(rec->id, tid);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->GetChecksum(), log->GetDurableLSN());
  ASSERT_EQ(log->GetCurrentLSN(), log->GetDurableLSN() + end_rec_size);
}

// ----------------
// Concurrency
// ----------------

static const uint32_t kOps = 1000;
void insert_log(uint32_t thread_id, yase::LogManager *log) {
  static const uint32_t kRecordSize = 128;
  for (uint32_t i = 0; i < kOps; ++i) {
    // Fake RID
    yase::RID rid(i);
    int op = i % 3;
    if (op == 0) {
      bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else if (op == 1) {
      bool success = log->LogUpdate(rid, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else {
      bool success = log->LogDelete(rid);
      ASSERT_TRUE(success);
    }
  }
}

// Four threads concurrently log insert/update/delete ops; all should succeed and flush correctly
TEST_F(LogManagerTests, MultiThread) {
  static const uint32_t kThreads = 4;
  NewLogManager();

  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(insert_log, i, log));
  }

  // Wait for all threads to finish
  for (auto &t : threads) {
    t->join();
    delete t;
  }

  ASSERT_EQ(log->GetDurableLSN(), 0);
  bool success = log->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(log->GetDurableLSN(), log->GetCurrentLSN());
}

void concurrent_flush(yase::LogManager *log) {
  bool success = log->Flush();
  ASSERT_TRUE(success);
}

// 8 threads race Flush() simultaneously
TEST_F(LogManagerTests, ConcurrentFlush) {
  static const uint32_t kThreads = 8;
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  // Fill buffer with records so threads have something to flush
  for (uint32_t i = 0; i < 100; ++i) {
    yase::RID rid(i);
    ASSERT_TRUE(log->LogInsert(rid, tls_rec_arena, kRecordSize));
  }

  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(concurrent_flush, log));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  ASSERT_EQ(log->GetDurableLSN(), log->GetCurrentLSN());
}

static const uint32_t kAutoFlushOps = 2000;
void mixed_log(yase::LogManager *log) {
  static const uint32_t kRecordSize = 128;
  for (uint32_t i = 0; i < kAutoFlushOps; ++i) {
    yase::RID rid(i);
    if (i % 2 == 0) {
      bool success = log->LogInsert(rid, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else {
      bool success = log->LogDelete(rid);
      ASSERT_TRUE(success);
    }
  }
}

// 8 threads Insert+Delete in a tight loop triggering multiple auto-flushes
TEST_F(LogManagerTests, ConcurrentMixed_AutoFlush) {
  static const uint32_t kThreads = 8;
  NewLogManager();

  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(mixed_log, log));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // At least one auto-flush must have fired given total volume > 1MB
  ASSERT_GT(log->GetDurableLSN(), 0);

  bool success = log->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(log->GetDurableLSN(), log->GetCurrentLSN());
}

}  // namespace yase

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
