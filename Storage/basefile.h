// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include <Include/types.h>
#include <atomic>
#include <mutex>

namespace dbms_kernel {

// Low-level primitives for reading and writing pages
struct BaseFile {
  BaseFile() {}
  explicit BaseFile(std::string name);
  ~BaseFile();

  // Write a page to storage
  // @pid: ID of the page to write
  // @page: pointer to the page data to flush
  bool FlushPage(PageId pid, void *page);

  // Load a page from storage
  // @pid: ID of the page to load
  // @out_buf: buffer to load the page into
  bool LoadPage(PageId pid, void *out_buf);

  // Create a new page in the file; returns the ID of the new page
  PageId CreatePage();

  // Retu idrn the ID of this file
  inline int GetId() { return id; }

  // Return the number of created pages
  inline uint32_t GetPageCount() { return page_count; }

  // Return the file descriptor
  inline int GetFd() { return id; }

  // ID of this file, also the file descriptor of the underlying file
  int id;

  // Number of pages the file currently has
  std::atomic<uint32_t> page_count;

  // add a lock for synchronization
  std::mutex file_lock;
};

}  // namespace dbms_kernel
