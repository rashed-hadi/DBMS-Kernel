// DBMS Kernel
// Author - Rashed Hadi

#include "Storage/table.h"
#include "Storage/buffer_manager.h"
#include "../Log/log_manager.h"
#include <string>
#include <vector>

#include "../Lock/lock_manager.h"

namespace dbms_kernel {

// table creation is done by page allocation
Table::Table(std::string name, uint32_t record_size)
  : table_name(name), file(name, record_size), record_size(record_size) {
  // Allocate a new page for the table (system operation, no transaction)
  next_free_pid = file.AllocatePage(0);

}

// insert record into a table
RID Table::Insert(Transaction *tx, const char *record) {

  auto *bm = BufferManager::Get();

  LogManager *lm = LogManager::Get();
  LockManager *lock_m = LockManager::Get();

  PageId pid;

// retry loop allows for concurrency
// pid snapshots next_free_pid at the start of each attempt so we can
// detect if another thread advanced next_free_pid while we are working

retry:
  // get the current free page and pin
  pid = next_free_pid;
  Page *p = bm->PinPage(next_free_pid);
  if (!p) {
    return RID();
  }

  p->page_lock.lock();

  // try to reserve a slot on the data page
  DataPage *dp = p->GetDataPage();
  uint32_t slot = 0;
  if (!dp->AllocateSlot(slot)) {
    // page is full so we release and find a new free page
    p->page_lock.unlock();
    bm->UnpinPage(p);

    latch.lock();
    // we only advance next_free_pid if another thread has not already done it
    uint32_t nfp_fd = next_free_pid.GetFileId();
    uint32_t nfp_pn = next_free_pid.GetPageNum();
    uint32_t pid_fd = pid.GetFileId();
    uint32_t pid_pn = pid.GetPageNum();

    // if the page we tried with is still the next_free_pid
    // we allocate a new one
    if (nfp_fd == pid_fd && nfp_pn == pid_pn) {
      next_free_pid = file.AllocatePage(tx != nullptr ? tx->GetTimestamp() : 0);
    }
    latch.unlock();

    if (!next_free_pid.IsValid()) {
      // file is out of space
      return RID();
    }
    goto retry;
  }

  // slot reserved — build the new record's RID
  RID new_rid(pid, slot);

  // acquire an exclusive lock on the new record before anyone else can see it
  // no other transaction can name this RID yet, so this always grants right away
  if (lock_m != nullptr && tx != nullptr) {
    lock_m->AcquireLock(tx, new_rid, LockRequest::Mode::XL, false);
  }

  // log before writing data (WAL)
  if (lm != nullptr && tx != nullptr) {
    lm->LogInsert(tx->GetTimestamp(), new_rid, record, this->record_size);
  }

  // write data then mark dirty
  dp->WriteSlot(record, slot);
  p->SetDirty(true);
  p->page_lock.unlock();
  bm->UnpinPage(p);

  // update the dir entry to reflect one fewer free slot
  static uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = (next_free_pid.GetPageNum() / entries_per_dir_page);
  PageId dir_pid(file.GetDir()->GetId(), dir_page_num);
  p = bm->PinPage(dir_pid);
  if (!p) {
    return RID();
  }

  p->page_lock.lock();

  DirectoryPage *dirp = p->GetDirPage();

  uint32_t idx = next_free_pid.GetPageNum() % entries_per_dir_page;
  LOG_IF(FATAL, dirp->entries[idx].free_slots == 0);
  if (lm != nullptr && tx != nullptr) {
    lm->LogDirUpdate(tx->GetTimestamp(), dir_pid, idx,
                     dirp->entries[idx].free_slots,
                     dirp->entries[idx].allocated,
                     dirp->entries[idx].created,
                     dirp->entries[idx].free_slots - 1,
                     dirp->entries[idx].allocated,
                     dirp->entries[idx].created);
  }
  --dirp->entries[idx].free_slots;
  p->SetDirty(true);

  p->page_lock.unlock();
  bm->UnpinPage(p);
  return RID(next_free_pid, slot);
}

// read record into buffer
bool Table::Read(Transaction *tx, RID rid, void *out_buf) {
  // initial check
  if (!rid.IsValid()) {
    return false;
  }

  // acquire the record lock before touching storage, so isolation is
  // established even before we know whether the record currently exists
  LockManager *lock_m = LockManager::Get();
  if (lock_m != nullptr && tx != nullptr) {
    if (!lock_m->AcquireLock(tx, rid, LockRequest::Mode::SH, false)) {
      return false;
    }
  }

  if (!file.PageExists(rid)) {
    return false;
  }

  auto *bm = BufferManager::Get();

  // Pin the requested page
  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));
  if (!p) {
    return false;
  }

  p->page_lock.lock();

  // read unlock and unpin
  DataPage *dp = p->GetDataPage();
  bool success = dp->Read(rid, out_buf);

  p->page_lock.unlock();
  bm->UnpinPage(p);
  return success;
}

// delete a record
bool Table::Delete(Transaction *tx, RID rid) {
  // intial check
  if (!rid.IsValid()) {
    return false;
  }

  // acquire the record lock before pinning the page, so a possibly multi-second
  // wait-die wait does not tie up a scarce buffer frame while we wait
  LockManager *lock_m = LockManager::Get();
  if (lock_m != nullptr && tx != nullptr) {
    if (!lock_m->AcquireLock(tx, rid, LockRequest::Mode::XL, false)) {
      return false;
    }
  }

  auto *bm = BufferManager::Get();

  LogManager *lm = LogManager::Get();

  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));
  if (!p) {
    return false;
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();

  if (!dp->SlotOccupied(rid.GetSlotId())) {
    p->page_lock.unlock();
    bm->UnpinPage(p);
    return false;
  }

  // log before modifying (WAL)
  if (lm != nullptr && tx != nullptr) {
    std::vector<char> before_buf(record_size);
    dp->Read(rid, before_buf.data());
    lm->LogDelete(tx->GetTimestamp(), rid, before_buf.data(), record_size);
  }

  bool success = dp->Delete(rid);
  if (success) {
    p->SetDirty(true);
  }

  p->page_lock.unlock();
  bm->UnpinPage(p);

  if (success) {
    // Mark the dellocation in directory page
    // increment free slots in the page
    uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
    uint32_t dir_page_num = rid.GetPageNum() / entries_per_dir_page;
    PageId dir_pid(file.GetDir()->GetId(), dir_page_num);
    p = bm->PinPage(dir_pid);
    if (!p) {
      return false;
    }

    p->page_lock.lock();

    DirectoryPage *dirp = p->GetDirPage();

    uint32_t idx = rid.GetPageNum() % entries_per_dir_page;
    if (lm != nullptr && tx != nullptr) {
      lm->LogDirUpdate(tx->GetTimestamp(), dir_pid, idx,
                       dirp->entries[idx].free_slots,
                       dirp->entries[idx].allocated,
                       dirp->entries[idx].created,
                       dirp->entries[idx].free_slots + 1,
                       dirp->entries[idx].allocated,
                       dirp->entries[idx].created);
    }
    ++dirp->entries[idx].free_slots;
    p->SetDirty(true);

    p->page_lock.unlock();
    bm->UnpinPage(p);
  }

  return success;
}

// update a record
bool Table::Update(Transaction *tx, RID rid, const char *record) {
  // initial check
  if (!rid.IsValid()) {
    return false;
  }

  // acquire the record lock before pinning the page, so a possibly multi-second
  // wait-die wait does not tie up a scarce buffer frame while we wait
  LockManager *lock_m = LockManager::Get();
  if (lock_m != nullptr && tx != nullptr) {
    if (!lock_m->AcquireLock(tx, rid, LockRequest::Mode::XL, false)) {
      return false;
    }
  }

  auto *bm = BufferManager::Get();
  LogManager *lm = LogManager::Get();

  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));

  if (!p) {
    return false;
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();

  if (!dp->SlotOccupied(rid.GetSlotId())) {
    p->page_lock.unlock();
    bm->UnpinPage(p);
    return false;
  }

  // log before modifying (WAL)
  if (lm != nullptr && tx != nullptr) {
    std::vector<char> before_buf(record_size);
    dp->Read(rid, before_buf.data());
    lm->LogUpdate(tx->GetTimestamp(), rid, before_buf.data(), record, this->record_size);
  }

  bool success = dp->Update(rid, record);
  if (success) {
    p->SetDirty(true);
  }

  p->page_lock.unlock();
  bm->UnpinPage(p);
  return success;
}
}  // namespace dbms_kernel
