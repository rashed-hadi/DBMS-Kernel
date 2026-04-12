// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include "Storage/file.h"
#include "Storage/page.h"

namespace yase {

// User-facing table abstraction
struct Table {
public:
  Table(std::string name, uint32_t record_size);
  ~Table() {}

  // Insert a record to the table, returns the inserted record's RID
  RID Insert(const char *record);

  // Read a record with a given RID
  bool Read(RID rid, void *out_buf);

  // Delete a record with the given RID
  bool Delete(RID rid);

  // Update a record with the given RID, and the new record
  bool Update(RID rid, const char *record);

  // Return the ID of the underlying File
  inline int GetFileId() { return file.GetId(); }

  // The table's name
  std::string table_name;

  // The underlying file
  File file;

  // ID of the page which has free space
  PageId next_free_pid;

  // Record size supported by this table
  uint32_t record_size;

  // Latch protecting the table structure
  std::mutex latch;
};

} // namespace yase
