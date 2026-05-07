// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include <Include/types.h>
#include "Storage/basefile.h"
#include "Storage/page.h"

namespace dbms_kernal {

// Underlying structure of Table to read/write data
struct File : public BaseFile {
  ~File();
  File(std::string name, uint16_t record_size);

  // Allocate a new data page
  // @tid: ID of the transaction performing the allocation
  // Returns the Page ID of the allocated page
  // If no page is allocated, return an invalid PageId
  PageId AllocatePage(uint64_t tid);

  // Deallocate an existing page
  // @pid: ID of the page to be deallocated
  // @tid: ID of the transaction performing the deallocation
  bool DeallocatePage(PageId pid, uint64_t tid);

  // Return a pointer to the dir basefile object
  inline BaseFile *GetDir() { return &dir; }

  // Return true if the specified page is allocated (i.e., "exists")
  // @pid: ID of the page to check
  bool PageExists(PageId pid);

  // Try to find a previously-deallocated page, and allocate it
  // @tid: ID of the transaction performing the allocation
  // Returns invalid PageId if no such page is found.
  PageId ScavengePage(uint64_t tid);

  // BaseFile for managing directory pages
  BaseFile dir;

  // Record size supported by data pages in this file
  uint16_t record_size;
};

}  // namespace dbms_kernal
