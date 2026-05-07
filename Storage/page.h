// DBMS - Database Management System
// Author - Rashed Hadi

#pragma once

#include <cstdint>
#include <glog/logging.h>

#include <Include/types.h>

namespace dbms_kernal {

// Two types of pages in the system
// Page layouts (PAGE_SIZE = 4096 bytes):
//
// DataPage:
// |<----------- data[PAGE_SIZE - 4] = 4092 bytes ----------->|rc |rs |
// |  record 0  |  record 1  | ... |  record N  |..| bit array|2B |2B |
// ^                                                           ^
// data[0]                          bit array grows leftward --+
//
//   - Records packed left-to-right starting at data[0]
//   - Bit array packed right-to-left from data[PAGE_SIZE-5], one bit per slot
//   - record_count (rc): number of occupied slots            (2 bytes)
//   - record_size  (rs): size of each record in bytes        (2 bytes)
//   - Capacity = (PAGE_SIZE - 4) * 8 / (record_size * 8 + 1)
//
// DirectoryPage:
// |  entry 0  |  entry 1  |  entry 2  | ... |  entry 1023  |
// |  4 bytes  |  4 bytes  |  4 bytes  | ... |  4 bytes     |
//
//   Each Entry (4 bytes):
//   | free_slots (2B) | allocated (1B) | created (1B) |
//   - free_slots: number of free slots remaining in the corresponding data page
//   - allocated:  true if the data page is currently in use
//   - created:    true if the data page physically exists on disk
//   - Entry i tracks data page i within a file segment
//   - Directory page index = data_page_num / 1024
//   - Entry index within directory = data_page_num % 1024

struct DataPage {
  // Data area, including actual data that starts from data[0], and the bit
  // array (excluding record count) that precedes record count and record size
  // information which are at the end of the page
  char data[PAGE_SIZE - sizeof(uint16_t) * 2];

  // Number of valid records (occupied slots), located at the end of the page
  uint16_t record_count;

  // Record size, located at the end of the page
  uint16_t record_size;

  // Set the bit in the bit arrary for the given slot ID
  // @slot_id: index of the slot to set
  // @value: true to mark occupied, false to mark free
  void SetBitArray(uint32_t slot_id, bool value);

  DataPage() : data{0}, record_count(0), record_size(0) {}
  explicit DataPage(uint16_t record_size)
      : data{0}, record_count(0), record_size(record_size) {}

  // Returns true if the given slot is occupied
  // @slot: index of the slot to check
  bool SlotOccupied(uint16_t slot);

  // Retrieve a record with a given RID from the page
  // @rid: RID of the record to read
  // @out_buf: buffer to copy the record into
  bool Read(RID rid, void *out_buf);

  // Insert a new record
  // @record: pointer to the record data to insert
  // @out_slot_id: set to the slot ID of the inserted record
  bool Insert(const char *record, uint32_t &out_slot_id);

  // Two methods that will be used by insert
  // This will allow for WAL for insert

  // @out_slot_id: set to the slot id found
  bool AllocateSlot(uint32_t &out_slot_id);

  // @record: pointer to record data to insert
  // @slot_id: slot to write data into
  bool WriteSlot(const char *record, uint32_t slot_id);

  // Delete a record by a given RID
  // @rid: RID of the record to delete
  bool Delete(RID rid);

  // Update a record with the given RID
  // @rid: RID of the record to update
  // @new_record: pointer to the new record data
  bool Update(RID rid, const char *new_record);

  // Return the maximum number of records that can be stored in this page
  // @record_size: size of each record in bytes
  static uint16_t GetCapacity(uint16_t record_size);

  inline uint16_t GetRecordSize() { return record_size; }
  inline uint16_t GetRecordCount() { return record_count; }
};

// Directory priage that consists of Entes, each Entry represents a data page
struct DirectoryPage {
  struct Entry {
    uint16_t free_slots;
    bool allocated;
    bool created;
    Entry() : allocated(false), created(false) {}
  };

  Entry entries[PAGE_SIZE / sizeof(Entry)];

  static_assert(PAGE_SIZE % sizeof(Entry) == 0,
                "Page size not a multiple of Entry size");
};

static_assert(sizeof(DataPage) == PAGE_SIZE, "Wrong data page size");
static_assert(sizeof(DirectoryPage) == PAGE_SIZE, "Wrong dir page size");
}  // namespace dbms_kernal
