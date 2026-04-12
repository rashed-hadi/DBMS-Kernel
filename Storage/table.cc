// YASE - Yet Another Storage Engline
// Author - Rashed Hadi

#include "table.h"
#include "buffer_manager.h"
#include "../Log/log_manager.h"
#include <string>
#include "../Lock/lock_manager.h"

namespace yase {

Table::Table(std::string name, uint32_t record_size)
  : table_name(name), file(name, record_size), record_size(record_size) {
  // Allocate a new page for the table
  next_free_pid = file.AllocatePage();
}

RID Table::Insert(const char *record) {
  // Obtain buffer manager instance
  auto *bm = BufferManager::Get();

  LogManager *lm = LogManager::Get();

  // read into pid
  PageId pid;

retry:

  pid = next_free_pid;
  Page *p = bm->PinPage(next_free_pid);
  if (!p) {
    // Page pin failed
    return RID();
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();
  uint32_t slot = 0;
  if (!dp->Insert(record, slot)) {
    p->page_lock.unlock();
    bm->UnpinPage(p);

    latch.lock();
    // Check if still the same
    uint32_t nfp_fd = next_free_pid.GetFileId();
    uint32_t nfp_pn = next_free_pid.GetPageNum();
    uint32_t pid_fd = pid.GetFileId();
    uint32_t pid_pn = pid.GetPageNum();

    if (nfp_fd == pid_fd && nfp_pn == pid_pn) {
      next_free_pid = file.AllocatePage();
    }
    latch.unlock();


    if (!next_free_pid.IsValid()) {
      // Probably no space - return invalid RID
      return RID();
    }
    goto retry;
  }

  p->SetDirty(true);
  p->page_lock.unlock();
  if (lm != nullptr) {
    lm->LogInsert(RID(next_free_pid, slot), record, this->record_size);
  }
  bm->UnpinPage(p);

  // Mark the slot allocation in directory page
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
  --dirp->entries[idx].free_slots;
  p->SetDirty(true);

  p->page_lock.unlock();
  bm->UnpinPage(p);
  return RID(next_free_pid, slot);
}

bool Table::Read(RID rid, void *out_buf) {
  if (!rid.IsValid() || !file.PageExists(rid)) {
    return false;
  }

  auto *bm = BufferManager::Get();

  // Pin the requested page
  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));
  if (!p) {
    return false;
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();
  bool success = dp->Read(rid, out_buf);

  p->page_lock.unlock();
  bm->UnpinPage(p);
  return success;
}

bool Table::Delete(RID rid) {
  if (!rid.IsValid()) {
    return false;
  }

  auto *bm = BufferManager::Get();

  LogManager *lm = LogManager::Get();

  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));
  if (!p) {
    return false;
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();
  bool success = dp->Delete(rid);
  if (success) {
    p->SetDirty(true);
  }

  p->page_lock.unlock();
  if (lm != nullptr){
    lm->LogDelete(rid);
  }
  bm->UnpinPage(p);

  if (success) {
    // Mark the dellocation in directory page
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
    ++dirp->entries[idx].free_slots;
    p->SetDirty(true);

    p->page_lock.unlock();
    bm->UnpinPage(p);
  }

  return success;
}

bool Table::Update(RID rid, const char *record) {
  if (!rid.IsValid()) {
    return false;
  }
  auto *bm = BufferManager::Get();
  LogManager *lm = LogManager::Get();
  
  Page *p = bm->PinPage(PageId(rid.GetFileId(), rid.GetPageNum()));

  if (!p) {
    return false;
  }

  p->page_lock.lock();

  DataPage *dp = p->GetDataPage();
  bool success = dp->Update(rid, record);
  if (success) {
    p->SetDirty(true);
  }

  p->page_lock.unlock();
  if(lm != nullptr){
    lm->LogUpdate(rid, record, this->record_size);
  }
  bm->UnpinPage(p);
  return success;
}
}  // namespace yase
