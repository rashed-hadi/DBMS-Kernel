// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include "../yase_internal.h"
#include "Storage/basefile.h"
#include "Storage/page.h"

namespace yase {

// Underlying structure of Table to read/write data
struct File : public BaseFile {
  ~File();
  File(std::string name, uint16_t record_size);

  // Allocate a new data page
  // Returns the Page ID of the allocated page
  // If no page is allocated, return an invalid PageId
  PageId AllocatePage();

  // Deallocate an existing page
  // @pid: ID of the page to be deallocated
  bool DeallocatePage(PageId pid);

  // Return a pointer to the dir basefile object
  inline BaseFile *GetDir() { return &dir; }

  // Return true if the specified page is allocated (i.e., "exists")
  // @pid: ID of the page to check
  bool PageExists(PageId pid);

  // Try to find a previously-deallocated page, and allocate it
  // Returns invalid PageId if no such page is found.
  PageId ScavengePage();

  // BaseFile for managing directory pages
  BaseFile dir;

  // Record size supported by data pages in this file
  uint16_t record_size;
};

} // namespace yase
