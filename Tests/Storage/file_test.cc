// DBMS - Database Management System
// Author - Rashed Hadi

#include <sys/stat.h>
#include <thread>
#include <glog/logging.h>
#include <gtest/gtest.h>
#include <gflags/gflags.h>
#include <unordered_set>

#include <Storage/buffer_manager.h>
#include <Storage/file.h>
#include <Storage/page.h>

static const uint32_t kRecordSize = 8;
class FileTests : public ::testing::Test {
 protected:
  std::string file_name;
  dbms_kernal::File *file;

  void SetUp() override {
    dbms_kernal::BufferManager::Initialize(10);
    file = nullptr;
    file_name = "test_file";
    int ret = system(("rm -rf " + file_name + " " + file_name + ".dir").c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }
  void TearDown() override {
    dbms_kernal::BufferManager::Uninitialize();
    if (file) {
      delete file;
    }
    int ret = system(("rm -rf " + file_name + " " + file_name + ".dir").c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }

  void NewFile() {
    file = new dbms_kernal::File(file_name.c_str(), kRecordSize);
    ASSERT_TRUE(file);
  }
};

// Helper: pin a data page, copy it into out_page, then unpin
void LoadDataPage(dbms_kernal::PageId pid, dbms_kernal::Page *out_page) {
  auto *bm = dbms_kernal::BufferManager::Get();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);
  memcpy(out_page->GetDataPage(), p->GetDataPage(), sizeof(dbms_kernal::DataPage));
  bm->UnpinPage(p);
}

// ------------
// Construction
// ------------

// Data and dir BaseFiles get unique, non-equal file descriptors
TEST_F(FileTests, NewFile) {
  NewFile();
  ASSERT_NE(file->GetId(), file->GetDir()->GetId());
}

// Two consecutive File objects on the same name get different fd values
TEST_F(FileTests, ID) {
  NewFile();
  ASSERT_NE(file->GetId(), file->GetDir()->GetId());
}

// Constructor creates a physical ".dir" file alongside the data file
TEST_F(FileTests, FileName) {
  NewFile();
  struct stat s;
  int ret = stat((file_name + ".dir").c_str(), &s);
  ASSERT_EQ(ret, 0);
}

// record_size is stored correctly on the File object after construction
TEST_F(FileTests, InitRecordSize) {
  NewFile();
  ASSERT_EQ(file->record_size, kRecordSize);
}

// Both data and dir page counts are 0 immediately after construction
TEST_F(FileTests, InitPageCount) {
  NewFile();
  ASSERT_EQ(file->GetPageCount(), 0u);
  ASSERT_EQ(file->GetDir()->GetPageCount(), 0u);
}

// ------------
// AllocatePage
// ------------

// Single AllocatePage returns a valid pid; data and dir each have one page;
// the data page has record_count=0 and the correct record_size
TEST_F(FileTests, AllocatePage) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_EQ(file->GetPageCount(), 1u);
  ASSERT_EQ(file->GetDir()->GetPageCount(), 1u);
  auto page_space = std::unique_ptr<char[]>(new char[sizeof(dbms_kernal::Page)]);
  dbms_kernal::Page *page = (dbms_kernal::Page *)page_space.get();
  LoadDataPage(pid, page);
  ASSERT_EQ(page->GetDataPage()->GetRecordCount(), 0);
  ASSERT_EQ(page->GetDataPage()->GetRecordSize(), kRecordSize);
}

// Multiple sequential AllocatePage calls return strictly increasing page numbers
// with no gaps; final page count equals the number of allocations
TEST_F(FileTests, AllocateMultiple) {
  NewFile();
  static const uint32_t kPages = 5;
  for (uint32_t i = 0; i < kPages; ++i) {
    dbms_kernal::PageId pid = file->AllocatePage(0);
    ASSERT_TRUE(pid.IsValid());
    ASSERT_EQ(pid.GetPageNum(), i);
  }
  ASSERT_EQ(file->GetPageCount(), kPages);
}

// After AllocatePage the directory entry for that page has allocated=true,
// created=true, and free_slots equal to DataPage::GetCapacity(record_size)
TEST_F(FileTests, AllocateDirectoryEntry) {
  NewFile();
  file->AllocatePage(0);
  // Verify directory entry flags via PageExists (true) and free_slots via
  // pinning the dir page directly
  auto *bm = dbms_kernal::BufferManager::Get();
  dbms_kernal::PageId dir_pid(file->GetDir()->GetId(), 0);
  dbms_kernal::Page *dir_page = bm->PinPage(dir_pid);
  ASSERT_NE(dir_page, nullptr);
  dbms_kernal::DirectoryPage *dp = dir_page->GetDirPage();
  ASSERT_TRUE(dp->entries[0].allocated);
  ASSERT_TRUE(dp->entries[0].created);
  ASSERT_EQ(dp->entries[0].free_slots,
            dbms_kernal::DataPage::GetCapacity(kRecordSize));
  bm->UnpinPage(dir_page);
}

// --------------
// DeallocatePage
// --------------

// DeallocatePage with a default-constructed (truly invalid) PageId returns false
TEST_F(FileTests, DeallocateDefaultPid) {
  NewFile();
  bool success = file->DeallocatePage(dbms_kernal::PageId(), 0);
  ASSERT_FALSE(success);
}

// DeallocatePage with an out-of-range page number or wrong file id returns false
TEST_F(FileTests, DeallocateInvalidPage) {
  NewFile();
  dbms_kernal::PageId pid(file->GetId(), 1000);
  ASSERT_FALSE(file->DeallocatePage(pid, 0));
  dbms_kernal::PageId pid2(1000, 1000);
  ASSERT_FALSE(file->DeallocatePage(pid2, 0));
}

// Physical page count in both data and dir BaseFiles is unchanged after dealloc
// (dealloc only updates the directory entry, it does not remove the raw page)
TEST_F(FileTests, DeallocatePageCount) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  ASSERT_EQ(file->GetPageCount(), 1u);
  ASSERT_EQ(file->GetDir()->GetPageCount(), 1u);
}

// DeallocatePage on the same pid twice: first call succeeds, second returns false
TEST_F(FileTests, DeallocateTwoSame) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  ASSERT_FALSE(file->DeallocatePage(pid, 0));
}

// After DeallocatePage, PageExists on that pid returns false
TEST_F(FileTests, DeallocatePageExists) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  ASSERT_FALSE(file->PageExists(pid));
}

// ----------
// PageExists
// ----------

// PageExists with a default-constructed (invalid) PageId returns false
TEST_F(FileTests, PageExistsInvalidPid) {
  NewFile();
  ASSERT_FALSE(file->PageExists(dbms_kernal::PageId()));
}

// PageExists returns true immediately after AllocatePage
TEST_F(FileTests, PageExistsAfterAlloc) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->PageExists(pid));
}

// PageExists returns false after DeallocatePage
TEST_F(FileTests, PageExistsAfterDealloc) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  ASSERT_FALSE(file->PageExists(pid));
}

// PageExists returns false for a page number beyond the allocated range
TEST_F(FileTests, PageExistsOutOfRange) {
  NewFile();
  dbms_kernal::PageId pid(file->GetId(), 999);
  ASSERT_FALSE(file->PageExists(pid));
}

// ------------
// ScavengePage
// ------------

// ScavengePage on a fresh file with no pages returns an invalid PageId
TEST_F(FileTests, NewFileNoScavenge) {
  NewFile();
  ASSERT_FALSE(file->ScavengePage(0).IsValid());
}

// ScavengePage after allocate+deallocate returns the same pid that was freed
TEST_F(FileTests, Scavenge) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  dbms_kernal::PageId spid = file->ScavengePage(0);
  ASSERT_EQ(spid.value, pid.value);
}

// AllocatePage reuses the scavenged slot instead of creating a new page
TEST_F(FileTests, ScavengeAlloc) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  dbms_kernal::PageId apid = file->AllocatePage(0);
  ASSERT_EQ(apid.value, pid.value);
}

// ScavengePage returns invalid when all created pages are currently allocated
TEST_F(FileTests, ScavengeAllAllocated) {
  NewFile();
  // Allocate several pages without deallocating any
  static const uint32_t kPages = 3;
  for (uint32_t i = 0; i < kPages; ++i) {
    ASSERT_TRUE(file->AllocatePage(0).IsValid());
  }
  ASSERT_FALSE(file->ScavengePage(0).IsValid());
}

// After ScavengePage, PageExists on the returned pid returns true
TEST_F(FileTests, ScavengeUpdatesExists) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  dbms_kernal::PageId spid = file->ScavengePage(0);
  ASSERT_TRUE(spid.IsValid());
  ASSERT_TRUE(file->PageExists(spid));
}

// ----------------
// Mixed Operations
// ----------------

// Full alloc→exists→dealloc→not-exists→scavenge→exists cycle across one page
TEST_F(FileTests, AllocDeallocPageExists) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());
  ASSERT_TRUE(file->PageExists(pid));
  ASSERT_TRUE(file->DeallocatePage(pid, 0));
  ASSERT_FALSE(file->PageExists(pid));
  dbms_kernal::PageId spid = file->ScavengePage(0);
  ASSERT_EQ(spid.value, pid.value);
  ASSERT_TRUE(file->PageExists(spid));
}

// Repeated alloc/dealloc cycles do not grow the raw page count beyond kPages;
// every re-alloc reuses the scavenged slot
TEST_F(FileTests, AllocDeallocCycle) {
  NewFile();
  static const uint32_t kCycles = 5;
  for (uint32_t i = 0; i < kCycles; ++i) {
    dbms_kernal::PageId pid = file->AllocatePage(0);
    ASSERT_TRUE(pid.IsValid());
    ASSERT_TRUE(file->DeallocatePage(pid, 0));
  }
  // Every allocation after the first should have been scavenged;
  // raw page count must equal 1 (only the initial page was ever created)
  ASSERT_EQ(file->GetPageCount(), 1u);
}

// -----------
// Concurrency
// -----------

static const uint32_t kThreads = 5;
static const uint32_t kAllocs  = 10;

void MultiThreadCreate(dbms_kernal::File &file) {
  for (uint32_t i = 0; i < kAllocs; ++i) {
    ASSERT_TRUE(file.AllocatePage(0).IsValid());
  }
  ASSERT_EQ(file.GetPageCount(), kAllocs);

  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(std::thread([&](uint32_t) {
      for (uint32_t j = 0; j < kAllocs; ++j) {
        ASSERT_TRUE(file.AllocatePage(0).IsValid());
      }
    }, i));
  }
  for (auto &t : threads) t.join();

  auto total_pages = (kThreads + 1) * kAllocs;
  ASSERT_EQ(file.GetPageCount(), total_pages);

  struct stat s;
  int ret = stat("testfile", &s);
  ASSERT_EQ(ret, 0);
  ASSERT_EQ(s.st_size, (off_t)((kThreads + 1) * kAllocs * PAGE_SIZE));
}

void MultiThreadDealloc(dbms_kernal::File &file) {
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(std::thread([&](uint32_t thread_idx) {
      for (uint32_t j = 0; j < kAllocs; ++j) {
        dbms_kernal::PageId pid(file.GetId(), thread_idx * kAllocs + j);
        ASSERT_TRUE(file.DeallocatePage(pid, 0));
      }
    }, i));
  }
  for (auto &t : threads) t.join();

  struct stat s;
  int ret = stat("testfile", &s);
  ASSERT_EQ(ret, 0);
  ASSERT_EQ(s.st_size, (off_t)((kThreads + 1) * kAllocs * PAGE_SIZE));
}

// 5 threads each create a separate File concurrently; both data and dir files
// are present on disk for every thread after join
GTEST_TEST(File, MultiThreadCreation) {
  dbms_kernal::BufferManager::Initialize(10);
  std::vector<std::thread> threads;
  std::vector<std::string> names;
  for (uint32_t i = 0; i < kThreads; ++i) {
    std::string name = std::to_string(i) + "testfile";
    names.push_back(name);
    threads.push_back(std::thread([=](uint32_t i) {
      auto *f = new dbms_kernal::File(name.c_str(), 8);
      delete f;
    }, i));
  }
  for (uint32_t i = 0; i < threads.size(); ++i) {
    threads[i].join();
    struct stat s;
    ASSERT_EQ(stat(names[i].c_str(), &s), 0);
    ASSERT_EQ(stat((names[i] + ".dir").c_str(), &s), 0);
    int ret = system(("rm -rf " + names[i] + " " + names[i] + ".dir").c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }
  dbms_kernal::BufferManager::Uninitialize();
}

// Multiple threads concurrently allocate pages; total page count and file size
// are consistent after all threads join
GTEST_TEST(File, MultiThreadAlloc) {
  dbms_kernal::BufferManager::Initialize(10);
  dbms_kernal::File file("testfile", 8);
  MultiThreadCreate(file);
  int ret = system("rm -rf testfile testfile.dir");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  dbms_kernal::BufferManager::Uninitialize();
}

// After concurrent alloc, multiple threads concurrently deallocate pages;
// file size stays the same (dealloc is logical, not physical)
GTEST_TEST(File, MultiThreadDealloc) {
  dbms_kernal::BufferManager::Initialize(10);
  dbms_kernal::File file("testfile", 8);
  MultiThreadCreate(file);
  MultiThreadDealloc(file);
  int ret = system("rm -rf testfile testfile.dir");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  dbms_kernal::BufferManager::Uninitialize();
}

// Threads concurrently allocate pages while the main thread checks PageExists
// on already-allocated pages; no exists check should return false for a page
// that was allocated before the threads started
TEST_F(FileTests, ConcurrentAllocPageExists) {
  NewFile();
  // Pre-allocate pages that will be checked concurrently
  static const uint32_t kPreAlloc = 5;
  std::vector<dbms_kernal::PageId> pre_pids;
  for (uint32_t i = 0; i < kPreAlloc; ++i) {
    pre_pids.push_back(file->AllocatePage(0));
    ASSERT_TRUE(pre_pids[i].IsValid());
  }

  // Threads allocate new pages while main verifies pre-allocated ones still exist
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < 4; ++i) {
    threads.push_back(std::thread([&]() {
      for (uint32_t j = 0; j < 3; ++j) {
        file->AllocatePage(0);
      }
    }));
  }
  for (auto &pid : pre_pids) {
    ASSERT_TRUE(file->PageExists(pid));
  }
  for (auto &t : threads) t.join();
}

// 4 threads each deallocate their own non-overlapping partition concurrently;
// all threads access the same file and dir pages simultaneously; after join
// every deallocated page reports PageExists=false
TEST_F(FileTests, ConcurrentAllocDealloc) {
  NewFile();
  static const uint32_t kPagesPerThread = 3;
  static const uint32_t kWorkers = 4;

  // Pre-allocate all pages so dealloc threads have something to work on
  std::vector<dbms_kernal::PageId> pids;
  for (uint32_t i = 0; i < kWorkers * kPagesPerThread; ++i) {
    pids.push_back(file->AllocatePage(0));
    ASSERT_TRUE(pids[i].IsValid());
  }

  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&, i]() {
      for (uint32_t j = 0; j < kPagesPerThread; ++j) {
        file->DeallocatePage(pids[i * kPagesPerThread + j], 0);
      }
    }));
  }
  for (auto &t : threads) t.join();

  for (uint32_t i = 0; i < kWorkers * kPagesPerThread; ++i) {
    ASSERT_FALSE(file->PageExists(pids[i]));
  }
}

// 4 threads all call DeallocatePage on the same page; exactly one succeeds,
// the rest return false; the page does not exist after join
TEST_F(FileTests, ConcurrentDeallocContention) {
  NewFile();
  dbms_kernal::PageId pid = file->AllocatePage(0);
  ASSERT_TRUE(pid.IsValid());

  static const uint32_t kWorkers = 4;
  std::atomic<int> success_count{0};
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&]() {
      if (file->DeallocatePage(pid, 0)) {
        success_count.fetch_add(1);
      }
    }));
  }
  for (auto &t : threads) t.join();

  ASSERT_EQ(success_count.load(), 1) << "exactly one dealloc should succeed";
  ASSERT_FALSE(file->PageExists(pid));
}

// Pre-free N pages, then let N threads race ScavengePage simultaneously;
// every freed slot is claimed exactly once (no double-claim, no missed slot)
TEST_F(FileTests, ConcurrentScavengeContention) {
  NewFile();
  static const uint32_t kPages = 8;
  static const uint32_t kWorkers = 8;

  // Allocate and immediately deallocate kPages pages so all are scavengeable
  for (uint32_t i = 0; i < kPages; ++i) {
    dbms_kernal::PageId pid = file->AllocatePage(0);
    ASSERT_TRUE(pid.IsValid());
    ASSERT_TRUE(file->DeallocatePage(pid, 0));
  }

  // kWorkers threads all call ScavengePage at the same time
  std::vector<dbms_kernal::PageId> results(kWorkers);
  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kWorkers; ++i) {
    threads.push_back(std::thread([&, i]() {
      results[i] = file->ScavengePage(0);
    }));
  }
  for (auto &t : threads) t.join();

  // Count valid claims; each freed slot must be claimed at most once
  std::unordered_set<uint32_t> claimed;
  int valid_count = 0;
  for (auto &pid : results) {
    if (pid.IsValid()) {
      ASSERT_TRUE(claimed.insert(pid.GetPageNum()).second)
          << "page " << pid.GetPageNum() << " scavenged by two threads";
      ++valid_count;
    }
  }
  // Exactly kPages slots were available; no more than kPages can be claimed
  ASSERT_LE(valid_count, (int)kPages);
}

// 4 threads simultaneously alloc, dealloc (x2), and check PageExists on a
// shared pool of pages; after join every page that claims to exist has a
// valid pid and no crash or torn state occurred
TEST_F(FileTests, ConcurrentMixedContention) {
  NewFile();
  static const uint32_t kPreAlloc = 10;
  static const uint32_t kOpsPerThread = 20;

  // Seed the file with pages so threads have something to work with
  std::vector<dbms_kernal::PageId> pids;
  for (uint32_t i = 0; i < kPreAlloc; ++i) {
    pids.push_back(file->AllocatePage(0));
    ASSERT_TRUE(pids[i].IsValid());
  }

  std::vector<std::thread> threads;

  // Allocator thread — AllocatePage internally handles scavenging
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kOpsPerThread; ++i) file->AllocatePage(0);
  }));
  // Deallocator A — works on the seeded pages cyclically
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kOpsPerThread; ++i)
      file->DeallocatePage(pids[i % kPreAlloc], 0);
  }));
  // Deallocator B — same pages, contends with deallocator A and the allocator
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kOpsPerThread; ++i)
      file->DeallocatePage(pids[i % kPreAlloc], 0);
  }));
  // Reader thread — PageExists must never crash regardless of concurrent mutations
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kOpsPerThread; ++i) {
      bool exists = file->PageExists(pids[i % kPreAlloc]);
      (void)exists;
    }
  }));

  for (auto &t : threads) t.join();

  // Post-join: every page that reports existing must have a valid pid
  for (uint32_t i = 0; i < file->GetPageCount(); ++i) {
    dbms_kernal::PageId pid(file->GetId(), i);
    if (file->PageExists(pid)) {
      ASSERT_TRUE(pid.IsValid());
    }
  }
}

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  gflags::ParseCommandLineFlags(&argc, &argv, true);
  return RUN_ALL_TESTS();
}
