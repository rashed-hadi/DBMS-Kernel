// DBMS - Database Management System
// Author - Rashed Hadi

#include "Storage/basefile.h"
#include <assert.h>
#include <cstddef>
#include <iostream>
#include <memory>
#include <cstdio>
#include <thread>
#include <atomic>
#include <vector>
#include <set>

#include <glog/logging.h>
#include <gtest/gtest.h>

#include <Storage/buffer_manager.h>

namespace dbms_kernal {

static const uint32_t kPageCount = 10;

class BufferManagerTests : public ::testing::Test {
 protected:
  dbms_kernal::BufferManager *bm;

  void SetUp() override {
    bm = nullptr;
  }
  void TearDown() override {
    dbms_kernal::BufferManager::Uninitialize();
  }

  void NewBufferManager() {
    dbms_kernal::BufferManager::Initialize(kPageCount);
    bm = dbms_kernal::BufferManager::Get();
    ASSERT_TRUE(bm);
  }
};

// ------------
// Construction
// ------------

// Pool size matches page_count, file_map empty, all frames have invalid page_id, pin_count=0,
// is_dirty=false
TEST_F(BufferManagerTests, Init) {
  NewBufferManager();

  ASSERT_EQ(kPageCount, bm->page_count);
  ASSERT_EQ(bm->file_map.size(), 0);

  // Page frame initialization
  for (uint32_t i = 0 ; i < kPageCount; ++i) {
    dbms_kernal::Page *p = &bm->page_frames[i];
    ASSERT_FALSE(p->is_dirty);
    ASSERT_EQ(p->pin_count, 0);
    ASSERT_EQ(p->page_id.value, dbms_kernal::PageId().value);
  }
}

// --------------
// RegisterFile
// --------------

// RegisterFile adds the correct file_id → BaseFile* mapping to file_map
TEST_F(BufferManagerTests, Register) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  ASSERT_EQ(bm->file_map.size(), 1);
  ASSERT_EQ(bm->file_map[bf.GetId()], &bf);
  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// RegisterFile(nullptr) does not crash and leaves file_map unchanged
TEST_F(BufferManagerTests, RegisterNullGuard) {
  NewBufferManager();
  bm->RegisterFile(nullptr);
  ASSERT_EQ(bm->file_map.size(), 0);
}

// Registering the same BaseFile twice does not duplicate the entry or corrupt file_map
TEST_F(BufferManagerTests, RegisterDuplicate) {
  dbms_kernal::BaseFile bf("test_regdup");
  NewBufferManager();

  bm->RegisterFile(&bf);
  bm->RegisterFile(&bf);
  ASSERT_EQ(bm->file_map.size(), 1);
  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";

}

// -------
// PinPage
// -------

// PinPage with an invalid PageId returns nullptr
TEST_F(BufferManagerTests, PinInvalid) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::Page *p = bm->PinPage(dbms_kernal::PageId());
  ASSERT_EQ(p, nullptr);

  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Cache miss: PinPage loads page from disk, sets pin_count=1 and correct page_id
TEST_F(BufferManagerTests, PinExisting) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);

  ASSERT_EQ(p->pin_count, 1);
  ASSERT_EQ(p->page_id.value, pid.value);
  ASSERT_FALSE(p->is_dirty);

  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Cache hit: pinning an already-buffered page returns the same frame and increments pin_count to 2
TEST_F(BufferManagerTests, PinHit) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);

  ASSERT_EQ(p->pin_count, 1);
  ASSERT_EQ(p->page_id.value, pid.value);
  ASSERT_FALSE(p->is_dirty);

  dbms_kernal::Page *pp = bm->PinPage(pid);
  ASSERT_EQ(pp->pin_count, 2);
  ASSERT_EQ(pp->page_id.value, pid.value);
  ASSERT_FALSE(pp->is_dirty);

  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// PinPage for a file not in file_map returns nullptr
TEST_F(BufferManagerTests, PinUnregisteredFile) {
  dbms_kernal::BaseFile bf("test_unreg");
  NewBufferManager();
  // deliberately do NOT register bf

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_EQ(p, nullptr);

  int ret = system("rm -rf test_unreg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// PinPage when all frames are pinned and LRU is empty returns nullptr
TEST_F(BufferManagerTests, PinPoolExhausted) {
  dbms_kernal::BaseFile bf("test_exhaust");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // pin all kPageCount frames and leave them all pinned (nothing in LRU)
  for (uint32_t i = 0; i < kPageCount; ++i) {
    dbms_kernal::PageId pid = bf.CreatePage();
    dbms_kernal::Page *p = bm->PinPage(pid);
    ASSERT_NE(p, nullptr);
  }

  // one more pin with no free frame and no eviction candidate must return nullptr
  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_EQ(p, nullptr);

  int ret = system("rm -rf test_exhaust");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// ---------
// UnpinPage
// ---------

// UnpinPage decrements pin_count to 0 and adds the page to the LRU queue
TEST_F(BufferManagerTests, Unpin) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);

  bm->UnpinPage(p);
  ASSERT_EQ(p->pin_count, 0);
  ASSERT_FALSE(p->is_dirty);

  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// UnpinPage(nullptr) does not crash
TEST_F(BufferManagerTests, UnpinNull) {
  NewBufferManager();
  bm->UnpinPage(nullptr);
}

// UnpinPage on a page whose pin_count is already 0 does not underflow or crash
TEST_F(BufferManagerTests, UnpinAlreadyZero) {
  dbms_kernal::BaseFile bf("test_unpin_zero");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  bm->UnpinPage(p);
  ASSERT_EQ(p->pin_count, 0);

  // second unpin on the same page must not underflow
  bm->UnpinPage(p);
  ASSERT_EQ(p->pin_count, 0);

  int ret = system("rm -rf test_unpin_zero");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Pin a page twice, unpin once: page is NOT in LRU; unpin again: page enters LRU exactly once
TEST_F(BufferManagerTests, UnpinEntersLruAtZero) {
  dbms_kernal::BaseFile bf("test_unpin_lru");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  // pin twice
  dbms_kernal::Page *p = bm->PinPage(pid);
  bm->PinPage(pid);
  ASSERT_EQ(p->pin_count, 2);

  // first unpin: pin_count drops to 1, must NOT be in LRU yet
  bm->UnpinPage(p);
  ASSERT_EQ(p->pin_count, 1);
  ASSERT_EQ(bm->lru_queue.size(), 0u);

  // second unpin: pin_count reaches 0, must enter LRU exactly once
  bm->UnpinPage(p);
  ASSERT_EQ(p->pin_count, 0);
  ASSERT_EQ(bm->lru_queue.size(), 1u);
  ASSERT_EQ(bm->lru_queue.back(), p);

  int ret = system("rm -rf test_unpin_lru");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Pin → unpin (page enters LRU) → re-pin: page is removed from LRU and pin_count is 1
TEST_F(BufferManagerTests, UnpinRepinRemovesFromLru) {
  dbms_kernal::BaseFile bf("test_repin");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);

  // unpin: enters LRU
  bm->UnpinPage(p);
  ASSERT_EQ(bm->lru_queue.size(), 1u);

  // re-pin: must be removed from LRU and pin_count back to 1
  dbms_kernal::Page *pp = bm->PinPage(pid);
  ASSERT_EQ(pp, p);
  ASSERT_EQ(pp->pin_count, 1);
  ASSERT_EQ(bm->lru_queue.size(), 0u);

  int ret = system("rm -rf test_repin");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// --------
// Eviction
// --------

// Basic eviction: dirty page is written back to disk when the pool is full and a new page is pinned
TEST_F(BufferManagerTests, Evict) {
  dbms_kernal::BaseFile bf("test_reg");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // Fully occupy the buffer pool
  dbms_kernal::Page *p = nullptr;
  for (uint32_t i = 0; i < kPageCount; ++i) {
    dbms_kernal::PageId pid = bf.CreatePage();
    p = bm->PinPage(pid);
    ASSERT_NE(p, nullptr);

    ASSERT_EQ(p->pin_count, 1);
    ASSERT_EQ(p->page_id.value, pid.value);
    ASSERT_FALSE(p->is_dirty);
  }

  // Dirty and unpin a page
  p->SetDirty(true);
  bm->UnpinPage(p);

  // Pin another, [p] will be forced out
  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *pp = bm->PinPage(pid);
  ASSERT_NE(pp, nullptr);
  ASSERT_EQ(pp->page_id.value, pid.value);
  ASSERT_FALSE(pp->is_dirty);

  int ret = system("rm -rf test_reg");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Evictions happen in FIFO LRU order: P0 (oldest unpinned) is evicted before P1 (second oldest)
TEST_F(BufferManagerTests, EvictLruOrder) {
  dbms_kernal::BaseFile bf("test_lru_order");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // fill the pool, tracking P0 and P1 specifically
  dbms_kernal::PageId pid0, pid1;
  for (uint32_t i = 0; i < kPageCount; ++i) {
    dbms_kernal::PageId pid = bf.CreatePage();
    if (i == 0) pid0 = pid;
    if (i == 1) pid1 = pid;
    bm->PinPage(pid);
  }

  // unpin P0 first (oldest), then P1 — LRU queue is [P0, P1]
  bm->UnpinPage(bm->page_map.at(pid0));
  bm->UnpinPage(bm->page_map.at(pid1));

  // first eviction must take P0; P1 still in pool
  dbms_kernal::PageId new_pid1 = bf.CreatePage();
  bm->PinPage(new_pid1);
  ASSERT_EQ(bm->page_map.count(pid0), 0u);
  ASSERT_EQ(bm->page_map.count(pid1), 1u);

  // second eviction must take P1, not new_pid1 (still pinned)
  dbms_kernal::PageId new_pid2 = bf.CreatePage();
  bm->PinPage(new_pid2);
  ASSERT_EQ(bm->page_map.count(pid1), 0u);

  int ret = system("rm -rf test_lru_order");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Data written to a dirty page survives eviction: after the page is flushed and evicted,
// re-pinning it reloads the written bytes correctly from disk
TEST_F(BufferManagerTests, EvictDirtyFlushesToDisk) {
  dbms_kernal::BaseFile bf("test_dirty_flush");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // pin a page, write known data into it and mark dirty
  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);
  uint64_t magic = 0xDEADBEEFCAFEBABE;
  memcpy(p->page_data, &magic, sizeof(magic));
  p->SetDirty(true);
  bm->UnpinPage(p);

  // fill the rest of the pool and leave all pinned to force eviction of our dirty page
  for (uint32_t i = 1; i < kPageCount; ++i) {
    dbms_kernal::PageId extra = bf.CreatePage();
    bm->PinPage(extra);
  }
  dbms_kernal::PageId trigger = bf.CreatePage();
  dbms_kernal::Page *trigger_frame = bm->PinPage(trigger);
  ASSERT_NE(trigger_frame, nullptr);
  // our dirty page must have been evicted (flushed to disk) and is no longer in the pool
  ASSERT_EQ(bm->page_map.count(pid), 0u);

  // unpin a trigger to free a slot so we can reload the evicted page
  bm->UnpinPage(trigger_frame);

  // re-pin the evicted page — BM reloads it from disk
  dbms_kernal::Page *reloaded = bm->PinPage(pid);
  ASSERT_NE(reloaded, nullptr);
  uint64_t read_back = 0;
  memcpy(&read_back, reloaded->page_data, sizeof(read_back));
  ASSERT_EQ(read_back, magic);

  int ret = system("rm -rf test_dirty_flush");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Evicting a clean page does not corrupt the frame:
// re-pinning it after eviction gives correct data
TEST_F(BufferManagerTests, EvictCleanPageNoFlush) {
  dbms_kernal::BaseFile bf("test_clean_evict");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // pin a page and write known data but do NOT mark it dirty
  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);
  uint64_t magic = 0x1234567890ABCDEF;
  memcpy(p->page_data, &magic, sizeof(magic));
  // flush manually so the data is on disk before eviction
  bf.FlushPage(pid, p->page_data);
  bm->UnpinPage(p);

  // fill the rest of the pool and force eviction of the clean page
  for (uint32_t i = 1; i < kPageCount; ++i) {
    dbms_kernal::PageId extra = bf.CreatePage();
    bm->PinPage(extra);
  }
  dbms_kernal::PageId trigger = bf.CreatePage();
  dbms_kernal::Page *trigger_frame = bm->PinPage(trigger);
  ASSERT_NE(trigger_frame, nullptr);
  ASSERT_EQ(bm->page_map.count(pid), 0u);

  // unpin a trigger to free a slot so we can reload the evicted page
  bm->UnpinPage(trigger_frame);

  // re-pin: data must reload correctly from disk
  dbms_kernal::Page *reloaded = bm->PinPage(pid);
  ASSERT_NE(reloaded, nullptr);
  uint64_t read_back = 0;
  memcpy(&read_back, reloaded->page_data, sizeof(read_back));
  ASSERT_EQ(read_back, magic);

  int ret = system("rm -rf test_clean_evict");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// ----------
// Destructor
// ----------

// Dirty pages still in the pool are flushed to disk when Uninitialize() is called; a fresh
// BufferManager re-opening the same file can read the written data back
TEST_F(BufferManagerTests, DestructorFlushesDirty) {
  dbms_kernal::BaseFile bf("test_destructor");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // write known data to a page, mark dirty, and leave it unpinned in the pool
  dbms_kernal::PageId pid = bf.CreatePage();
  dbms_kernal::Page *p = bm->PinPage(pid);
  ASSERT_NE(p, nullptr);
  uint64_t magic = 0xBEEFBEEFBEEFBEEF;
  memcpy(p->page_data, &magic, sizeof(magic));
  p->SetDirty(true);
  bm->UnpinPage(p);

  // Uninitialize: destructor must flush the dirty page to disk before freeing frames
  // Initialize() overwrites the stale instance pointer so TearDown's Uninitialize() is safe
  dbms_kernal::BufferManager::Uninitialize();
  dbms_kernal::BufferManager::Initialize(kPageCount);
  bm = dbms_kernal::BufferManager::Get();
  bm->RegisterFile(&bf);

  // re-pin the page — fresh BM loads it from disk
  dbms_kernal::Page *reloaded = bm->PinPage(pid);
  ASSERT_NE(reloaded, nullptr);
  uint64_t read_back = 0;
  memcpy(&read_back, reloaded->page_data, sizeof(read_back));
  ASSERT_EQ(read_back, magic);

  int ret = system("rm -rf test_destructor");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// ----------
// Multi-file
// ----------

// Pages from 3 separate registered BaseFiles coexist in the pool simultaneously with correct
// page_ids and no cross-file contamination
TEST_F(BufferManagerTests, MultiFilePagesCoexist) {
  dbms_kernal::BaseFile bf1("test_mf1");
  dbms_kernal::BaseFile bf2("test_mf2");
  dbms_kernal::BaseFile bf3("test_mf3");
  NewBufferManager();
  bm->RegisterFile(&bf1);
  bm->RegisterFile(&bf2);
  bm->RegisterFile(&bf3);

  dbms_kernal::PageId pid1 = bf1.CreatePage();
  dbms_kernal::PageId pid2 = bf2.CreatePage();
  dbms_kernal::PageId pid3 = bf3.CreatePage();

  dbms_kernal::Page *p1 = bm->PinPage(pid1);
  dbms_kernal::Page *p2 = bm->PinPage(pid2);
  dbms_kernal::Page *p3 = bm->PinPage(pid3);

  // all three frames are distinct and hold the correct page_ids
  ASSERT_NE(p1, nullptr);
  ASSERT_NE(p2, nullptr);
  ASSERT_NE(p3, nullptr);
  ASSERT_NE(p1, p2);
  ASSERT_NE(p2, p3);
  ASSERT_NE(p1, p3);
  ASSERT_EQ(p1->page_id.value, pid1.value);
  ASSERT_EQ(p2->page_id.value, pid2.value);
  ASSERT_EQ(p3->page_id.value, pid3.value);
  ASSERT_EQ(bm->page_map.size(), 3u);

  int ret = system("rm -rf test_mf1 test_mf2 test_mf3");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Eviction selects the LRU victim regardless of which file it came from; a new page from a
// third file loads correctly after cross-file eviction
TEST_F(BufferManagerTests, MultiFileEvictionCrossFile) {
  dbms_kernal::BaseFile bf1("test_mfev1");
  dbms_kernal::BaseFile bf2("test_mfev2");
  dbms_kernal::BaseFile bf3("test_mfev3");
  NewBufferManager();
  bm->RegisterFile(&bf1);
  bm->RegisterFile(&bf2);
  bm->RegisterFile(&bf3);

  // fill pool: alternate pages from bf1 and bf2, tracking the first one
  dbms_kernal::PageId first_pid;
  for (uint32_t i = 0; i < kPageCount; ++i) {
    dbms_kernal::BaseFile &src = (i % 2 == 0) ? bf1 : bf2;
    dbms_kernal::PageId pid = src.CreatePage();
    if (i == 0) first_pid = pid;
    bm->PinPage(pid);
  }

  // unpin the first page (from bf1) — it becomes the LRU victim
  bm->UnpinPage(bm->page_map.at(first_pid));

  // pin a page from bf3 — eviction must select the bf1 victim regardless of file origin
  dbms_kernal::PageId pid3 = bf3.CreatePage();
  dbms_kernal::Page *p3 = bm->PinPage(pid3);
  ASSERT_NE(p3, nullptr);
  ASSERT_EQ(p3->page_id.value, pid3.value);
  ASSERT_EQ(bm->page_map.count(first_pid), 0u);  // bf1 page was evicted
  ASSERT_EQ(bm->page_map.count(pid3), 1u);        // bf3 page is now in pool

  int ret = system("rm -rf test_mfev1 test_mfev2 test_mfev3");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Data written to pages on each of 3 different files survives eviction and reloads correctly
// when re-pinned in reverse order, verifying no cross-file data contamination through eviction
TEST_F(BufferManagerTests, MultiFileIndependentAccess) {
  dbms_kernal::BaseFile bf1("test_mfind1");
  dbms_kernal::BaseFile bf2("test_mfind2");
  dbms_kernal::BaseFile bf3("test_mfind3");
  NewBufferManager();
  bm->RegisterFile(&bf1);
  bm->RegisterFile(&bf2);
  bm->RegisterFile(&bf3);

  uint64_t magic1 = 0x1111111111111111;
  uint64_t magic2 = 0x2222222222222222;
  uint64_t magic3 = 0x3333333333333333;

  // write distinct data to one page on each file, mark dirty, unpin — enters LRU in order
  // LRU after: [pid1, pid2, pid3]
  dbms_kernal::PageId pid1 = bf1.CreatePage();
  dbms_kernal::Page *p1 = bm->PinPage(pid1);
  memcpy(p1->page_data, &magic1, sizeof(magic1));
  p1->SetDirty(true);
  bm->UnpinPage(p1);

  dbms_kernal::PageId pid2 = bf2.CreatePage();
  dbms_kernal::Page *p2 = bm->PinPage(pid2);
  memcpy(p2->page_data, &magic2, sizeof(magic2));
  p2->SetDirty(true);
  bm->UnpinPage(p2);

  dbms_kernal::PageId pid3 = bf3.CreatePage();
  dbms_kernal::Page *p3 = bm->PinPage(pid3);
  memcpy(p3->page_data, &magic3, sizeof(magic3));
  p3->SetDirty(true);
  bm->UnpinPage(p3);

  // fill the remaining 7 empty frames with pinned pages, pool is now full
  for (uint32_t i = 0; i < kPageCount - 3; ++i) {
    dbms_kernal::PageId extra = bf1.CreatePage();
    bm->PinPage(extra);
  }

  // force 3 evictions — LRU order means pid1 flushed first, then pid2, then pid3
  dbms_kernal::Page *t1 = bm->PinPage(bf1.CreatePage());
  dbms_kernal::Page *t2 = bm->PinPage(bf1.CreatePage());
  dbms_kernal::Page *t3 = bm->PinPage(bf1.CreatePage());
  ASSERT_EQ(bm->page_map.count(pid1), 0u);
  ASSERT_EQ(bm->page_map.count(pid2), 0u);
  ASSERT_EQ(bm->page_map.count(pid3), 0u);

  // unpin the 3 trigger frames to make room for reloads
  bm->UnpinPage(t1);
  bm->UnpinPage(t2);
  bm->UnpinPage(t3);

  // re-pin in reverse order (pid3, pid2, pid1) — each must reload its own file's data
  dbms_kernal::Page *r3 = bm->PinPage(pid3);
  ASSERT_NE(r3, nullptr);
  uint64_t rb3 = 0;
  memcpy(&rb3, r3->page_data, sizeof(rb3));
  ASSERT_EQ(rb3, magic3);

  dbms_kernal::Page *r2 = bm->PinPage(pid2);
  ASSERT_NE(r2, nullptr);
  uint64_t rb2 = 0;
  memcpy(&rb2, r2->page_data, sizeof(rb2));
  ASSERT_EQ(rb2, magic2);

  dbms_kernal::Page *r1 = bm->PinPage(pid1);
  ASSERT_NE(r1, nullptr);
  uint64_t rb1 = 0;
  memcpy(&rb1, r1->page_data, sizeof(rb1));
  ASSERT_EQ(rb1, magic1);

  int ret = system("rm -rf test_mfind1 test_mfind2 test_mfind3");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// -----------
// Concurrency
// -----------

// 16 threads simultaneously PinPage the same page; after join pin_count == 16 and only one frame
// exists for that page in page_map
TEST_F(BufferManagerTests, ConcurrentPinSamePage) {
  static const int kThreads = 16;
  dbms_kernal::BaseFile bf("test_con_pin_same");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();

  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&]() {
      bm->PinPage(pid);
    });
  }
  for (auto &t : threads) t.join();

  // exactly one frame in page_map for this page, pin_count reflects all 16 pins
  ASSERT_EQ(bm->page_map.count(pid), 1u);
  ASSERT_EQ(bm->page_map.at(pid)->pin_count, kThreads);
  ASSERT_EQ(bm->page_map.at(pid)->page_id.value, pid.value);

  int ret = system("rm -rf test_con_pin_same");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// A page is pinned 16 times then 16 threads each unpin once simultaneously; after join pin_count == 0
// and the page is in the LRU queue exactly once
TEST_F(BufferManagerTests, ConcurrentUnpinSamePage) {
  static const int kThreads = 16;
  dbms_kernal::BaseFile bf("test_con_unpin_same");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();

  // pin 16 times sequentially so all threads start with a valid page to unpin
  dbms_kernal::Page *p = nullptr;
  for (int i = 0; i < kThreads; ++i) {
    p = bm->PinPage(pid);
  }
  ASSERT_EQ(p->pin_count, kThreads);

  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&]() {
      bm->UnpinPage(p);
    });
  }
  for (auto &t : threads) t.join();

  // all 16 unpins landed: pin_count == 0, page entered LRU exactly once
  ASSERT_EQ(p->pin_count, 0);
  ASSERT_EQ(bm->lru_queue.size(), 1u);
  ASSERT_EQ(bm->lru_queue.front(), p);

  int ret = system("rm -rf test_con_unpin_same");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// 10 threads each pin a distinct page filling the pool; after join all 10 pages are in page_map
// with pin_count == 1 and no frame is shared between two different pages
TEST_F(BufferManagerTests, ConcurrentPinDifferentPages) {
  dbms_kernal::BaseFile bf("test_con_pin_diff");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // pre-create kPageCount pages on disk before launching threads
  std::vector<dbms_kernal::PageId> pids;
  pids.reserve(kPageCount);
  for (uint32_t i = 0; i < kPageCount; ++i) {
    pids.push_back(bf.CreatePage());
  }

  std::vector<std::thread> threads;
  threads.reserve(kPageCount);
  for (uint32_t i = 0; i < kPageCount; ++i) {
    threads.emplace_back([&, i]() {
      bm->PinPage(pids[i]);
    });
  }
  for (auto &t : threads) t.join();

  // every page is in page_map with pin_count == 1, no two pages share a frame
  ASSERT_EQ(bm->page_map.size(), kPageCount);
  std::set<dbms_kernal::Page *> frames_seen;
  for (uint32_t i = 0; i < kPageCount; ++i) {
    ASSERT_EQ(bm->page_map.count(pids[i]), 1u);
    dbms_kernal::Page *frame = bm->page_map.at(pids[i]);
    ASSERT_EQ(frame->pin_count, 1);
    ASSERT_EQ(frame->page_id.value, pids[i].value);
    ASSERT_TRUE(frames_seen.insert(frame).second) << "two pages share the same frame";
  }

  int ret = system("rm -rf test_con_pin_diff");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// 16 threads each loop 2000 times: pin then unpin the same page; after join pin_count == 0,
// no underflow, no crash
TEST_F(BufferManagerTests, ConcurrentPinUnpinSamePage) {
  static const int kThreads = 16;
  static const int kIters   = 2000;
  dbms_kernal::BaseFile bf("test_con_pin_unpin");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();

  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&]() {
      for (int j = 0; j < kIters; ++j) {
        dbms_kernal::Page *p = bm->PinPage(pid);
        bm->UnpinPage(p);
      }
    });
  }
  for (auto &t : threads) t.join();

  // all pins and unpins balanced: pin_count == 0, page is in LRU exactly once
  ASSERT_EQ(bm->page_map.count(pid), 1u);
  dbms_kernal::Page *p = bm->page_map.at(pid);
  ASSERT_EQ(p->pin_count, 0);
  ASSERT_EQ(bm->lru_queue.size(), 1u);

  int ret = system("rm -rf test_con_pin_unpin");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Pool is full with all pages unpinned in LRU; 8 threads simultaneously pin distinct new pages,
// all racing to evict from the LRU queue; after join all 8 new pages are in page_map with
// pin_count == 1 and no two pages share a frame
TEST_F(BufferManagerTests, ConcurrentPinEviction) {
  static const int kThreads = 8;
  dbms_kernal::BaseFile bf("test_con_evict");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // fill pool and unpin all — pool is full, every frame in LRU, nothing pinned
  for (uint32_t i = 0; i < kPageCount; ++i) {
    dbms_kernal::PageId pid = bf.CreatePage();
    dbms_kernal::Page *p = bm->PinPage(pid);
    bm->UnpinPage(p);
  }
  ASSERT_EQ(bm->lru_queue.size(), kPageCount);

  // pre-create the new pages on disk before launching threads
  std::vector<dbms_kernal::PageId> new_pids;
  new_pids.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    new_pids.push_back(bf.CreatePage());
  }

  // 8 threads race to pin 8 distinct new pages, each must evict an LRU victim
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&, i]() {
      bm->PinPage(new_pids[i]);
    });
  }
  for (auto &t : threads) t.join();

  // all 8 new pages are in page_map, each with pin_count == 1, no shared frames
  std::set<dbms_kernal::Page *> frames_seen;
  for (int i = 0; i < kThreads; ++i) {
    ASSERT_EQ(bm->page_map.count(new_pids[i]), 1u);
    dbms_kernal::Page *frame = bm->page_map.at(new_pids[i]);
    ASSERT_EQ(frame->pin_count, 1);
    ASSERT_EQ(frame->page_id.value, new_pids[i].value);
    ASSERT_TRUE(frames_seen.insert(frame).second) << "two pages share the same frame";
  }

  int ret = system("rm -rf test_con_evict");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Mix of pinners and unpinners racing on the same page simultaneously; after join pin_count equals
// the net difference between pin and unpin calls, with no underflow
TEST_F(BufferManagerTests, ConcurrentMixedSamePage) {
  static const int kThreads = 8;
  dbms_kernal::BaseFile bf("test_con_mixed_same");
  NewBufferManager();
  bm->RegisterFile(&bf);

  dbms_kernal::PageId pid = bf.CreatePage();

  // pre-pin 16 times so the minimum intermediate count is 16-8=8, guaranteeing no underflow
  // even if all 8 unpinner threads run before any pinner thread
  dbms_kernal::Page *p = nullptr;
  for (int i = 0; i < kThreads * 2; ++i) {
    p = bm->PinPage(pid);
  }
  ASSERT_EQ(p->pin_count, kThreads * 2);

  // launch 8 pure pinner threads and 8 pure unpin threads simultaneously
  std::vector<std::thread> threads;
  threads.reserve(kThreads * 2);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&]() { bm->PinPage(pid); });
  }
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&]() { bm->UnpinPage(p); });
  }
  for (auto &t : threads) t.join();

  // net change is zero: pin_count must equal the pre-pin count (16), never underflowed
  ASSERT_EQ(p->pin_count, kThreads * 2);
  ASSERT_EQ(bm->lru_queue.size(), 0u);

  int ret = system("rm -rf test_con_mixed_same");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// 4 threads each do pin/dirty/unpin cycles on their own distinct page simultaneously; after join
// each thread's written data is readable from disk and per-page pin_count is correct
TEST_F(BufferManagerTests, ConcurrentMixedDifferentPages) {
  static const int kThreads = 4;
  dbms_kernal::BaseFile bf("test_con_mixed_diff");
  NewBufferManager();
  bm->RegisterFile(&bf);

  // pre-create one page per thread and record the magic value each thread will write
  std::vector<dbms_kernal::PageId> pids;
  std::vector<uint64_t> magics;
  pids.reserve(kThreads);
  magics.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    pids.push_back(bf.CreatePage());
    magics.push_back(0x1111111111111111ULL * (i + 1));
  }

  // each thread pins its own page, writes its magic, marks dirty, then unpins — 100 times
  std::vector<std::thread> threads;
  threads.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&, i]() {
      for (int it = 0; it < 100; ++it) {
        dbms_kernal::Page *p = bm->PinPage(pids[i]);
        memcpy(p->page_data, &magics[i], sizeof(magics[i]));
        p->SetDirty(true);
        bm->UnpinPage(p);
      }
    });
  }
  for (auto &t : threads) t.join();

  // after join: each page has pin_count == 0 and its magic is readable
  // clear dirty before unpin so the destructor has nothing to flush after bf goes out of scope
  for (int i = 0; i < kThreads; ++i) {
    dbms_kernal::Page *p = bm->PinPage(pids[i]);
    ASSERT_NE(p, nullptr);
    ASSERT_EQ(p->pin_count, 1);
    uint64_t read_back = 0;
    memcpy(&read_back, p->page_data, sizeof(read_back));
    ASSERT_EQ(read_back, magics[i]);
    // set not dirty so destructor doesnt try to flush dangling pointer
    // after test ends, local pages destroyed but destructor will try to flush dirty pages
    p->SetDirty(false);
    bm->UnpinPage(p);
  }

  int ret = system("rm -rf test_con_mixed_diff");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

// Some threads register new BaseFiles while others simultaneously call PinPage; after join all
// registered files appear in file_map and all PinPage calls return either a valid frame or nullptr
// with no crash or corrupted state
TEST_F(BufferManagerTests, ConcurrentRegisterAndPin) {
  static const int kThreads = 4;

  // pre-create files and pages before launching any threads
  std::vector<dbms_kernal::BaseFile *> files;
  std::vector<dbms_kernal::PageId> pids;
  files.reserve(kThreads);
  pids.reserve(kThreads);
  for (int i = 0; i < kThreads; ++i) {
    files.push_back(new dbms_kernal::BaseFile("test_con_reg_pin_" + std::to_string(i)));
    pids.push_back(files[i]->CreatePage());
  }

  NewBufferManager();

  // half the threads register files, other half simultaneously pin pages
  // pin threads may get nullptr if file not yet registered — that is acceptable
  std::vector<std::thread> threads;
  threads.reserve(kThreads * 2);
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&, i]() { bm->RegisterFile(files[i]); });
  }
  for (int i = 0; i < kThreads; ++i) {
    threads.emplace_back([&, i]() { bm->PinPage(pids[i]); });
  }
  for (auto &t : threads) t.join();

  // all files must be registered after join
  ASSERT_EQ(bm->file_map.size(), (size_t)kThreads);
  for (int i = 0; i < kThreads; ++i) {
    ASSERT_EQ(bm->file_map.count(files[i]->GetId()), 1u);
  }

  // any page that was successfully pinned must have a valid consistent frame
  for (int i = 0; i < kThreads; ++i) {
    if (bm->page_map.count(pids[i])) {
      dbms_kernal::Page *frame = bm->page_map.at(pids[i]);
      ASSERT_EQ(frame->page_id.value, pids[i].value);
      ASSERT_GE(frame->pin_count, 0);
    }
  }

  for (int i = 0; i < kThreads; ++i) {
    delete files[i];
  }
  for (int i = 0; i < kThreads; ++i) {
    int ret = system(("rm -rf test_con_reg_pin_" + std::to_string(i)).c_str());
    LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
  }
}

// Real-world simulation: 6 concurrent users with distinct roles interact with the buffer
// manager simultaneously across 3 files, forcing eviction, dirty writes, cross-file access,
// and multi-page pinning.
TEST_F(BufferManagerTests, ConcurrentRealWorldSimulation) {
  static const int kPages = 5;

  dbms_kernal::BaseFile bf_a("test_rw_a");
  dbms_kernal::BaseFile bf_b("test_rw_b");
  dbms_kernal::BaseFile bf_c("test_rw_c");
  NewBufferManager();
  bm->RegisterFile(&bf_a);
  bm->RegisterFile(&bf_b);
  bm->RegisterFile(&bf_c);

  // pre-create all 15 pages on disk before any thread starts
  std::vector<dbms_kernal::PageId> pids_a, pids_b, pids_c;
  for (int i = 0; i < kPages; ++i) {
    pids_a.push_back(bf_a.CreatePage());
    pids_b.push_back(bf_b.CreatePage());
    pids_c.push_back(bf_c.CreatePage());
  }

  // writer's deterministic magic for file_b
  auto b_magic = [](int pg) -> uint64_t {
    return (uint64_t)(pg + 1) * 0x1111111111111111ULL;
  };

  std::vector<std::thread> threads;
  threads.reserve(6);

  // Thread 0: Sequential Reader
  // scans all file_a pages 500 times
  threads.emplace_back([&]() {
    for (int it = 0; it < 500; ++it) {
      for (int pg = 0; pg < kPages; ++pg) {
        dbms_kernal::Page *p = bm->PinPage(pids_a[pg]);
        if (p) bm->UnpinPage(p);
      }
    }
  });

  // Thread 1: Writer
  // writes deterministic magic to each file_b page and marks dirty, 150 full passes
  threads.emplace_back([&]() {
    for (int it = 0; it < 150; ++it) {
      for (int pg = 0; pg < kPages; ++pg) {
        dbms_kernal::Page *p = bm->PinPage(pids_b[pg]);
        if (p) {
          uint64_t magic = b_magic(pg);
          memcpy(p->page_data, &magic, sizeof(magic));
          p->SetDirty(true);
          bm->UnpinPage(p);
        }
      }
    }
  });

  // Thread 2: Cross-file Scanner
  // pins and unpins all 15 pages across all 3 files in order, 100 passes
  threads.emplace_back([&]() {
    for (int it = 0; it < 100; ++it) {
      for (int pg = 0; pg < kPages; ++pg) {
        dbms_kernal::Page *pa = bm->PinPage(pids_a[pg]);
        if (pa) bm->UnpinPage(pa);
        dbms_kernal::Page *pb = bm->PinPage(pids_b[pg]);
        if (pb) bm->UnpinPage(pb);
        dbms_kernal::Page *pc = bm->PinPage(pids_c[pg]);
        if (pc) bm->UnpinPage(pc);
      }
    }
  });

  // Thread 3: Long-holder
  // pins file_c[4] and holds it for the duration of a work loop
  threads.emplace_back([&]() {
    dbms_kernal::Page *held = bm->PinPage(pids_c[kPages - 1]);
    for (int work = 0; work < 2000; ++work) {
      for (int pg = 0; pg < kPages - 1; ++pg) {
        dbms_kernal::Page *p = bm->PinPage(pids_c[pg]);
        if (p) bm->UnpinPage(p);
      }
    }
    if (held) bm->UnpinPage(held);
  });

  // Thread 4: Multi-page Worker
  // simultaneously holds one page from each file for 100 iterations
  threads.emplace_back([&]() {
    for (int it = 0; it < 100; ++it) {
      dbms_kernal::Page *pa = bm->PinPage(pids_a[it % kPages]);
      dbms_kernal::Page *pb = bm->PinPage(pids_b[it % kPages]);
      dbms_kernal::Page *pc = bm->PinPage(pids_c[it % kPages]);
      if (pa) bm->UnpinPage(pa);
      if (pb) bm->UnpinPage(pb);
      if (pc) bm->UnpinPage(pc);
    }
  });

  // Thread 5: Mixed R/W
  // alternates reading file_a and writing to file_c each iteration
  threads.emplace_back([&]() {
    for (int it = 0; it < 500; ++it) {
      dbms_kernal::Page *pa = bm->PinPage(pids_a[it % kPages]);
      if (pa) bm->UnpinPage(pa);
      dbms_kernal::Page *pc = bm->PinPage(pids_c[it % kPages]);
      if (pc) {
        uint64_t magic = 0xCCCCCCCCCCCCCCCCULL + (uint64_t)it;
        memcpy(pc->page_data, &magic, sizeof(magic));
        pc->SetDirty(true);
        bm->UnpinPage(pc);
      }
    }
  });

  for (auto &t : threads) t.join();

  // --- Post-join invariants ---

  // 1. file_b pages must have the writer's final magic
  for (int pg = 0; pg < kPages; ++pg) {
    dbms_kernal::Page *p = bm->PinPage(pids_b[pg]);
    ASSERT_NE(p, nullptr) << "file_b page " << pg << " could not be pinned after join";
    uint64_t read_back = 0;
    memcpy(&read_back, p->page_data, sizeof(read_back));
    ASSERT_EQ(read_back, b_magic(pg)) << "file_b page " << pg << " has wrong data after join";
    p->SetDirty(false);
    bm->UnpinPage(p);
  }

  // 2. file_a pages must still be zeroed
  for (int pg = 0; pg < kPages; ++pg) {
    dbms_kernal::Page *p = bm->PinPage(pids_a[pg]);
    ASSERT_NE(p, nullptr) << "file_a page " << pg << " could not be pinned after join";
    uint64_t read_back = 0;
    memcpy(&read_back, p->page_data, sizeof(read_back));
    ASSERT_EQ(read_back, 0u) << "file_a page " << pg << " was unexpectedly modified";
    bm->UnpinPage(p);
  }

  // 3. every frame in page_map has a valid page_id matching its key and no
  // two entries share the same frame pointer
  std::set<dbms_kernal::Page *> frames_seen;
  for (auto &[pid, frame] : bm->page_map) {
    ASSERT_EQ(frame->page_id.value, pid.value);
    ASSERT_TRUE(frames_seen.insert(frame).second) << "two page_map entries share a frame";
  }

  // 4. clear all dirty flags so the destructor has nothing to flush
  for (uint32_t i = 0; i < kPageCount; ++i) {
    bm->page_frames[i].SetDirty(false);
  }

  int ret = system("rm -rf test_rw_a test_rw_b test_rw_c");
  LOG_IF(FATAL, ret == -1) << "Error cleaning up testing files";
}

}  // namespace dbms_kernal

int main(int argc, char **argv) {
  ::google::InitGoogleLogging(argv[0]);
  ::testing::InitGoogleTest(&argc, argv);
  return RUN_ALL_TESTS();
}
