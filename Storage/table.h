// DBMS Kernel
// Author - Rashed Hadi

#pragma once

#include "Storage/file.h"
#include "Storage/page.h"

namespace dbms_kernel {

// Forward declaration to avoid circular includes
struct Transaction;

// User-facing table abstraction
struct Table {
public:
  Table(std::string name, uint32_t record_size);
  ~Table() {}

  // Insert a record to the table, returns the inserted record's RID
  // @tx: transaction performing the insert
  // @record: pointer to the record
  RID Insert(Transaction *tx, const char *record);

  // Read a record with a given RID
  // @tx: transaction performing the read
  // @rid: RID of the record to be read
  // @out_buf: memory provided by user to store the read record
  bool Read(Transaction *tx, RID rid, void *out_buf);

  // Delete a record with the given RID
  // @tx: transaction performing the delete
  // @rid: RID of the record to be deleted
  bool Delete(Transaction *tx, RID rid);

  // Update a record with the given RID, and the new record
  // @tx: transaction performing the update
  // @rid: RID of the record to be updated
  // @record: pointer to the new record value
  bool Update(Transaction *tx, RID rid, const char *record);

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

}  // namespace dbms_kernel
