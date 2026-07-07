// DBMS Kernel
// Author - Rashed Hadi

#include <atomic>
#include <sys/stat.h>
#include <thread>
#include <unordered_set>

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Lock/lock_manager.h>
#include <Storage/buffer_manager.h>
#include <Storage/page.h>
#include <Storage/table.h>

static const uint32_t kRecordSize = 8;
static const uint32_t kPoolSize   = 200;

class TableTests : public ::testing::Test {
 protected:
  std::string table_name;
  dbms_kernel::Table *table = nullptr;

  void SetUp() override {
    table_name = "test_table";
    int ret = system(("rm -rf " + table_name + " " + table_name + ".dir").c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
    dbms_kernel::BufferManager::Initialize(kPoolSize);
    // lock manager is initialized alongside the buffer pool so tests can pass
    // real Transaction objects; tests that pass nullptr as tx are unaffected
    // since Table only calls into the lock manager when tx is non-null
    dbms_kernel::LockManager::Initialize();
  }

  void TearDown() override {
    dbms_kernel::LockManager::Uninitialize();
    dbms_kernel::BufferManager::Uninitialize();
    delete table;
    table = nullptr;
    int ret = system(("rm -rf " + table_name + " " + table_name + ".dir").c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }

  void NewTable() {
    table = new dbms_kernel::Table(table_name, kRecordSize);
    ASSERT_NE(table, nullptr);
  }
};

// ------------
// Construction
// ------------

// record_size is stored correctly after construction
TEST_F(TableTests, InitRecordSize) {
  NewTable();
  ASSERT_EQ(table->record_size, kRecordSize);
}

// next_free_pid is valid immediately after construction (constructor pre-allocates one page)
TEST_F(TableTests, InitNextFreePid) {
  NewTable();
  ASSERT_TRUE(table->next_free_pid.IsValid());
}

// Underlying file has exactly 1 data page after construction
TEST_F(TableTests, InitPageCount) {
  NewTable();
  ASSERT_EQ(table->file.GetPageCount(), 1u);
}

// The pre-allocated page's directory entry has allocated=true, created=true,
// and free_slots equal to DataPage::GetCapacity(record_size)
TEST_F(TableTests, InitDirectoryEntry) {
  NewTable();
  auto *bm = dbms_kernel::BufferManager::Get();
  dbms_kernel::PageId dir_pid(table->file.GetDir()->GetId(), 0);
  dbms_kernel::Page *dir_page = bm->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  dbms_kernel::DirectoryPage *dp = dir_page->GetDirPage();
  ASSERT_TRUE(dp->entries[0].allocated);
  ASSERT_TRUE(dp->entries[0].created);
  ASSERT_EQ(dp->entries[0].free_slots, dbms_kernel::DataPage::GetCapacity(kRecordSize));
  bm->UnpinPage(dir_page);
}

// Physical data file and .dir file both exist on disk after construction
TEST_F(TableTests, InitFileOnDisk) {
  NewTable();
  struct stat s;
  ASSERT_EQ(stat(table_name.c_str(), &s), 0);
  ASSERT_EQ(stat((table_name + ".dir").c_str(), &s), 0);
}

// ------
// Insert
// ------

// Single Insert returns a valid RID
TEST_F(TableTests, InsertReturnsValidRID) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
}

// First Insert gets slot 0, second gets slot 1; slots are strictly ascending within a page
TEST_F(TableTests, InsertSlotSequential) {
  NewTable();
  for (uint32_t i = 0; i < 5; ++i) {
    uint64_t val = i;
    dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
    ASSERT_TRUE(rid.IsValid());
    ASSERT_EQ(rid.GetSlotId(), i);
  }
}

// RID returned by Insert has the correct page number (matches next_free_pid)
TEST_F(TableTests, InsertPageNumMatch) {
  NewTable();
  uint32_t expected_page = table->next_free_pid.GetPageNum();
  uint64_t val = 0;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_EQ(rid.GetPageNum(), expected_page);
}

// Insert a value then Read it back via the returned RID; value matches exactly
TEST_F(TableTests, InsertReadback) {
  NewTable();
  uint64_t val = 0xDEADBEEF;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, val);
}

// Inserting exactly GetCapacity() records fills page 0 with slots 0..N-1; no new page created
TEST_F(TableTests, InsertFillPage) {
  NewTable();
  uint16_t cap = dbms_kernel::DataPage::GetCapacity(kRecordSize);
  for (uint16_t i = 0; i < cap; ++i) {
    uint64_t val = i;
    dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
    ASSERT_TRUE(rid.IsValid());
    ASSERT_EQ(rid.GetSlotId(), i);
    ASSERT_EQ(rid.GetPageNum(), 0u);
  }
  ASSERT_EQ(table->file.GetPageCount(), 1u);
}

// Inserting one record beyond page capacity allocates a new page;
// the overflow record has page_num=1 and slot=0
TEST_F(TableTests, InsertPageOverflow) {
  NewTable();
  uint16_t cap = dbms_kernel::DataPage::GetCapacity(kRecordSize);
  for (uint16_t i = 0; i < cap; ++i) {
    uint64_t val = i;
    table->Insert(nullptr, (char *)&val);
  }
  uint64_t val = 999;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_EQ(rid.GetPageNum(), 1u);
  ASSERT_EQ(rid.GetSlotId(), 0u);
}

// After N inserts on a fresh page, the directory entry shows GetCapacity()-N free_slots
TEST_F(TableTests, InsertDirectoryFreeSlots) {
  NewTable();
  static const uint32_t kInserts = 5;
  for (uint32_t i = 0; i < kInserts; ++i) {
    uint64_t val = i;
    table->Insert(nullptr, (char *)&val);
  }
  auto *bm = dbms_kernel::BufferManager::Get();
  dbms_kernel::PageId dir_pid(table->file.GetDir()->GetId(), 0);
  dbms_kernel::Page *dir_page = bm->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  dbms_kernel::DirectoryPage *dp = dir_page->GetDirPage();
  ASSERT_EQ(dp->entries[0].free_slots, dbms_kernel::DataPage::GetCapacity(kRecordSize) - kInserts);
  bm->UnpinPage(dir_page);
}

// ----
// Read
// ----

// Read with a default-constructed (invalid) RID returns false
TEST_F(TableTests, ReadInvalidRID) {
  NewTable();
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, dbms_kernel::RID(), &out));
}

// Read with a RID pointing to a page number beyond the allocated range returns false
TEST_F(TableTests, ReadNonExistentPage) {
  NewTable();
  dbms_kernel::RID rid(dbms_kernel::PageId(table->GetFileId(), 999), 0);
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, rid, &out));
}

// Read on a slot that was deleted returns false
TEST_F(TableTests, ReadDeletedRecord) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_TRUE(table->Delete(nullptr, rid));
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, rid, &out));
}

// Insert N records then Read each back; all values match what was inserted
TEST_F(TableTests, ReadMultipleRecords) {
  NewTable();
  static const uint32_t kRecords = 10;
  std::vector<dbms_kernel::RID> rids;
  for (uint32_t i = 0; i < kRecords; ++i) {
    uint64_t val = i;
    dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
    ASSERT_TRUE(rid.IsValid());
    rids.push_back(rid);
  }
  for (uint32_t i = 0; i < kRecords; ++i) {
    uint64_t out = 0;
    ASSERT_TRUE(table->Read(nullptr, rids[i], &out));
    ASSERT_EQ(out, (uint64_t)i);
  }
}

// ------
// Delete
// ------

// Delete with a default-constructed (invalid) RID returns false
TEST_F(TableTests, DeleteInvalidRID) {
  NewTable();
  ASSERT_FALSE(table->Delete(nullptr, dbms_kernel::RID()));
}

// Delete on a slot that was never occupied returns false
TEST_F(TableTests, DeleteEmptySlot) {
  NewTable();
  dbms_kernel::RID rid(dbms_kernel::PageId(table->GetFileId(), 0), 0);
  ASSERT_FALSE(table->Delete(nullptr, rid));
}

// Insert then Delete the same record returns true
TEST_F(TableTests, DeleteAfterInsert) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_TRUE(table->Delete(nullptr, rid));
}

// Deleting the same record twice: first call returns true, second returns false
TEST_F(TableTests, DeleteTwice) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_TRUE(table->Delete(nullptr, rid));
  ASSERT_FALSE(table->Delete(nullptr, rid));
}

// After Delete, the directory entry free_slots for that page is incremented by 1
TEST_F(TableTests, DeleteFreeSlotsUpdate) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  auto *bm = dbms_kernel::BufferManager::Get();
  dbms_kernel::PageId dir_pid(table->file.GetDir()->GetId(), 0);

  // capture free_slots before delete
  dbms_kernel::Page *dir_page = bm->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  uint16_t before = dir_page->GetDirPage()->entries[0].free_slots;
  bm->UnpinPage(dir_page);

  ASSERT_TRUE(table->Delete(nullptr, rid));

  // capture free_slots after delete
  dir_page = bm->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  uint16_t after = dir_page->GetDirPage()->entries[0].free_slots;
  bm->UnpinPage(dir_page);

  ASSERT_EQ(after, before + 1);
}

// After Delete, Read on the same RID returns false
TEST_F(TableTests, DeleteReadAfter) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());
  ASSERT_TRUE(table->Delete(nullptr, rid));
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, rid, &out));
}

// ------
// Update
// ------

// Update with a default-constructed (invalid) RID returns false
TEST_F(TableTests, UpdateInvalidRID) {
  NewTable();
  uint64_t val = 42;
  ASSERT_FALSE(table->Update(nullptr, dbms_kernel::RID(), (char *)&val));
}

// Update on a slot that was never occupied returns false
TEST_F(TableTests, UpdateEmptySlot) {
  NewTable();
  dbms_kernel::RID rid(dbms_kernel::PageId(table->GetFileId(), 0), 0);
  uint64_t val = 42;
  ASSERT_FALSE(table->Update(nullptr, rid, (char *)&val));
}

// Insert then Update the record; subsequent Read returns the new value
TEST_F(TableTests, UpdateAfterInsert) {
  NewTable();
  uint64_t original = 10;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&original);
  ASSERT_TRUE(rid.IsValid());
  uint64_t updated = 999;
  ASSERT_TRUE(table->Update(nullptr, rid, (char *)&updated));
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, updated);
}

// Update record N; Read on record N-1 and N+1 returns their original values unchanged
TEST_F(TableTests, UpdateDoesNotAffectOthers) {
  NewTable();
  uint64_t vals[3] = {10, 20, 30};
  dbms_kernel::RID rids[3];
  for (int i = 0; i < 3; ++i) {
    rids[i] = table->Insert(nullptr, (char *)&vals[i]);
    ASSERT_TRUE(rids[i].IsValid());
  }
  uint64_t updated = 999;
  ASSERT_TRUE(table->Update(nullptr, rids[1], (char *)&updated));
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rids[1], &out));
  ASSERT_EQ(out, updated);
  ASSERT_TRUE(table->Read(nullptr, rids[0], &out));
  ASSERT_EQ(out, vals[0]);
  ASSERT_TRUE(table->Read(nullptr, rids[2], &out));
  ASSERT_EQ(out, vals[2]);
}

// -----------------
// Mixed Operations
// -----------------

// Single-threaded end-to-end test: insert full pages, read back, delete evens,
// update odds, then re-insert into freed slots
GTEST_TEST(Table, SimpleTableTest) {
  static const uint32_t kRecordSize = 8;
  static const uint32_t MB = 1024 * 1024;
  static const uint32_t kDataSize = 4 * MB;
  static const uint32_t kPageCount = 50;

  dbms_kernel::BufferManager::Initialize(kPageCount);

  dbms_kernel::Table table("mytable", kRecordSize);
  uint16_t max_nrecs_per_page = dbms_kernel::DataPage::GetCapacity(kRecordSize);

  for (uint32_t p = 0; p < kDataSize / PAGE_SIZE; ++p) {
    for (uint64_t i = 0; i < max_nrecs_per_page; ++i) {
      char *record = (char *)&i;
      dbms_kernel::RID rid = table.Insert(nullptr, record);
      ASSERT_TRUE(rid.IsValid());
      ASSERT_EQ(rid.GetSlotId(), i % max_nrecs_per_page);
      ASSERT_EQ(rid.GetPageNum(), p);
    }
  }

  uint64_t value = 0;
  uint32_t deleted = 0;
  for (uint32_t p = 0; p < kDataSize / PAGE_SIZE; ++p) {
    for (uint64_t i = 0; i < max_nrecs_per_page; ++i) {
      dbms_kernel::RID rid(dbms_kernel::PageId(table.GetFileId(), p), i);

      bool success = table.Read(nullptr, rid, (void *)&value);
      ASSERT_TRUE(success);
      ASSERT_EQ(value, i);

      if (i % 2 == 0) {
        success = table.Delete(nullptr, rid);
        ASSERT_TRUE(success);
        ++deleted;
      }
    }
  }

  uint32_t p = 0;
  for (uint64_t i = 1; i < max_nrecs_per_page; i += 2) {
    uint64_t v = i + 27;
    char *record = (char *)&v;
    dbms_kernel::RID rid(dbms_kernel::PageId(table.GetFileId(), p), i);
    bool success = table.Update(nullptr, rid, record);
    ASSERT_TRUE(success);

    success = table.Read(nullptr, rid, record);
    ASSERT_EQ(*(uint64_t*)record, i + 27);
  }

  for (uint64_t i = 0; i < deleted; ++i) {
    char *record = (char *)&i;
    dbms_kernel::RID r = table.Insert(nullptr, record);
    ASSERT_TRUE(r.IsValid());
  }
  dbms_kernel::BufferManager::Uninitialize();
}

// Delete a record then insert a new one on the same page; the new insert reuses
// the freed slot (same slot_id returned)
TEST_F(TableTests, InsertDeleteInsertSlotReuse) {
  NewTable();
  uint64_t val = 10;
  dbms_kernel::RID first = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(first.IsValid());
  ASSERT_TRUE(table->Delete(nullptr, first));

  uint64_t val2 = 20;
  dbms_kernel::RID second = table->Insert(nullptr, (char *)&val2);
  ASSERT_TRUE(second.IsValid());
  ASSERT_EQ(second.GetPageNum(), first.GetPageNum());
  ASSERT_EQ(second.GetSlotId(), first.GetSlotId());
}

// Insert across 2 full pages plus some extra records; Read every inserted RID
// back and verify all values are correct
TEST_F(TableTests, MultiPageInsertRead) {
  NewTable();
  uint16_t cap = dbms_kernel::DataPage::GetCapacity(kRecordSize);
  static const uint32_t kExtra = 5;
  uint32_t total = 2 * cap + kExtra;
  std::vector<dbms_kernel::RID> rids;
  for (uint32_t i = 0; i < total; ++i) {
    uint64_t val = i;
    dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
    ASSERT_TRUE(rid.IsValid());
    rids.push_back(rid);
  }
  for (uint32_t i = 0; i < total; ++i) {
    uint64_t out = 0;
    ASSERT_TRUE(table->Read(nullptr, rids[i], &out));
    ASSERT_EQ(out, (uint64_t)i);
  }
}

// -----------
// Concurrency
// -----------

// N threads each insert M records concurrently; all returned RIDs are valid
// and no two threads receive the same RID
TEST_F(TableTests, ConcurrentInsert) {
  NewTable();
  static const uint32_t kWorkers = 4;
  static const uint32_t kInsertsPerThread = 50;
  std::vector<std::vector<dbms_kernel::RID>> results(kWorkers);
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&, i]() {
      for (uint32_t j = 0; j < kInsertsPerThread; ++j) {
        uint64_t val = i * 1000 + j;
        dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
        ASSERT_TRUE(rid.IsValid());
        results[i].push_back(rid);
      }
    }));
  }
  for (auto &t : threads) t.join();
  std::unordered_set<uint64_t> seen;
  for (auto &vec : results) {
    for (auto &rid : vec) {
      uint64_t key = ((uint64_t)rid.GetPageNum() << 16) | rid.GetSlotId();
      ASSERT_TRUE(seen.insert(key).second) << "duplicate RID assigned to two threads";
    }
  }
}

// 8 reader threads all Read the same pre-inserted record simultaneously;
// all reads return true and the correct value
TEST_F(TableTests, ConcurrentRead) {
  NewTable();
  uint64_t val = 0xCAFEBABE;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  static const uint32_t kReaders = 8;
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kReaders; ++i) {
    threads.push_back(std::thread([&]() {
      uint64_t out = 0;
      ASSERT_TRUE(table->Read(nullptr, rid, &out));
      ASSERT_EQ(out, val);
    }));
  }
  for (auto &t : threads) t.join();
}

// N threads each delete their own non-overlapping partition of pre-inserted records
// concurrently; all deletes succeed; all deleted records are gone after join
TEST_F(TableTests, ConcurrentDelete) {
  NewTable();
  static const uint32_t kWorkers = 4;
  static const uint32_t kPerThread = 25;
  std::vector<dbms_kernel::RID> rids;
  for (uint32_t i = 0; i < kWorkers * kPerThread; ++i) {
    uint64_t val = i;
    rids.push_back(table->Insert(nullptr, (char *)&val));
    ASSERT_TRUE(rids[i].IsValid());
  }
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&, i]() {
      for (uint32_t j = 0; j < kPerThread; ++j) {
        ASSERT_TRUE(table->Delete(nullptr, rids[i * kPerThread + j]));
      }
    }));
  }
  for (auto &t : threads) t.join();
  for (auto &rid : rids) {
    uint64_t out = 0;
    ASSERT_FALSE(table->Read(nullptr, rid, &out));
  }
}

// N threads each update their own non-overlapping partition concurrently; all updates
// succeed; after join every record holds the value its owning thread wrote
TEST_F(TableTests, ConcurrentUpdate) {
  NewTable();
  static const uint32_t kWorkers = 4;
  static const uint32_t kPerThread = 25;
  std::vector<dbms_kernel::RID> rids;
  for (uint32_t i = 0; i < kWorkers * kPerThread; ++i) {
    uint64_t val = 0;
    rids.push_back(table->Insert(nullptr, (char *)&val));
    ASSERT_TRUE(rids[i].IsValid());
  }
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&, i]() {
      for (uint32_t j = 0; j < kPerThread; ++j) {
        uint64_t new_val = i * 1000 + j;
        ASSERT_TRUE(table->Update(nullptr, rids[i * kPerThread + j], (char *)&new_val));
      }
    }));
  }
  for (auto &t : threads) t.join();
  for (uint32_t i = 0; i < kWorkers; ++i) {
    for (uint32_t j = 0; j < kPerThread; ++j) {
      uint64_t out = 0;
      ASSERT_TRUE(table->Read(nullptr, rids[i * kPerThread + j], &out));
      ASSERT_EQ(out, i * 1000 + j);
    }
  }
}

// 1 inserter and 6 reader threads race on the same page; every read returns either
// the pre-insert value or the post-insert value — no torn (partial) read observed
TEST_F(TableTests, ConcurrentInsertRead) {
  NewTable();
  // pre-insert a record so readers have a valid slot to read before the race
  uint64_t pre_val = 0xAAAAAAAA;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&pre_val);
  ASSERT_TRUE(rid.IsValid());

  uint64_t new_val = 0xBBBBBBBB;
  std::atomic<bool> torn{false};
  std::vector<std::thread> threads;

  // updater overwrites the record 100 times
  threads.push_back(std::thread([&]() {
    for (int i = 0; i < 100; ++i) {
      table->Update(nullptr, rid, (char *)&new_val);
    }
  }));

  // readers each read 100 times; every result must be one of the two valid values
  for (uint32_t i = 0; i < 6; ++i) {
    threads.push_back(std::thread([&]() {
      for (int j = 0; j < 100; ++j) {
        uint64_t out = 0;
        if (table->Read(nullptr, rid, &out)) {
          if (out != pre_val && out != new_val) {
            torn.store(true);
          }
        }
      }
    }));
  }
  for (auto &t : threads) t.join();
  ASSERT_FALSE(torn.load()) << "torn read detected: value was neither pre nor post";
}

// 4 threads all Delete the same record simultaneously; exactly 1 returns true;
// the record does not exist after join
TEST_F(TableTests, ConcurrentDeleteContention) {
  NewTable();
  uint64_t val = 42;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  static const uint32_t kWorkers = 4;
  std::atomic<int> success_count{0};
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&]() {
      if (table->Delete(nullptr, rid)) {
        success_count.fetch_add(1);
      }
    }));
  }
  for (auto &t : threads) t.join();
  ASSERT_EQ(success_count.load(), 1) << "exactly one delete should succeed";
  uint64_t out = 0;
  ASSERT_FALSE(table->Read(nullptr, rid, &out));
}

// 4 threads all Update the same record to thread-specific values simultaneously;
// after join Read returns a value attributable to exactly one of the threads
TEST_F(TableTests, ConcurrentUpdateContention) {
  NewTable();
  uint64_t init_val = 0;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&init_val);
  ASSERT_TRUE(rid.IsValid());

  static const uint32_t kWorkers = 4;
  std::unordered_set<uint64_t> expected_vals;
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    uint64_t thread_val = (i + 1) * 1000;
    expected_vals.insert(thread_val);
    threads.push_back(std::thread([&, thread_val]() {
      for (int j = 0; j < 50; ++j) {
        table->Update(nullptr, rid, (char *)&thread_val);
      }
    }));
  }
  for (auto &t : threads) t.join();
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_TRUE(expected_vals.count(out)) << "post-join value " << out << " not from any thread";
}

// Insert/delete/update/read threads all run concurrently on overlapping data;
// after join every readable record holds a coherent, non-torn value
TEST_F(TableTests, ConcurrentMixed) {
  NewTable();
  static const uint32_t kRecords = 20;
  std::vector<dbms_kernel::RID> rids;
  for (uint32_t i = 0; i < kRecords; ++i) {
    uint64_t val = i;
    rids.push_back(table->Insert(nullptr, (char *)&val));
    ASSERT_TRUE(rids[i].IsValid());
  }

  std::vector<std::thread> threads;

  // inserter adds new records
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < 20; ++i) {
      uint64_t val = 9000 + i;
      table->Insert(nullptr, (char *)&val);
    }
  }));

  // deleter removes the first half of pre-inserted records
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kRecords / 2; ++i) {
      table->Delete(nullptr, rids[i]);
    }
  }));

  // updater rewrites the second half to a known sentinel
  threads.push_back(std::thread([&]() {
    for (uint32_t i = kRecords / 2; i < kRecords; ++i) {
      uint64_t val = 0xDEAD;
      table->Update(nullptr, rids[i], (char *)&val);
    }
  }));

  // reader checks second-half records; value must be original or sentinel, never garbage
  std::atomic<bool> torn{false};
  threads.push_back(std::thread([&]() {
    for (uint32_t i = kRecords / 2; i < kRecords; ++i) {
      uint64_t out = 0;
      if (table->Read(nullptr, rids[i], &out)) {
        if (out != (uint64_t)i && out != 0xDEAD) {
          torn.store(true);
        }
      }
    }
  }));

  for (auto &t : threads) t.join();
  ASSERT_FALSE(torn.load()) << "torn read detected in ConcurrentMixed";
}

// -----------------------
// Lock manager integration
// -----------------------

// Insert acquires an XL lock on the new RID and holds it until commit;
// a different, uncommitted transaction cannot grab a conflicting lock
// (XL or SH) in the meantime, and it becomes available right after commit
TEST_F(TableTests, InsertHoldsExclusiveLockUntilCommit) {
  NewTable();
  dbms_kernel::Transaction t1;
  uint64_t val = 5;
  dbms_kernel::RID rid = table->Insert(&t1, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  auto *lock_m = dbms_kernel::LockManager::Get();
  ASSERT_TRUE(lock_m);

  // a different, uncommitted transaction cannot grab a conflicting lock
  dbms_kernel::Transaction t2;
  ASSERT_FALSE(lock_m->AcquireLock(&t2, rid, dbms_kernel::LockRequest::Mode::XL, true));
  ASSERT_FALSE(lock_m->AcquireLock(&t2, rid, dbms_kernel::LockRequest::Mode::SH, true));

  // t1 already holds the lock, re-requesting the same mode is a no-op success
  ASSERT_TRUE(lock_m->AcquireLock(&t1, rid, dbms_kernel::LockRequest::Mode::XL, true));

  ASSERT_TRUE(t1.Commit());

  // lock released at commit, t2 can now acquire it
  ASSERT_TRUE(lock_m->AcquireLock(&t2, rid, dbms_kernel::LockRequest::Mode::XL, true));
  ASSERT_TRUE(t2.Commit());
}

// Wait-die: a younger transaction's Update on a record XL-locked by an older,
// still-active transaction is denied immediately rather than granted or made to wait
TEST_F(TableTests, UpdateDeniedForYoungerTransactionUnderContention) {
  NewTable();
  uint64_t init_val = 1;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&init_val);
  ASSERT_TRUE(rid.IsValid());

  dbms_kernel::Transaction t_old;
  uint64_t old_val = 10;
  ASSERT_TRUE(table->Update(&t_old, rid, (char *)&old_val));

  // t_young is constructed after t_old, so it has a strictly larger timestamp
  dbms_kernel::Transaction t_young;
  uint64_t young_val = 20;
  ASSERT_FALSE(table->Update(&t_young, rid, (char *)&young_val));

  // record still reflects t_old's update, t_young never touched it
  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));
  ASSERT_EQ(out, old_val);

  ASSERT_TRUE(t_old.Commit());
  ASSERT_NE(t_young.Abort(), dbms_kernel::Transaction::kInvalidTimestamp);
}

// Same wait-die contention as above, this time on Delete
TEST_F(TableTests, DeleteDeniedForYoungerTransactionUnderContention) {
  NewTable();
  uint64_t init_val = 1;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&init_val);
  ASSERT_TRUE(rid.IsValid());

  dbms_kernel::Transaction t_old;
  ASSERT_TRUE(table->Delete(&t_old, rid));

  dbms_kernel::Transaction t_young;
  ASSERT_FALSE(table->Delete(&t_young, rid));

  ASSERT_TRUE(t_old.Commit());
  ASSERT_NE(t_young.Abort(), dbms_kernel::Transaction::kInvalidTimestamp);
}

// Two transactions both taking SH locks via Read on the same record succeed,
// since shared locks are mutually compatible
TEST_F(TableTests, ReadSharedLocksAreCompatible) {
  NewTable();
  uint64_t val = 7;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  dbms_kernel::Transaction t1;
  dbms_kernel::Transaction t2;
  uint64_t out1 = 0, out2 = 0;
  ASSERT_TRUE(table->Read(&t1, rid, &out1));
  ASSERT_TRUE(table->Read(&t2, rid, &out2));
  ASSERT_EQ(out1, val);
  ASSERT_EQ(out2, val);

  ASSERT_TRUE(t1.Commit());
  ASSERT_TRUE(t2.Commit());
}

// With a nullptr transaction, Table never touches the lock manager, even
// though it is initialized and available; existing nullptr-tx call sites are
// unaffected by the lock manager integration
TEST_F(TableTests, NullptrTransactionSkipsLocking) {
  NewTable();
  uint64_t val = 3;
  dbms_kernel::RID rid = table->Insert(nullptr, (char *)&val);
  ASSERT_TRUE(rid.IsValid());

  uint64_t out = 0;
  ASSERT_TRUE(table->Read(nullptr, rid, &out));

  uint64_t new_val = 4;
  ASSERT_TRUE(table->Update(nullptr, rid, (char *)&new_val));
  ASSERT_TRUE(table->Delete(nullptr, rid));

  auto *lock_m = dbms_kernel::LockManager::Get();
  ASSERT_TRUE(lock_m);
  ASSERT_EQ(lock_m->GetLockTableRef().size(), 0)
      << "no lock table entry should exist when every call used tx = nullptr";
}

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
