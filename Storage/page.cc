// DBMS - Database Management System
// Author - Rashed Hadi

#include "Storage/page.h"
#include <cstdint>
#include <cstring>
#include <gflags/gflags_declare.h>
#include <glog/logging.h>
#include <sys/types.h>

namespace dbms_kernal {

// insert page helper to find a valid slot
bool DataPage::AllocateSlot(uint32_t &out_slot_id) {

  //check if there is space on the page
  auto max_slots = GetCapacity(record_size);
  if (record_count + 1 > max_slots) {
    return false;
  }

  // Search through the space to find a free slot
  for (uint32_t i = 0; i < max_slots; ++i) {
    if (!SlotOccupied(i)) {
      // set bit array to true
      SetBitArray(i, true);
      LOG_IF(FATAL, !SlotOccupied(i)) << "Failed setting bit arrayuint16_t slot";
      // store bit in out buffer
      out_slot_id = i;
      ++record_count;
      return true;
    }
  }
   return false;
}

// insert page helper to write to slot found by AllocateSlot
bool DataPage::WriteSlot(const char *record, uint32_t slot_id) {
  return memcpy(&data[slot_id * record_size], record, record_size) != nullptr;
}

// insert a new record into a page
bool DataPage::Insert(const char *record, uint32_t &out_slot_id) {

  // first find slot then write it
  bool found = AllocateSlot(out_slot_id);
  if (!found) {
    return false;
  } else {
      return WriteSlot(record, out_slot_id);
  }

}


// read record to out buffer
bool DataPage::Read(RID rid, void *out_buf) {
  // check if slot is occupied
  if (!SlotOccupied(rid.GetSlotId())) {
    return false;
  }
  // copy mem to out buf
  uint32_t off = rid.GetSlotId() * record_size;
  memcpy(out_buf, &data[off], record_size);
  return true;
}

// delete a record
bool DataPage::Delete(RID rid) {
  // check if slot is occupied
  if (!SlotOccupied(rid.GetSlotId())) {
    return false;
  }
  //set bit array to empty
  SetBitArray(rid.GetSlotId(), false);
  LOG_IF(FATAL, SlotOccupied(rid.GetSlotId())) << "Error clearing bit array";
  --record_count;
  return true;
}

// update record
bool DataPage::Update(RID rid, const char *record) {
  // check if occupied
  if (!SlotOccupied(rid.GetSlotId())) {
    return false;
  }
  // write over the record
  uint32_t off = rid.GetSlotId() * record_size;
  memcpy(&data[off], record, record_size);
  return true;
}

// check if certain slot occupied
bool DataPage::SlotOccupied(uint16_t slot_id) {
  char &byte = data[PAGE_SIZE - sizeof(record_size) - sizeof(record_count) - slot_id / 8 - 1];
  uint32_t pos = slot_id % 8;
  return byte & (uint8_t{1} << pos);
}

// update a slot's bit value (occupied or unoccupied)
void DataPage::SetBitArray(uint32_t slot_id, bool value) {
  uint32_t idx = PAGE_SIZE - sizeof(record_size) - sizeof(record_count) - slot_id / 8 - 1;
  char &byte = data[idx];
  uint32_t pos = slot_id % 8;
  if (value) {
    LOG_IF(FATAL, byte & (uint8_t{1} << pos));
    byte |= (uint8_t{1} << pos);
  } else {
    LOG_IF(FATAL, !(byte & (uint8_t{1} << pos)));
    byte &= ~((uint8_t{1} << pos));
  }
}

// page capacity calc helper
uint16_t DataPage::GetCapacity(uint16_t record_size) {
  uint32_t bits_per_record = record_size * 8 + 1;
  uint16_t nrecs = (PAGE_SIZE - sizeof(record_size) - sizeof(record_count)) * 8 / bits_per_record;
  return nrecs;
}

}  // namespace dbms_kernal
