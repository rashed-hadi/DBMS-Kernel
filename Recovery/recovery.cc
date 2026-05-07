// DBMS - Database Management System
// Author - Rashed Hadi

#include "Recovery/recovery.h"
#include "Log/log_manager.h"
#include "Storage/buffer_manager.h"
#include "Storage/page.h"
#include <vector>

namespace dbms_kernel {

RecoveryManager *RecoveryManager::instance = nullptr;

RecoveryManager::RecoveryManager() {}

RecoveryManager::~RecoveryManager() {}

// fill out transaction map by reading old log
void RecoveryManager::Analyze() {

  LogManager *lm = LogManager::Get();

  uint64_t offset = 0;
  uint64_t next_offset = 0;

  // TID 0 is used by system operations (e.g. Table constructor's AllocatePage).
  // There is never a Commit/End for TID 0, so treat it as permanently Ended so
  // that undo does not roll back the initial page allocation.
  tx_table[0] = Ended;

  // loop over records adding to the tx map
  LogRecord *curr_record = lm->ReadRecord(offset, &next_offset);
  while (curr_record != nullptr) {
    // get the type and tid
    LogRecord::Type curr_type = curr_record->type;
    uint64_t curr_tid = curr_record->tid;

    // if not in map, insert as InFlight
    if (tx_table.count(curr_tid) == 0) {
      tx_table[curr_tid] = InFlight;
    }

    // if a commit record update map
    if (curr_type == LogRecord::Commit) {
      tx_table[curr_tid] = Commited;
    }

    // if a end record update map
    if (curr_type == LogRecord::End) {
      tx_table[curr_tid] = Ended;
    }

    // free the heap-allocated record before moving to next
    delete[] curr_record;

    // get next record
    curr_record = lm->ReadRecord(next_offset, &next_offset);
  }
}

void RecoveryManager::Redo() {

  LogManager *lm = LogManager::Get();
  BufferManager *bm = BufferManager::Get();

  uint64_t offset = 0;
  uint64_t next_offset = 0;

  // loop over records adding to the tx map
  LogRecord *curr_record = lm->ReadRecord(offset, &next_offset);
  while (curr_record != nullptr) {
    // get the type and tid
    LogRecord::Type curr_type = curr_record->type;
    uint64_t curr_tid = curr_record->tid;

    // if inflight skip
    if (tx_table[curr_tid] == InFlight) {
      delete[] curr_record;
      curr_record = lm->ReadRecord(next_offset, &next_offset);
      continue;
    }

    // if commit/abort/end
    if (curr_type == LogRecord::Commit || curr_type == LogRecord::Abort ||
        curr_type == LogRecord::End) {
      delete[] curr_record;
      curr_record = lm->ReadRecord(next_offset, &next_offset);
      continue;
    }

    // handle DirUpdate
    if (curr_type == LogRecord::DirUpdate) {
      // pin
      PageId pid;
      pid.value = curr_record->rid;
      Page *p = bm->PinPage(pid);

      // get dirpage
      DirectoryPage *dirp = p->GetDirPage();
      LogManager::DirUpdatePayload *dir_payload =
          (LogManager::DirUpdatePayload *) curr_record->payload;

      //redo to after image
      DirectoryPage::Entry &e = dirp->entries[dir_payload->entry_idx];
      e.free_slots = dir_payload->new_free_slots;
      e.allocated  = dir_payload->new_allocated;
      e.created    = dir_payload->new_created;

      // set dirty and unpin
      p->SetDirty(true);
      bm->UnpinPage(p);
    } else {
      // pin
      RID rid;
      rid.value = curr_record->rid;
      PageId pid = rid;
      Page *p = bm->PinPage(pid);

      // get data page
      DataPage *dp = p->GetDataPage();

      // if insert redo insert
      if (curr_type == LogRecord::Insert) {
        if (dp->record_size == 0) dp->record_size = curr_record->payload_size;
        dp->WriteSlot(curr_record->payload, rid.GetSlotId());
        if (!dp->SlotOccupied(rid.GetSlotId())) {
          dp->SetBitArray(rid.GetSlotId(), true);
          dp->record_count++;
        }
        p->SetDirty(true);
      }

      // if update redo update
      if (curr_type == LogRecord::Update) {
        uint32_t rec_size = curr_record->payload_size / 2;
        dp->Update(rid, curr_record->payload + rec_size);
        p->SetDirty(true);
      }

      // if delete redo delete
      if (curr_type == LogRecord::Delete) {
        dp->Delete(rid);
        p->SetDirty(true);
      }
      // unpin
      bm->UnpinPage(p);
    }

    // advance to next rec
    delete[] curr_record;
    curr_record = lm->ReadRecord(next_offset, &next_offset);
  }
}

void RecoveryManager::Undo() {

  LogManager *lm = LogManager::Get();
  BufferManager *bm = BufferManager::Get();

  std::vector<uint64_t> offsets;
  uint64_t offset = 0;
  uint64_t next_offset = 0;

  // forward scan to collect all offsets to allow for reverse scan
  LogRecord *curr_record = lm->ReadRecord(offset, &next_offset);
  while (curr_record != nullptr) {
    offsets.push_back(offset);
    delete[] curr_record;
    offset = next_offset;
    curr_record = lm->ReadRecord(offset, &next_offset);
  }

  // iterate offsets in reverse to undo newest operations first
  for (int i = offsets.size() - 1; i >= 0; i--) {
    curr_record = lm->ReadRecord(offsets[i], &next_offset);

    LogRecord::Type curr_type = curr_record->type;
    uint64_t curr_tid = curr_record->tid;

    // skip if not inflight
    if (tx_table[curr_tid] != InFlight) {
      delete[] curr_record;
      continue;
    }

    // skip if commit/abort/end
    if (curr_type == LogRecord::Commit || curr_type == LogRecord::Abort ||
        curr_type == LogRecord::End) {
      delete[] curr_record;
      continue;
    }

    // handle DirUpdate
    if (curr_type == LogRecord::DirUpdate) {
      // pin
      PageId pid;
      pid.value = curr_record->rid;
      Page *p = bm->PinPage(pid);

      // get dirpage
      DirectoryPage *dirp = p->GetDirPage();
      LogManager::DirUpdatePayload *dir_payload =
          (LogManager::DirUpdatePayload *) curr_record->payload;

      // undo to before image
      DirectoryPage::Entry &e = dirp->entries[dir_payload->entry_idx];
      e.free_slots = dir_payload->old_free_slots;
      e.allocated  = dir_payload->old_allocated;
      e.created    = dir_payload->old_created;

      // set dirty and unpin
      p->SetDirty(true);
      bm->UnpinPage(p);
    } else {
      // pin the page
      RID rid;
      rid.value = curr_record->rid;
      PageId pid = rid;
      Page *p = bm->PinPage(pid);

      // get data page
      DataPage *dp = p->GetDataPage();

      // if insert undo by deleting
      if (curr_type == LogRecord::Insert) {
        dp->Delete(rid);
        p->SetDirty(true);
      }

      // if update undo by writing before-image
      if (curr_type == LogRecord::Update) {
        dp->WriteSlot(curr_record->payload, rid.GetSlotId());
        p->SetDirty(true);
      }

      // if delete undo by writing the before-image back
      if (curr_type == LogRecord::Delete) {
        if (dp->record_size == 0) dp->record_size = curr_record->payload_size;
        dp->WriteSlot(curr_record->payload, rid.GetSlotId());
        if (!dp->SlotOccupied(rid.GetSlotId())) {
          dp->SetBitArray(rid.GetSlotId(), true);
          dp->record_count++;
        }
        p->SetDirty(true);
      }

      // unpin
      bm->UnpinPage(p);
    }

    delete[] curr_record;
  }

  // write abort and end records for all in-flight transactions
  for (auto &entry : tx_table) {
    if (entry.second == InFlight) {
      lm->LogAbort(entry.first);
      lm->LogEnd(entry.first);
    }
  }
}

}  // namespace dbms_kernel
