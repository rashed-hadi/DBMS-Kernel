// DBMS Kernel
// Author - Rashed Hadi

#include <cstdint>
#include <cstring>
#include <string>
#include <sys/stat.h>

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Log/log_manager.h>
#include <Recovery/recovery.h>
#include <Storage/buffer_manager.h>
#include <Storage/table.h>

namespace dbms_kernel {

static const uint32_t kRecordSize = 8;
static const uint32_t kPoolSize   = 50;
static const char *kTableName     = "recovery_test_table";
static const char *kLogFile       = "recovery_log";

class RecoveryTests : public ::testing::Test {
 protected:
  Table *table = nullptr;

  void SetUp() override {
    Cleanup();
    LogManager::Initialize(kLogFile, 1);
    BufferManager::Initialize(kPoolSize);
  }

  void TearDown() override {
    if (RecoveryManager::Get()) RecoveryManager::Uninitialize();
    if (BufferManager::Get()) BufferManager::Uninitialize();
    if (LogManager::Get()) LogManager::Uninitialize();
    delete table;
    table = nullptr;
    Cleanup();
  }

  void Cleanup() {
    EXPECT_EQ(0, system(("rm -f " + std::string(kTableName) + " " +
                         std::string(kTableName) + ".dir " + std::string(kLogFile)).c_str()));
  }

  void NewTable() {
    table = new Table(kTableName, kRecordSize);
    ASSERT_NE(table, nullptr);
  }

  // Simulate crash: flush log to disk but do NOT flush dirty pages
  // dirty page changes are lost, as if the process was killed
  void SimulateCrash() {
    LogManager::Get()->Flush();
    BufferManager *bm = BufferManager::Get();
    // set dirty then uninit
    for (uint32_t i = 0; i < bm->page_count; i++) {
      bm->page_frames[i].SetDirty(false);
    }
    BufferManager::Uninitialize();
    LogManager::Uninitialize();
  }

  // Simulate crash after flushing pages: both log and pages are on disk
  // represents pages that were evicted to disk before the crash
  void SimulateCrashAfterPageFlush() {
    LogManager::Get()->Flush();
    BufferManager::Get()->FlushAllDirtyPages();
    BufferManager::Uninitialize();
    LogManager::Uninitialize();
  }

  // Re-initialize systems and run recovery.
  // same table with the new BM to open logs from old log
  void Recover() {
    LogManager::Initialize(kLogFile, 1);
    BufferManager::Initialize(kPoolSize);
    BufferManager::Get()->RegisterFile(&table->file);
    BufferManager::Get()->RegisterFile(table->file.GetDir());
    RecoveryManager::Initialize();
  }
};

// -------
// Analyze
// -------

// Empty log produces no user transactions in the table.
// TID 0 is pre-seeded as Ended (system operations); no user TIDs should appear.
TEST_F(RecoveryTests, Analyze_EmptyLog) {
  NewTable();
  LogManager::Get()->TruncateLog();
  SimulateCrash();
  Recover();
  for (auto &entry : RecoveryManager::Get()->tx_table) {
    ASSERT_EQ(entry.first, (uint64_t)0) << "unexpected user TID " << entry.first;
  }
}

// transaction that committed appears as ended in tx table
// commit writes commit and end record
TEST_F(RecoveryTests, Analyze_CommittedTx) {
  NewTable();
  Transaction t;
  uint64_t val = 42;
  table->Insert(&t, (char *)&val);
  uint64_t tid = t.GetTimestamp();
  t.Commit();

  SimulateCrash();
  Recover();

  ASSERT_EQ(RecoveryManager::Get()->tx_table.at(tid), RecoveryManager::Ended);
}

// transaction that never committed appears as InFlight in tx table
TEST_F(RecoveryTests, Analyze_InFlightTx) {
  NewTable();
  Transaction t;
  uint64_t val = 42;
  table->Insert(&t, (char *)&val);
  uint64_t tid = t.GetTimestamp();

  SimulateCrash();
  Recover();

  ASSERT_EQ(RecoveryManager::Get()->tx_table.at(tid), RecoveryManager::InFlight);
}

// ----
// Redo
// ----

// Test if redo skips inflight transactions
TEST_F(RecoveryTests, Redo_SkipsInFlight) {
  NewTable();

  // Insert and commit
  Transaction t1;
  uint64_t committed_val = 11;
  RID committed_rid = table->Insert(&t1, (char *)&committed_val);
  ASSERT_TRUE(committed_rid.IsValid());
  t1.Commit();

  // Insert without commit (inflight)
  Transaction t2;
  uint64_t inflight_val = 22;
  RID inflight_rid = table->Insert(&t2, (char *)&inflight_val);
  ASSERT_TRUE(inflight_rid.IsValid());

  SimulateCrash();

  // Setup recovery with redo only
  LogManager::Initialize(kLogFile, 1);
  BufferManager::Initialize(kPoolSize);
  BufferManager::Get()->RegisterFile(&table->file);
  BufferManager::Get()->RegisterFile(table->file.GetDir());
  RecoveryManager::instance = new RecoveryManager();
  RecoveryManager::Get()->Analyze();
  RecoveryManager::Get()->Redo();

  // inflight was not commited or redone so should not read
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, committed_rid, &out));
  ASSERT_EQ(out, committed_val);
  ASSERT_FALSE(table->Read(nullptr, inflight_rid, &out));
}

// Test if committed insert is redone
TEST_F(RecoveryTests, Redo_Insert) {
  NewTable();

  // insert then crash with no flush
  Transaction t;
  uint64_t val = 55;
  RID rid = table->Insert(&t, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  t.Commit();

  SimulateCrash();
  Recover();

  // check if redone
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, val);
}

// Test if a commited update is redone if crash did not let it flush to disk
TEST_F(RecoveryTests, Redo_CommittedUpdate) {
  NewTable();

  // Insert and flush to disk
  Transaction t1;
  uint64_t original = 111;
  RID rid = table->Insert(&t1, (char *)&original);
  ASSERT_TRUE(rid.IsValid());
  t1.Commit();
  BufferManager::Get()->FlushAllDirtyPages();

  // Update the value and commit the crash before flush
  Transaction t2;
  uint64_t updated = 999;
  ASSERT_TRUE(table->Update(&t2, rid, (char *)&updated));
  t2.Commit();

  SimulateCrash();
  Recover();

  // read should get updated value although it didnt flush before crash
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, updated);
}

// Test if DirUpdate is redone
TEST_F(RecoveryTests, Redo_DirUpdate) {
  NewTable();

  // insert
  Transaction t;
  uint64_t val = 77;
  RID rid = table->Insert(&t, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  t.Commit();

  // Get dir page info before crash
  uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = rid.GetPageNum() / entries_per_dir_page;
  uint32_t entry_idx    = rid.GetPageNum() % entries_per_dir_page;
  int dir_file_id  = table->file.dir.GetId();

  // Crash without flushing
  SimulateCrash();
  Recover();

  // Pin the directory page and check that its entry was restored to after-image
  PageId dir_pid(dir_file_id, dir_page_num);
  Page *dir_page = BufferManager::Get()->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  DirectoryPage *dirp = dir_page->GetDirPage();
  DirectoryPage::Entry &e = dirp->entries[entry_idx];
  ASSERT_TRUE(e.allocated);
  ASSERT_TRUE(e.created);
  // also check if datapage cap decreased
  ASSERT_EQ(e.free_slots, DataPage::GetCapacity(kRecordSize) - 1);
  BufferManager::Get()->UnpinPage(dir_page);
}

// Test if a commit delte is redone if crash did not let it flush to disk
TEST_F(RecoveryTests, Redo_CommittedDelete) {
  NewTable();

  // Insert and flush to disk
  Transaction t1;
  uint64_t val = 77;
  RID rid = table->Insert(&t1, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  t1.Commit();
  BufferManager::Get()->FlushAllDirtyPages();

  // Delete and commit then crash
  Transaction t2;
  ASSERT_TRUE(table->Delete(&t2, rid));
  t2.Commit();

  SimulateCrash();
  Recover();

  // cant read it since delete was redone
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, rid, &out));
}

// ----
// Undo
// ----

// Test if undo skips commited transactions
TEST_F(RecoveryTests, Undo_SkipsCommitted) {
  NewTable();

  // insert and commit
  Transaction t;
  uint64_t val = 88;
  RID rid = table->Insert(&t, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  t.Commit();

  // Flush and crash
  SimulateCrashAfterPageFlush();

  // Setup recovery with undo only
  LogManager::Initialize(kLogFile, 1);
  BufferManager::Initialize(kPoolSize);
  BufferManager::Get()->RegisterFile(&table->file);
  BufferManager::Get()->RegisterFile(table->file.GetDir());
  RecoveryManager::instance = new RecoveryManager();
  RecoveryManager::Get()->Analyze();
  RecoveryManager::Get()->Undo();

  // make sure insert not undone
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, val);
}

// In-flight insert is undone/deleted
// Committed record survives, uncommitted record is removed
TEST_F(RecoveryTests, Undo_InFlightInsert) {
  NewTable();

  // Insert with commit
  Transaction t1;
  uint64_t committed_val = 100;
  RID committed_rid = table->Insert(&t1, (char *)&committed_val);
  ASSERT_TRUE(committed_rid.IsValid());
  t1.Commit();

  // Insert wit no commit (inflight)
  Transaction t2;
  uint64_t inflight_val = 200;
  RID inflight_rid = table->Insert(&t2, (char *)&inflight_val);
  ASSERT_TRUE(inflight_rid.IsValid());

  // Flush both records to disk then crash
  SimulateCrashAfterPageFlush();
  Recover();

  // can only read commited one, inflight one deleted/undone
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, committed_rid, &out));
  ASSERT_EQ(out, committed_val);
  ASSERT_FALSE(table->Read(nullptr, inflight_rid, &out));
}

// In-flight delete is undone/written
// before-image is written back to the slot
TEST_F(RecoveryTests, Undo_Delete) {
  NewTable();

  // Insert and commit
  Transaction t1;
  uint64_t val = 33;
  RID rid = table->Insert(&t1, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  t1.Commit();
  BufferManager::Get()->FlushAllDirtyPages();

  // Delete without commit (InFlight)
  Transaction t2;
  ASSERT_TRUE(table->Delete(&t2, rid));

  // Flush and crash
  SimulateCrashAfterPageFlush();
  Recover();

  // check if before image present
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, val);
}

// In-flight update is rolled back to the before-image
TEST_F(RecoveryTests, Undo_InFlightUpdate) {
  NewTable();

  // update with commit
  Transaction t1;
  uint64_t original = 50;
  RID rid = table->Insert(&t1, (char *)&original);
  ASSERT_TRUE(rid.IsValid());
  t1.Commit();
  BufferManager::Get()->FlushAllDirtyPages();

  // update without commit (inflight)
  Transaction t2;
  uint64_t updated = 999;
  ASSERT_TRUE(table->Update(&t2, rid, (char *)&updated));

  // Flush then crash
  SimulateCrashAfterPageFlush();
  Recover();

  // check that update was rolled back
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, original);
}

// In-flight DirUpdate is undone
TEST_F(RecoveryTests, Undo_DirUpdate) {
  NewTable();

  // Insert and commit
  Transaction t1;
  uint64_t val1 = 10;
  RID rid1 = table->Insert(&t1, (char *)&val1);
  ASSERT_TRUE(rid1.IsValid());
  t1.Commit();
  BufferManager::Get()->FlushAllDirtyPages();

  // Capture directory entry info after commit
  uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = rid1.GetPageNum() / entries_per_dir_page;
  uint32_t entry_idx    = rid1.GetPageNum() % entries_per_dir_page;
  int dir_file_id  = table->file.dir.GetId();

  PageId dir_pid(dir_file_id, dir_page_num);
  Page *dir_page = BufferManager::Get()->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  uint16_t before_free_slots = dir_page->GetDirPage()->entries[entry_idx].free_slots;
  BufferManager::Get()->UnpinPage(dir_page);

  // Second insert to decrement free slots then no commit
  Transaction t2;
  uint64_t val2 = 20;
  RID rid2 = table->Insert(&t2, (char *)&val2);
  ASSERT_TRUE(rid2.IsValid());

  // Flush and crash
  SimulateCrashAfterPageFlush();
  Recover();

  // Undo must restore the directory entry to before the in-flight insert
  Page *dir_page2 = BufferManager::Get()->PinPage(dir_pid);
  ASSERT_NE(dir_page2, nullptr);
  DirectoryPage::Entry &e = dir_page2->GetDirPage()->entries[entry_idx];
  ASSERT_EQ(e.free_slots, before_free_slots);
  BufferManager::Get()->UnpinPage(dir_page2);
}

// ----------------
// Initialize
// ----------------

// After recovery the log file is truncated to zero bytes
TEST_F(RecoveryTests, Initialize_LogTruncated) {
  NewTable();
  Transaction t;
  uint64_t val = 42;
  table->Insert(&t, (char *)&val);
  t.Commit();

  SimulateCrash();
  Recover();

  // check logfile status
  struct stat s;
  ASSERT_EQ(stat(kLogFile, &s), 0);
  ASSERT_EQ(s.st_size, 0);
}

// Test if recovery writes abort and end records for each in-flight transaction
TEST_F(RecoveryTests, Initialize_AbortEndForInFlight) {
  NewTable();

  // insert with no commit then crash
  Transaction t;
  uint64_t val = 42;
  table->Insert(&t, (char *)&val);
  uint64_t tid = t.GetTimestamp();

  // flush and crash
  SimulateCrashAfterPageFlush();

  // setup recovery with no truncate
  LogManager::Initialize(kLogFile, 1);
  BufferManager::Initialize(kPoolSize);
  BufferManager::Get()->RegisterFile(&table->file);
  BufferManager::Get()->RegisterFile(table->file.GetDir());
  RecoveryManager::instance = new RecoveryManager();
  RecoveryManager::Get()->Analyze();
  RecoveryManager::Get()->Redo();
  RecoveryManager::Get()->Undo();
  LogManager::Get()->Flush();

  // find abort and end records for the in-flight tid
  bool found_abort = false, found_end = false;
  uint64_t offset = 0, next_offset = 0;
  LogRecord *rec = LogManager::Get()->ReadRecord(offset, &next_offset);
  while (rec != nullptr) {
    if (rec->tid == tid) {
      if (rec->type == LogRecord::Abort) found_abort = true;
      if (rec->type == LogRecord::End)   found_end   = true;
    }
    delete[] rec;
    rec = LogManager::Get()->ReadRecord(next_offset, &next_offset);
  }

  ASSERT_TRUE(found_abort);
  ASSERT_TRUE(found_end);
}

}  // namespace dbms_kernel

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
