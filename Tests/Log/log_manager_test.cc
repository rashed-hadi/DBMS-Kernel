// DBMS - Database Management System
// Author - Rashed Hadi

#include <cstddef>
#include <cstdint>
#include <cstring>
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
  LogManager *lm;

  void SetUp() override { lm = nullptr; }

  void TearDown() override {
    LogManager::Uninitialize();
    system("rm -rf log_file");
  }

  void NewLogManager(uint32_t mb = 1) {
    LogManager::Initialize("log_file", mb);
    lm = LogManager::Get();
    ASSERT_TRUE(lm);
  }
};

// ----------------
// Construction
// ----------------

// Verify log manager initializes with zero LSNs, empty buffer, and an empty log file on disk
TEST_F(LogManagerTests, Init) {
  NewLogManager();

  ASSERT_EQ(lm->GetDurableLSN(), 0);
  ASSERT_EQ(lm->GetCurrentLSN(), 0);
  ASSERT_EQ(lm->logbuf_offset, 0);
  ASSERT_EQ(lm->logbuf_size, 1024 * 1024);

  // Check log file
  struct stat s;
  int ret = stat("log_file", &s);
  ASSERT_EQ(ret, 0);
  ASSERT_EQ(s.st_size, 0);
}

// Get() returns nullptr after Uninitialize
TEST_F(LogManagerTests, UninitializeAndGet) {
  NewLogManager();

  ASSERT_EQ(lm->GetDurableLSN(), 0);
  ASSERT_EQ(lm->GetCurrentLSN(), 0);
  ASSERT_EQ(lm->logbuf_offset, 0);
  ASSERT_EQ(lm->logbuf_size, 1024 * 1024);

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
  bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Insert);
  ASSERT_EQ(0, memcmp(tls_rec_arena, rec->payload, kRecordSize));
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ((uint64_t)lm->current_lsn, lm->logbuf_offset);
  ASSERT_EQ(kRecordSize + sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN),
            lm->logbuf_offset);
}

// Three consecutive inserts; each record's byte offset and LSN checksum equal the pre-write current_lsn
TEST_F(LogManagerTests, Insert_MultipleLSNOffsets) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t size_per_rec = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize;

  for (uint32_t i = 0; i < 3; ++i) {
    yase::RID rid(i);
    uint64_t pre_lsn = lm->GetCurrentLSN();

    bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);

    yase::LogRecord *rec = (yase::LogRecord *)(lm->logbuf + pre_lsn);
    ASSERT_EQ(rec->type, yase::LogRecord::Insert);
    ASSERT_EQ(rec->payload_size, kRecordSize);
    ASSERT_EQ(rec->rid, rid.value);
    ASSERT_EQ(rec->GetChecksum(), pre_lsn);
    ASSERT_EQ(lm->GetCurrentLSN(), pre_lsn + size_per_rec);
  }

  ASSERT_EQ(lm->logbuf_offset, 3 * size_per_rec);
}

// Record larger than logbuf_size returns false, buffer unchanged
TEST_F(LogManagerTests, Insert_OversizedRecord) {
  NewLogManager();

  uint32_t saved_offset = lm->logbuf_offset;
  uint64_t saved_lsn = lm->GetCurrentLSN();

  bool success = lm->LogInsert(0, yase::RID(1), tls_rec_arena, lm->logbuf_size);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);
  ASSERT_EQ(lm->GetCurrentLSN(), saved_lsn);
}

// Null record pointer with length > 0 returns false (needs null guard in implementation)
TEST_F(LogManagerTests, Insert_NullRecord) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t saved_offset = lm->logbuf_offset;
  uint64_t saved_lsn = lm->GetCurrentLSN();

  bool success = lm->LogInsert(0, yase::RID(1), nullptr, kRecordSize);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);
  ASSERT_EQ(lm->GetCurrentLSN(), saved_lsn);
}

// length = 0 is valid; record written with payload_size = 0
TEST_F(LogManagerTests, Insert_ZeroLength) {
  NewLogManager();

  yase::RID rid(0xbeef);
  bool success = lm->LogInsert(0, rid, tls_rec_arena, 0);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Insert);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(lm->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// ----------------
// LogUpdate
// ----------------

// LogUpdate should write a correctly formatted update record with the right type, payload, and LSN
TEST_F(LogManagerTests, Update) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  char befor_buf[kRecordSize];
  memset(befor_buf, 0xAA, kRecordSize);
  char after_buf[kRecordSize];
  memset(after_buf, 0xBB, kRecordSize);

  // Fake RID
  yase::RID rid(0xbeef);
  bool success = lm->LogUpdate(0, rid, befor_buf, after_buf, kRecordSize);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Update);
  ASSERT_EQ(rec->payload_size, 2 * kRecordSize);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(0, memcmp(befor_buf, rec->payload, kRecordSize));
  ASSERT_EQ(0, memcmp(after_buf, rec->payload + kRecordSize, kRecordSize));
  ASSERT_EQ((uint64_t)lm->current_lsn, lm->logbuf_offset);
  ASSERT_EQ(2 * kRecordSize + sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN),
            lm->logbuf_offset);
}

// Record larger than logbuf_size returns false, buffer unchanged
TEST_F(LogManagerTests, Update_OversizedRecord) {
  NewLogManager();

  uint32_t saved_offset = lm->logbuf_offset;
  uint64_t saved_lsn = lm->GetCurrentLSN();

  bool success = lm->LogUpdate(0, yase::RID(1), tls_rec_arena, tls_rec_arena, lm->logbuf_size);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);
  ASSERT_EQ(lm->GetCurrentLSN(), saved_lsn);
}

// Null record pointer with length > 0 returns false
TEST_F(LogManagerTests, Update_NullRecord) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint32_t saved_offset = lm->logbuf_offset;
  uint64_t saved_lsn = lm->GetCurrentLSN();

  bool success = lm->LogUpdate(0, yase::RID(1), nullptr, tls_rec_arena, kRecordSize);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);

  success = lm->LogUpdate(0, yase::RID(1), tls_rec_arena, nullptr, kRecordSize);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->GetCurrentLSN(), saved_lsn);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);
}

// length = 0 is valid; payload_size = 0 written
TEST_F(LogManagerTests, Update_ZeroLength) {
  NewLogManager();

  yase::RID rid(0xbeef);
  bool success = lm->LogUpdate(0, rid, tls_rec_arena, tls_rec_arena, 0);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Update);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(lm->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// ----------------
// LogDelete
// ----------------

// LogDelete should write a correctly formatted delete record with zero payload size
TEST_F(LogManagerTests, Delete) {
  static const uint32_t kRecordSize = 64;
  NewLogManager();

  char before_buf[kRecordSize];
  memset(before_buf, 0xCC, kRecordSize);

  // Fake RID
  yase::RID rid(0xbeef);
  bool success = lm->LogDelete(0, rid, before_buf, kRecordSize);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Delete);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(0, memcmp(before_buf, rec->payload, kRecordSize));
}

// Fill buffer to within 23 bytes, call LogDelete; auto-flush triggers, record written
TEST_F(LogManagerTests, Delete_AutoFlush) {
  static const uint32_t kRecordSize = 32;
  NewLogManager();

  char before_buf[kRecordSize];
  memset(before_buf, 0xDD, kRecordSize);

  uint32_t delete_rec_size = sizeof(yase::LogRecord) + kRecordSize + sizeof(yase::LogManager::LSN);

  // Leave one byte fewer than needed so auto-flush triggers
  lm->logbuf_offset = lm->logbuf_size - (delete_rec_size - 1);
  lm->current_lsn = lm->logbuf_offset;

  yase::RID rid(0xbeef);
  bool success = lm->LogDelete(0, rid, before_buf, kRecordSize);
  ASSERT_TRUE(success);

  // Auto-flush should have written the prior buffer contents to disk
  ASSERT_GT(lm->durable_lsn, 0);
  // Delete record now sits at the start of the freshly reset buffer
  ASSERT_EQ(lm->logbuf_offset, delete_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Delete);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(0, memcmp(rec->payload, before_buf, kRecordSize));
}

// logbuf_mb = 0 causes logbuf_size = 0; total_size > logbuf_size fires immediately, returns false
TEST_F(LogManagerTests, Delete_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = lm->LogDelete(0, yase::RID(1), tls_rec_arena, 4);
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
  bool success = lm->LogCommit(tid1);
  ASSERT_TRUE(success);

  uint64_t tid2 = 998;
  success = lm->LogAbort(tid2);
  ASSERT_TRUE(success);

  uint64_t tid3 = 997;
  success = lm->LogEnd(tid3);
  ASSERT_TRUE(success);

  // Verify content
  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Commit);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, tid1);
  ASSERT_EQ(rec->GetChecksum(), 0);

  rec = (yase::LogRecord *)((char *)rec + sizeof(yase::LogRecord) +
         sizeof(yase::LogManager::LSN));
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, tid2);
  ASSERT_EQ(rec->GetChecksum(), sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));

  rec = (yase::LogRecord *)((char *)rec + (sizeof(yase::LogRecord) +
         sizeof(yase::LogManager::LSN)));
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, tid3);
  ASSERT_EQ(rec->GetChecksum(), 2 * (sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN)));
}

// Fill buffer to within 23 bytes, call LogCommit; auto-flush triggers (tests now-fixed bug path)
TEST_F(LogManagerTests, Commit_AutoFlush) {
  NewLogManager();

  uint32_t commit_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  // Leave one byte fewer than needed so auto-flush triggers
  lm->logbuf_offset = lm->logbuf_size - (commit_rec_size - 1);
  lm->current_lsn = lm->logbuf_offset;

  bool success = lm->LogCommit(999);
  ASSERT_TRUE(success);

  ASSERT_GT(lm->durable_lsn, 0);
  ASSERT_EQ(lm->logbuf_offset, commit_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Commit);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, (uint64_t)999);
}

// logbuf_mb = 0 causes logbuf_size = 0; total_size > logbuf_size fires immediately, returns false
TEST_F(LogManagerTests, Commit_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = lm->LogCommit(999);
  ASSERT_FALSE(success);
}

// ----------------
// LogAbort
// ----------------

// LogAbort should write a correctly formatted abort record with the right TID and zero payload
TEST_F(LogManagerTests, Abort) {
  NewLogManager();

  uint64_t tid = 42;
  bool success = lm->LogAbort(tid);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, tid);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(lm->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// Fill buffer to within 23 bytes, call LogAbort; auto-flush triggers, returns true
TEST_F(LogManagerTests, Abort_AutoFlush) {
  NewLogManager();

  uint32_t abort_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  lm->logbuf_offset = lm->logbuf_size - (abort_rec_size - 1);
  lm->current_lsn = lm->logbuf_offset;

  bool success = lm->LogAbort(42);
  ASSERT_TRUE(success);

  ASSERT_GT(lm->durable_lsn, 0);
  ASSERT_EQ(lm->logbuf_offset, abort_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::Abort);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, (uint64_t)42);
}

// logbuf_mb = 0, returns false immediately
TEST_F(LogManagerTests, Abort_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = lm->LogAbort(42);
  ASSERT_FALSE(success);
}

// ----------------
// LogEnd
// ----------------

// LogEnd should write a correctly formatted end record with the right TID and zero payload
TEST_F(LogManagerTests, End) {
  NewLogManager();

  uint64_t tid = 42;
  bool success = lm->LogEnd(tid);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, tid);
  ASSERT_EQ(rec->GetChecksum(), 0);
  ASSERT_EQ(lm->logbuf_offset, sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN));
}

// Fill buffer to within 23 bytes, call LogEnd; auto-flush triggers, returns true
TEST_F(LogManagerTests, End_AutoFlush) {
  NewLogManager();

  uint32_t end_rec_size = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN);

  lm->logbuf_offset = lm->logbuf_size - (end_rec_size - 1);
  lm->current_lsn = lm->logbuf_offset;

  bool success = lm->LogEnd(42);
  ASSERT_TRUE(success);

  ASSERT_GT(lm->durable_lsn, 0);
  ASSERT_EQ(lm->logbuf_offset, end_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::End);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->tid, (uint64_t)42);
}

// logbuf_mb = 0, returns false immediately
TEST_F(LogManagerTests, End_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = lm->LogEnd(42);
  ASSERT_FALSE(success);
}

// ----------------
// LogDirUpdate
// ----------------

// Helper struct matching the payload layout inside LogDirUpdate
struct DirPayload {
  uint32_t entry_idx;
  uint16_t old_free_slots;
  bool old_allocated;
  bool old_created;
  uint16_t new_free_slots;
  bool new_allocated;
  bool new_created;

};

// LogDirUpdate writes a correctly formatted record with all entry fields in the payload
TEST_F(LogManagerTests, DirUpdate) {
  NewLogManager();

  yase::PageId dir_pid(1, 0);
  uint32_t entry_idx = 5;
  uint16_t old_free_slots = 3;
  bool old_allocated = true;
  bool old_created = true;
  uint16_t new_free_slots = 2;
  bool new_allocated = true;
  bool new_created = true;

  bool success = lm->LogDirUpdate(0, dir_pid, entry_idx,
                                  old_free_slots, old_allocated, old_created,
                                  new_free_slots, new_allocated, new_created);
  ASSERT_TRUE(success);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::DirUpdate);
  ASSERT_EQ(rec->rid, dir_pid.value);
  ASSERT_EQ(rec->payload_size, sizeof(DirPayload));
  ASSERT_EQ(rec->GetChecksum(), 0);

  DirPayload *p = (DirPayload *)rec->payload;
  ASSERT_EQ(p->entry_idx, entry_idx);
  ASSERT_EQ(p->old_free_slots, old_free_slots);
  ASSERT_EQ(p->old_allocated, old_allocated);
  ASSERT_EQ(p->old_created, old_created);
  ASSERT_EQ(p->new_free_slots, new_free_slots);
  ASSERT_EQ(p->new_allocated, new_allocated);
  ASSERT_EQ(p->new_created, new_created);
}

// Invalid PageId returns false, buffer and LSN unchanged
TEST_F(LogManagerTests, DirUpdate_InvalidPid) {
  NewLogManager();

  uint32_t saved_offset = lm->logbuf_offset;
  uint64_t saved_lsn = lm->GetCurrentLSN();

  bool success = lm->LogDirUpdate(0, yase::PageId(), 0, 5, true, true, 4, true, true);
  ASSERT_FALSE(success);
  ASSERT_EQ(lm->logbuf_offset, saved_offset);
  ASSERT_EQ(lm->GetCurrentLSN(), saved_lsn);
}

// logbuf_mb = 0; record size exceeds logbuf_size, returns false immediately
TEST_F(LogManagerTests, DirUpdate_ZeroSizeBuffer) {
  NewLogManager(0);

  bool success = lm->LogDirUpdate(0, yase::PageId(1, 0), 0, 5, true, true, 4, true, true);
  ASSERT_FALSE(success);
}

// Fill buffer to within one byte of needed space; auto-flush triggers, record lands at buffer start
TEST_F(LogManagerTests, DirUpdate_AutoFlush) {
  NewLogManager();

  uint32_t dir_rec_size = sizeof(yase::LogRecord) + sizeof(DirPayload) + sizeof(yase::LogManager::LSN);
  lm->logbuf_offset = lm->logbuf_size - (dir_rec_size - 1);
  lm->current_lsn = lm->logbuf_offset;

  yase::PageId dir_pid(1, 0);
  bool success = lm->LogDirUpdate(0, dir_pid, 3, 7, true, true, 6, true, true);
  ASSERT_TRUE(success);

  ASSERT_GT(lm->durable_lsn, 0);
  ASSERT_EQ(lm->logbuf_offset, dir_rec_size);

  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, yase::LogRecord::DirUpdate);
  ASSERT_EQ(rec->rid, dir_pid.value);

  DirPayload *p = (DirPayload *)rec->payload;
  ASSERT_EQ(p->entry_idx, (uint32_t)3);
  ASSERT_EQ(p->old_free_slots, (uint16_t)7);
  ASSERT_EQ(p->old_allocated, true);
  ASSERT_EQ(p->old_created, true);
  ASSERT_EQ(p->new_free_slots, (uint16_t)6);
  ASSERT_EQ(p->new_allocated, true);
  ASSERT_EQ(p->new_created, true);

}

// Three consecutive DirUpdate records; LSN checksum and byte offset match pre-write current_lsn
TEST_F(LogManagerTests, DirUpdate_MultipleLSNOffsets) {
  NewLogManager();

  uint32_t dir_rec_size = sizeof(yase::LogRecord) + sizeof(DirPayload) + sizeof(yase::LogManager::LSN);

  for (uint32_t i = 0; i < 3; ++i) {
    yase::PageId dir_pid(1, i);
    uint64_t pre_lsn = lm->GetCurrentLSN();
    uint16_t old_fs = (uint16_t)(10 - i);
    uint16_t new_fs = (uint16_t)(10 - i - 1);

    bool success = lm->LogDirUpdate(0, dir_pid, i,
                                    old_fs, true, (bool)(i % 2 == 0),
                                    new_fs, true, (bool)(i % 2 == 0));
    ASSERT_TRUE(success);

    yase::LogRecord *rec = (yase::LogRecord *)(lm->logbuf + pre_lsn);
    ASSERT_EQ(rec->type, yase::LogRecord::DirUpdate);
    ASSERT_EQ(rec->rid, dir_pid.value);
    ASSERT_EQ(rec->payload_size, sizeof(DirPayload));
    ASSERT_EQ(rec->GetChecksum(), pre_lsn);

    DirPayload *p = (DirPayload *)rec->payload;
    ASSERT_EQ(p->entry_idx, i);
    ASSERT_EQ(p->old_free_slots, old_fs);
    ASSERT_EQ(p->old_allocated, true);
    ASSERT_EQ(p->old_created, (bool)(i % 2 == 0));
    ASSERT_EQ(p->new_free_slots, new_fs);
    ASSERT_EQ(p->new_allocated, true);
    ASSERT_EQ(p->new_created, (bool)(i % 2 == 0));

    ASSERT_EQ(lm->GetCurrentLSN(), pre_lsn + dir_rec_size);
  }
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
  bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Durable LSN should remain 0 - no flush yet
  ASSERT_EQ(lm->GetDurableLSN(), 0);

  bool succeed = lm->Flush();
  ASSERT_TRUE(succeed);
  ASSERT_EQ(lm->GetDurableLSN(),
            (sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize));
  ASSERT_EQ(lm->GetDurableLSN(), lm->GetCurrentLSN());
}

// Filling the log buffer should trigger an automatic flush; a final flush syncs any remainder
TEST_F(LogManagerTests, FlushDuringInsert) {
  static const uint32_t kRecordSize = 128;
  NewLogManager();

  uint64_t size_per_rec = sizeof(yase::LogRecord) + sizeof(yase::LogManager::LSN) + kRecordSize;
  uint64_t nrecs_on_flush = 1024 * 1024 / size_per_rec;

  // Insert nrecs_on_flush records — buffer fills but auto-flush should not trigger yet
  for (uint32_t i = 0; i < nrecs_on_flush; ++i) {
    yase::RID rid(i);
    bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);
  }
  ASSERT_EQ(lm->GetDurableLSN(), 0);

  // Insert one more, should trigger a flush
  yase::RID rid(500);
  bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  ASSERT_EQ(lm->GetDurableLSN(), nrecs_on_flush * size_per_rec);

  // Issue a final flush
  bool succeed = lm->Flush();
  ASSERT_TRUE(succeed);
  ASSERT_EQ(lm->GetDurableLSN(), lm->GetCurrentLSN());
}

// Uninitialize should flush any remaining buffer contents to disk before closing the log file
TEST_F(LogManagerTests, ExitFlush) {
  NewLogManager();

  // Write something to the log buffer
  std::string str("test text in logbuf");
  memcpy(lm->logbuf, str.c_str(), str.size());
  lm->logbuf_offset = str.size();

  // Uninitialize here instead of TearDown to inspect the file before cleanup
  LogManager::Uninitialize();
  lm = nullptr;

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

  bool success = lm->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(lm->GetDurableLSN(), 0);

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
    bool success = lm->LogInsert(0, rid, tls_rec_arena, kRecordSize);
    ASSERT_TRUE(success);

    uint64_t expected_durable = lm->GetCurrentLSN();
    success = lm->Flush();
    ASSERT_TRUE(success);

    ASSERT_EQ(lm->GetDurableLSN(), expected_durable);
    ASSERT_GT(lm->GetDurableLSN(), prev_durable_lsn);
    prev_durable_lsn = lm->GetDurableLSN();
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
  bool success = lm->LogUpdate(t.GetTimestamp(), rid, tls_rec_arena, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);
  ASSERT_EQ(lm->durable_lsn, 0);
  uint32_t rec_size = sizeof(LogRecord) + sizeof(LogManager::LSN) + 2 * kRecordSize;
  ASSERT_EQ(lm->current_lsn, rec_size);
  t.Commit();
  uint32_t commit_rec_size = sizeof(LogManager::LSN) + sizeof(LogRecord);
  ASSERT_EQ(lm->durable_lsn, rec_size + commit_rec_size);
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

  bool success = lm->LogInsert(tid, rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Verify Insert record before commit
  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, LogRecord::Insert);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->GetChecksum(), 0);

  // Commit writes LogCommit, flushes, then writes LogEnd
  ASSERT_TRUE(t.Commit());
  ASSERT_TRUE(t.IsCommitted());

  // Insert + Commit were flushed
  ASSERT_EQ(lm->GetDurableLSN(), insert_rec_size + commit_rec_size);

  // LogEnd now sits at buffer[0] after the flush reset logbuf_offset
  ASSERT_EQ(lm->logbuf_offset, end_rec_size);
  rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, LogRecord::End);
  ASSERT_EQ(rec->tid, tid);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->GetChecksum(), lm->GetDurableLSN());
  ASSERT_EQ(lm->GetCurrentLSN(), lm->GetDurableLSN() + end_rec_size);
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

  bool success = lm->LogInsert(tid, rid, tls_rec_arena, kRecordSize);
  ASSERT_TRUE(success);

  // Verify Insert record before abort
  yase::LogRecord *rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, LogRecord::Insert);
  ASSERT_EQ(rec->rid, rid.value);
  ASSERT_EQ(rec->payload_size, kRecordSize);
  ASSERT_EQ(rec->GetChecksum(), 0);

  // Abort writes LogAbort, flushes, then writes LogEnd
  ASSERT_NE(t.Abort(), Transaction::kInvalidTimestamp);
  ASSERT_TRUE(t.IsAborted());

  // Insert + Abort were flushed
  ASSERT_EQ(lm->GetDurableLSN(), insert_rec_size + abort_rec_size);

  // LogEnd now sits at buffer[0] after the flush reset logbuf_offset
  ASSERT_EQ(lm->logbuf_offset, end_rec_size);
  rec = (yase::LogRecord *)lm->logbuf;
  ASSERT_EQ(rec->type, LogRecord::End);
  ASSERT_EQ(rec->tid, tid);
  ASSERT_EQ(rec->payload_size, 0);
  ASSERT_EQ(rec->GetChecksum(), lm->GetDurableLSN());
  ASSERT_EQ(lm->GetCurrentLSN(), lm->GetDurableLSN() + end_rec_size);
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
      bool success = log->LogInsert(0, rid, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else if (op == 1) {
      bool success = log->LogUpdate(0, rid, tls_rec_arena, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else {
      bool success = log->LogDelete(0, rid, tls_rec_arena, kRecordSize);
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
    threads.push_back(new std::thread(insert_log, i, lm));
  }

  // Wait for all threads to finish
  for (auto &t : threads) {
    t->join();
    delete t;
  }

  ASSERT_EQ(lm->GetDurableLSN(), 0);
  bool success = lm->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(lm->GetDurableLSN(), lm->GetCurrentLSN());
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
    ASSERT_TRUE(lm->LogInsert(0, rid, tls_rec_arena, kRecordSize));
  }

  std::vector<std::thread *> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(new std::thread(concurrent_flush, lm));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  ASSERT_EQ(lm->GetDurableLSN(), lm->GetCurrentLSN());
}

static const uint32_t kAutoFlushOps = 2000;
void mixed_log(yase::LogManager *log) {
  static const uint32_t kRecordSize = 128;
  for (uint32_t i = 0; i < kAutoFlushOps; ++i) {
    yase::RID rid(i);
    if (i % 2 == 0) {
      bool success = log->LogInsert(0, rid, tls_rec_arena, kRecordSize);
      ASSERT_TRUE(success);
    } else {
      bool success = log->LogDelete(0, rid, tls_rec_arena, kRecordSize);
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
    threads.push_back(new std::thread(mixed_log, lm));
  }

  for (auto &t : threads) {
    t->join();
    delete t;
  }

  // At least one auto-flush must have fired given total volume > 1MB
  ASSERT_GT(lm->GetDurableLSN(), 0);

  bool success = lm->Flush();
  ASSERT_TRUE(success);
  ASSERT_EQ(lm->GetDurableLSN(), lm->GetCurrentLSN());
}

}  // namespace yase

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}


// Here's everything done so far that supports Immediate Update recovery:
//
//   WAL compliance — log before every data modification:
//   - Table::Insert — AllocateSlot → LogInsert → WriteSlot ✓
//   - Table::Update — LogUpdate → Update ✓
//   - Table::Delete — LogDelete → Delete ✓
//   - File::AllocatePage — LogDirUpdate → set entry ✓
//   - File::DeallocatePage — LogDirUpdate → set entry ✓
//   - File::ScavengePage — LogDirUpdate → set entry ✓
//   - Table::Insert dir update — LogDirUpdate → decrement free_slots ✓
//   - Table::Delete dir update — LogDirUpdate → increment free_slots ✓
//
//   Log is always ahead of pages on disk:
//   - Buffer manager eviction flushes log before flushing dirty page ✓
//   - Buffer manager destructor flushes log before flushing all dirty pages ✓
//
//   Transaction lifecycle logged and flushed:
//   - Transaction::Commit — LogCommit → Flush → LogEnd ✓
//   - Transaction::Abort — LogAbort → Flush → LogEnd ✓
//
//   Log record types defined:
//   - Insert, Update, Delete, Commit, Abort, End, DirUpdate ✓
//
//   ---
//   What's still missing for Immediate Update recovery:
//
//   1. No TID in data records — can't link Insert/Update/Delete/DirUpdate to their transaction
//   2. No before-images — can't undo Update, Delete, or DirUpdate
//   3. O_TRUNC on Initialize — log is wiped on restart, recovery can't read it
//
//   These three are the remaining logging gaps before recovery can be written.
