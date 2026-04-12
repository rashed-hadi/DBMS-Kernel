// YASE - Yet Another Storage Engine
// Author - Rashed Hadi
#pragma once

#include <algorithm>
#include <gtest/gtest_prod.h>
#include <list>
#include <map>
#include <memory>
#include <mutex>
#include <unordered_map>

#include "file.h"
#include "page.h"

namespace yase {
// 4Kb pages
// const int PAGE_SIZE = 4096

struct BufferManager;

// Representation of a page in memory. The buffer has an array of Pages to
// accommodate DataPages and DirectoryPages.
struct Page {
  // Whether the page is dirty
  bool is_dirty;

  // Pin count - the number of users of this page
  uint16_t pin_count;

  // ID of the page held in page_data
  PageId page_id;

  // Space to hold a real page loaded from storage
  char page_data[PAGE_SIZE];

  Page() : is_dirty(false), pin_count(0) {}
  ~Page() {}

  // add latch to a page
  std::mutex page_lock;

  // Helper functions
  inline DataPage *GetDataPage() { return (DataPage *)page_data; }
  inline DirectoryPage *GetDirPage() { return (DirectoryPage *)page_data; }
  inline void SetDirty(bool dirty) { is_dirty = dirty; }
  inline PageId GetPageId() { return page_id; }
  inline void IncPinCount() { pin_count += 1; }
  inline void DecPinCount() { pin_count -= 1; }
  inline bool IsDirty() { return is_dirty; }
  inline uint16_t GetPinCount() { return pin_count; }
};

// Hash function for PageId
struct PageIdHash {
  std::size_t operator()(const PageId &pid) const {
    return std::hash<int>()(pid.GetFileId()) ^
           (std::hash<int>()(pid.GetPageNum()) << 1);
  }
};

// Equality function for PageId
struct PageIdEqual {
  bool operator()(const PageId &lhs, const PageId &rhs) const {
    // extract file ids and page nums for comparison
    uint32_t lhs_file_id = lhs.GetFileId();
    uint32_t lhs_page_num = lhs.GetPageNum();
    uint32_t rhs_file_id = rhs.GetFileId();
    uint32_t rhs_page_num = rhs.GetPageNum();

    return lhs_file_id == rhs_file_id && lhs_page_num == rhs_page_num;
  }
};

struct BufferManager {
  static BufferManager *instance;

  inline static void Initialize(uint32_t page_count) {
    BufferManager::instance = new BufferManager(page_count);
  }
  inline static void Uninitialize() { delete BufferManager::instance; }
  inline static BufferManager *Get() { return instance; }

  BufferManager(BufferManager const &) = delete;
  void operator=(BufferManager const &) = delete;

  // Pin a page
  // @page_id: ID of the page to pin
  // Returns a page frame containing the pinned page; nullptr if the page cannot
  // be pinned
  Page *PinPage(PageId page_id);

  // Unpin a page
  // @page: Page to unpin
  void UnpinPage(Page *page);

  // Add the file ID - BaseFile* mappings to support multiple tables
  // @file: pointer to the File object
  void RegisterFile(BaseFile *bf);

  // Buffer manager constructor
  // @page_count: number of pages in the buffer pool
  explicit BufferManager(uint32_t page_count);
  ~BufferManager();

  // File ID - BaseFile* mapping
  std::map<int, BaseFile *> file_map;

  // Page ID - Page frame mapping
  std::unordered_map<PageId, Page *, PageIdHash, PageIdEqual> page_map;

  // Number of page frames
  uint32_t page_count;

  // An array of buffer pages
  Page *page_frames;

  // add a lru queue for eviction
  std::list<Page *> lru_queue;

  // add a lock for synchronization
  std::mutex buffer_lock;
};
} // namespace yase
