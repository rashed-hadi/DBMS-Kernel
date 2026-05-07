// DBMS - Database Management System
// Author - Rashed Hadi

#include <fcntl.h>
#include <thread>
#include <unordered_set>
#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Storage/basefile.h>

class BaseFileTests : public ::testing::Test {
 protected:
  std::string bfile_name;
  dbms_kernal::BaseFile *bfile;

  void SetUp() override {
    bfile = nullptr;
    bfile_name = "test_base";
    int ret = system(("rm -rf " + bfile_name).c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }
  void TearDown() override {
    if (bfile) {
      delete bfile;
    }
    int ret = system(("rm -rf " + bfile_name).c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }

  void NewBaseFile() {
    bfile = new dbms_kernal::BaseFile(bfile_name.c_str());
    ASSERT_TRUE(bfile);
  }
};

// ------------
// Construction
// ------------

// Each new BaseFile should get a unique file descriptor greater than the previous one
TEST_F(BaseFileTests, NewBaseFileID) {
  NewBaseFile();
  ASSERT_TRUE(bfile);

  // Remember the file ID
  int first_fd = bfile->GetId();
  ASSERT_GT(first_fd, 0);

  // Another file, ID should be greater than first_fd
  dbms_kernal::BaseFile *another_bfile = new dbms_kernal::BaseFile(bfile_name.c_str());
  ASSERT_TRUE(another_bfile);
  ASSERT_GT(another_bfile->GetId(), first_fd);
  delete another_bfile;
}

// Page count should be 0
TEST_F(BaseFileTests, InitPageCount) {
  NewBaseFile();
  ASSERT_EQ(bfile->GetPageCount(), 0);
}

// The file's raw initial size should be 0
TEST_F(BaseFileTests, InitSize) {
  NewBaseFile();
  struct stat s;
  stat(bfile_name.c_str(), &s);
  ASSERT_EQ(s.st_size, 0);
}

// ----------
// CreatePage
// ----------

// CreatePage on a new file should return a valid PageId
TEST_F(BaseFileTests, CreatePage) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());
}

// The PageId returned by CreatePage must embed the same file ID as the BaseFile
TEST_F(BaseFileTests, CreatePageFileId) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());
  ASSERT_EQ(pid.GetFileId(), (uint32_t)bfile->GetId());
}

// First CreatePage returns page number 0; each subsequent call returns the next
// sequential number (0, 1, 2, …); no gaps on single-threaded create
TEST_F(BaseFileTests, CreatePageSequential) {
  NewBaseFile();
  static const uint32_t kPages = 5;
  for (uint32_t i = 0; i < kPages; ++i) {
    dbms_kernal::PageId pid = bfile->CreatePage();
    ASSERT_TRUE(pid.IsValid());
    ASSERT_EQ(pid.GetPageNum(), i);
  }
}

// GetPageCount must increment by exactly 1 after each CreatePage call
TEST_F(BaseFileTests, CreatePageCountIncrement) {
  NewBaseFile();
  static const uint32_t kPages = 5;
  for (uint32_t i = 0; i < kPages; ++i) {
    ASSERT_EQ(bfile->GetPageCount(), i);
    bfile->CreatePage();
    ASSERT_EQ(bfile->GetPageCount(), i + 1);
  }
}

// A page that was just created but never explicitly flushed must be all-zeros
// on disk; CreatePage is responsible for zero-initializing the new slot
TEST_F(BaseFileTests, CreatePageZeroed) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());

  char buf[PAGE_SIZE];
  memset(buf, 0xff, PAGE_SIZE);
  bool success = bfile->LoadPage(pid, buf);
  ASSERT_TRUE(success);

  char expected[PAGE_SIZE];
  memset(expected, 0, PAGE_SIZE);
  ASSERT_EQ(memcmp(buf, expected, PAGE_SIZE), 0);
}

// ---------
// FlushPage
// ---------

// FlushPage with an invalid PageId must return false without touching the file
TEST_F(BaseFileTests, FlushInvalidPid) {
  NewBaseFile();
  char buf[PAGE_SIZE] = {0};
  bool success = bfile->FlushPage(dbms_kernal::PageId(), buf);
  ASSERT_FALSE(success);
}

// FlushPage with a null page pointer must return false without touching the file
TEST_F(BaseFileTests, FlushNullPage) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());
  bool success = bfile->FlushPage(pid, nullptr);
  ASSERT_FALSE(success);
}

// Flushing a second, different pattern to an already-written page must fully
// overwrite it; LoadPage afterwards must return the new pattern, not the old one
TEST_F(BaseFileTests, FlushOverwrite) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());

  // Write pattern A: all 0xAA
  char write_buf[PAGE_SIZE];
  memset(write_buf, 0xAA, PAGE_SIZE);
  ASSERT_TRUE(bfile->FlushPage(pid, write_buf));

  // Verify pattern A is on disk
  char read_buf[PAGE_SIZE] = {0};
  ASSERT_TRUE(bfile->LoadPage(pid, read_buf));
  ASSERT_EQ(memcmp(write_buf, read_buf, PAGE_SIZE), 0);

  // Overwrite with pattern B: all 0xBB
  memset(write_buf, 0xBB, PAGE_SIZE);
  ASSERT_TRUE(bfile->FlushPage(pid, write_buf));

  // Load must return pattern B, not A
  memset(read_buf, 0, PAGE_SIZE);
  ASSERT_TRUE(bfile->LoadPage(pid, read_buf));
  ASSERT_EQ(memcmp(write_buf, read_buf, PAGE_SIZE), 0);
}

// Writing to page N must not change the bytes stored at page M (N != M);
// both pages must still load the data they were individually flushed with
TEST_F(BaseFileTests, FlushIsolation) {
  NewBaseFile();
  dbms_kernal::PageId pid0 = bfile->CreatePage();
  dbms_kernal::PageId pid1 = bfile->CreatePage();
  ASSERT_TRUE(pid0.IsValid());
  ASSERT_TRUE(pid1.IsValid());

  // Write distinct patterns to each page
  char buf0[PAGE_SIZE], buf1[PAGE_SIZE];
  memset(buf0, 0xAA, PAGE_SIZE);
  memset(buf1, 0xBB, PAGE_SIZE);
  ASSERT_TRUE(bfile->FlushPage(pid0, buf0));
  ASSERT_TRUE(bfile->FlushPage(pid1, buf1));

  // Load each page and verify it holds only its own pattern
  char read_buf[PAGE_SIZE];
  ASSERT_TRUE(bfile->LoadPage(pid0, read_buf));
  ASSERT_EQ(memcmp(read_buf, buf0, PAGE_SIZE), 0);

  ASSERT_TRUE(bfile->LoadPage(pid1, read_buf));
  ASSERT_EQ(memcmp(read_buf, buf1, PAGE_SIZE), 0);
}

// --------
// LoadPage
// --------

// Create, read and write some pages
void AccessFile(dbms_kernal::BaseFile *bf, uint32_t npages) {
  void *p = malloc(PAGE_SIZE);
  ASSERT_NE(p, nullptr);
  for (uint32_t i = 0; i < npages; ++i) {
    dbms_kernal::PageId pid = bf->CreatePage();
    ASSERT_TRUE(pid.IsValid());

    // Load the page, should succeed
    bool success = bf->LoadPage(pid, p);
    ASSERT_TRUE(success);

    // Write the page back
    for (uint32_t j = 0; j < PAGE_SIZE / sizeof(uint32_t); ++j) {
      ((uint32_t *)p)[j] = j;
    }
    bf->FlushPage(pid, p);

    // Load again and verify result
    success = bf->LoadPage(pid, p);
    ASSERT_TRUE(success);
    for (uint32_t j = 0; j < PAGE_SIZE / sizeof(uint32_t); ++j) {
      ASSERT_EQ(((uint32_t *)p)[j], j);
    }
  }
  free(p);
}

// Loading a page from an empty file should fail since no pages have been created yet
TEST_F(BaseFileTests, LoadEmpty) {
  NewBaseFile();

  void *p = malloc(PAGE_SIZE);
  ASSERT_NE(p, nullptr);
  bool success = bfile->LoadPage(dbms_kernal::PageId(0), p);
  free(p);
  ASSERT_FALSE(success);
}

// LoadPage with a null out_buf must return false without crashing
TEST_F(BaseFileTests, LoadNullBuf) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());
  bool success = bfile->LoadPage(pid, nullptr);
  ASSERT_FALSE(success);
}

// LoadPage with an invalid PageId must return false without modifying out_buf
TEST_F(BaseFileTests, LoadInvalidPid) {
  NewBaseFile();

  char buf[PAGE_SIZE];
  memset(buf, 0xAA, PAGE_SIZE);
  bool success = bfile->LoadPage(dbms_kernal::PageId(), buf);
  ASSERT_FALSE(success);

  // out_buf must be untouched
  char expected[PAGE_SIZE];
  memset(expected, 0xAA, PAGE_SIZE);
  ASSERT_EQ(memcmp(buf, expected, PAGE_SIZE), 0);
}

// Loading a page immediately after CreatePage (before any explicit flush) must
// succeed and return a buffer containing all-zeros
TEST_F(BaseFileTests, LoadFreshPage) {
  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());

  char buf[PAGE_SIZE];
  memset(buf, 0xFF, PAGE_SIZE);
  bool success = bfile->LoadPage(pid, buf);
  ASSERT_TRUE(success);

  char expected[PAGE_SIZE];
  memset(expected, 0, PAGE_SIZE);
  ASSERT_EQ(memcmp(buf, expected, PAGE_SIZE), 0);
}

// ---------------
// Single-threaded
// ---------------

// Create, write, and read back 10 pages on a single thread; verify file size matches
TEST_F(BaseFileTests, SingleThreadAccess) {
  static const uint32_t kPages = 10;

  NewBaseFile();

  AccessFile(bfile, kPages);

  // Check raw file size
  struct stat s;
  stat(bfile_name.c_str(), &s);
  ASSERT_EQ(s.st_size, kPages * PAGE_SIZE);
}

// -----------
// Concurrency
// -----------

//thread helper function
void thread_access(uint32_t num_pages, dbms_kernal::BaseFile *bf) {
  AccessFile(bf, num_pages);
}

// Four threads each create and access 10 pages concurrently;
// total file size should reflect all writes
TEST_F(BaseFileTests, MultiThreadAccess) {

  //set num of pages and threads
  static const uint32_t kPages = 10;
  static const uint32_t kThreads = 4;

  //create new basefile
  NewBaseFile();

  // create vector to hold threads
  std::vector<std::thread> threads;

  //create threads
  for (uint32_t i = 0; i < kThreads; i++) {
    threads.push_back(std::thread(thread_access, kPages, bfile));
  }

  //join threads
  for (uint32_t i = 0; i < kThreads; i++) {
    threads[i].join();
  }

  // Check raw file size
  struct stat s;
  stat(bfile_name.c_str(), &s);
  ASSERT_EQ(s.st_size, kPages * PAGE_SIZE * kThreads);
}

// Concurrent CreatePage calls must return unique, non-overlapping page numbers;
// collecting all returned PageIds and checking for duplicates must find none
TEST_F(BaseFileTests, ConcurrentCreateUniqueIds) {
  static const uint32_t kThreads = 4;
  static const uint32_t kPagesPerThread = 50;

  NewBaseFile();

  std::vector<dbms_kernal::PageId> all_pids[kThreads];
  std::vector<std::thread> threads;

  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(std::thread([&, i]() {
      for (uint32_t j = 0; j < kPagesPerThread; ++j) {
        all_pids[i].push_back(bfile->CreatePage());
      }
    }));
  }

  for (auto &t : threads) {
    t.join();
  }

  // Collect all page numbers into a set; any duplicate means two threads got
  // the same slot
  std::unordered_set<uint32_t> seen;
  for (uint32_t i = 0; i < kThreads; ++i) {
    for (auto &pid : all_pids[i]) {
      ASSERT_TRUE(pid.IsValid());
      ASSERT_TRUE(seen.insert(pid.GetPageNum()).second) << "duplicate page number: " << pid.GetPageNum();
    }
  }
  ASSERT_EQ(seen.size(), kThreads * kPagesPerThread);
}

// GetPageCount after N concurrent CreatePage calls across T threads must equal
// exactly N*T; no increments may be lost due to a race on the counter
TEST_F(BaseFileTests, ConcurrentPageCount) {
  static const uint32_t kThreads = 4;
  static const uint32_t kPagesPerThread = 50;

  NewBaseFile();

  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(std::thread([&]() {
      for (uint32_t j = 0; j < kPagesPerThread; ++j) {
        bfile->CreatePage();
      }
    }));
  }

  for (auto &t : threads) {
    t.join();
  }

  ASSERT_EQ(bfile->GetPageCount(), kThreads * kPagesPerThread);
}

// Each of N threads flushes a unique pattern to its own page; after all threads
// join, every page must load back the exact pattern its owner wrote
TEST_F(BaseFileTests, ConcurrentFlushIsolation) {
  static const uint32_t kThreads = 4;

  NewBaseFile();

  // Pre-create one page per thread on the main thread so each thread has
  // a unique pid to work with
  std::vector<dbms_kernal::PageId> pids;
  for (uint32_t i = 0; i < kThreads; ++i) {
    pids.push_back(bfile->CreatePage());
    ASSERT_TRUE(pids[i].IsValid());
  }

  std::vector<std::thread> threads;
  for (uint32_t i = 0; i < kThreads; ++i) {
    threads.push_back(std::thread([&, i]() {
      char buf[PAGE_SIZE];
      memset(buf, (int)(i + 1), PAGE_SIZE);
      bfile->FlushPage(pids[i], buf);
    }));
  }

  for (auto &t : threads) {
    t.join();
  }

  // Each page must hold only the byte its thread wrote
  for (uint32_t i = 0; i < kThreads; ++i) {
    char read_buf[PAGE_SIZE];
    char expected[PAGE_SIZE];
    memset(expected, (int)(i + 1), PAGE_SIZE);
    ASSERT_TRUE(bfile->LoadPage(pids[i], read_buf));
    ASSERT_EQ(memcmp(read_buf, expected, PAGE_SIZE), 0);
  }
}

// Two groups of threads repeatedly flush different byte patterns to the same page;
// after all threads finish, the final content must exactly match one of the two
// patterns — no torn interleaving of bytes from both groups is allowed
TEST_F(BaseFileTests, ConcurrentFlushSamePage) {
  static const uint32_t kThreadsPerGroup = 4;
  static const uint32_t kFlushesPerThread = 100;

  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());

  char buf_a[PAGE_SIZE], buf_b[PAGE_SIZE];
  memset(buf_a, 0xAA, PAGE_SIZE);
  memset(buf_b, 0xBB, PAGE_SIZE);

  std::vector<std::thread> threads;

  // Group A: repeatedly flush 0xAA
  for (uint32_t i = 0; i < kThreadsPerGroup; ++i) {
    threads.push_back(std::thread([&]() {
      for (uint32_t j = 0; j < kFlushesPerThread; ++j) {
        bfile->FlushPage(pid, buf_a);
      }
    }));
  }

  // Group B: repeatedly flush 0xBB
  for (uint32_t i = 0; i < kThreadsPerGroup; ++i) {
    threads.push_back(std::thread([&]() {
      for (uint32_t j = 0; j < kFlushesPerThread; ++j) {
        bfile->FlushPage(pid, buf_b);
      }
    }));
  }

  for (auto &t : threads) {
    t.join();
  }

  // Final content must be exactly one of the two patterns, not a mix
  char read_buf[PAGE_SIZE];
  ASSERT_TRUE(bfile->LoadPage(pid, read_buf));
  bool all_a = memcmp(read_buf, buf_a, PAGE_SIZE) == 0;
  bool all_b = memcmp(read_buf, buf_b, PAGE_SIZE) == 0;
  ASSERT_TRUE(all_a || all_b) << "torn write detected: page contains bytes from both writers";
}

// Multiple threads LoadPage the same page while one thread is writing it;
// every reader must observe either all-zeros (pre-write) or the complete written
// pattern — never a partial or mixed result
TEST_F(BaseFileTests, ConcurrentReadWrite) {
  static const uint32_t kReaderThreads = 6;
  static const uint32_t kReadsPerThread = 100;
  static const uint32_t kWritesPerWriter = 200;

  NewBaseFile();
  dbms_kernal::PageId pid = bfile->CreatePage();
  ASSERT_TRUE(pid.IsValid());

  char write_buf[PAGE_SIZE];
  memset(write_buf, 0xAA, PAGE_SIZE);

  char zeros[PAGE_SIZE];
  memset(zeros, 0, PAGE_SIZE);

  std::atomic<bool> torn{false};
  std::vector<std::thread> threads;

  // Writer: repeatedly flushes 0xAA to the page
  threads.push_back(std::thread([&]() {
    for (uint32_t i = 0; i < kWritesPerWriter; ++i) {
      bfile->FlushPage(pid, write_buf);
    }
  }));

  // Readers: each load must be all-zeros or all-0xAA, never a mix
  for (uint32_t i = 0; i < kReaderThreads; ++i) {
    threads.push_back(std::thread([&]() {
      for (uint32_t j = 0; j < kReadsPerThread; ++j) {
        char read_buf[PAGE_SIZE];
        bfile->LoadPage(pid, read_buf);
        bool all_zero = memcmp(read_buf, zeros, PAGE_SIZE) == 0;
        bool all_aa   = memcmp(read_buf, write_buf, PAGE_SIZE) == 0;
        if (!all_zero && !all_aa) {
          torn.store(true);
        }
      }
    }));
  }

  for (auto &t : threads) {
    t.join();
  }

  ASSERT_FALSE(torn.load()) << "torn read detected: reader observed a partial write";
}

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
