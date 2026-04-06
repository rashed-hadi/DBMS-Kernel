
#include "file.h"
#include "buffer_manager.h"
#include "page.h"

namespace yase {

File::File(std::string name, uint16_t record_size)
  : BaseFile(name),        // The main data file
    dir(name + ".dir"),    // The directory file
    record_size(record_size) {
// 1. Initialize the structure as needed; in particular the directory BaseFile should be named as
//    "name.dir".
// 2. The file's both BaseFiles should be registered using BufferManager::RegisterFile.

  // Register both files with buffer manager
  auto *bm = BufferManager::Get();
  bm->RegisterFile(this);
  bm->RegisterFile(&dir);
}

File::~File() {
  // Typically nothing special here
}

PageId File::AllocatePage() {
  // Notes:
  // 1 .Page access should be done through PinPage provided by the buffer pool, for example:
  //
  //      auto *bm = BufferManager::Get();
  //      Page *p = bm->PinPage(page_id);
  //      ... access page p ...
  //
  //    You should not directly use LoadPage/FlushPage interfaces to access data
  //    pages in the File class; all accesses must go through the buffer manager.
  //    Basically this means to follow the following steps:
  //
  // 2. The "Page" structure represents a "page frame" in the buffer pool and it 
  //    can contain either a data page (DataPage) or a directory page (DirectoryPage).
  //    See the definition of Page in buffer_manager.h for details. See also page.h 
  //    for definitions of DataPage and DirectoryPage.
  //
  // 3. A directory page just contains an array of directory entries, each of which
  //    records the information about a data page. The n-th entry would correspond
  //    to the n-th data page (i.e., page number n - 1). You can locate the directory
  //    entry for a particular page by dividing page size by the number of entries per
  //    directory page. Functions implemented in table.cc use a similar approach, you
  //    may adapt the approach used there.
  //
  // 4. To use the buffer manager, you need to use BufferManager::Get() to obtain the
  //    instance. See BufferManager class definition in buffermanager.h for details.
  //
  // 1. Try scavenging a previously deallocated page
  PageId pid = ScavengePage();
  if (pid.IsValid()) {
    // If found, initialize the DataPage
    auto *bm = BufferManager::Get();
    Page *page = bm->PinPage(pid);
    if (page) {
      DataPage *dp = page->GetDataPage();
      dp->record_size = record_size;
      dp->record_count = 0;
      page->SetDirty(true);
      bm->UnpinPage(page);
    }
    return pid;
  }

  // 2. Otherwise create a truly new page on disk
  PageId new_pid = BaseFile::CreatePage();
  if (!new_pid.IsValid()) {
    return PageId(); 
  }

  // 3. Pin & init the new data page
  auto *bm = BufferManager::Get();
  Page *p = bm->PinPage(new_pid);
  if (!p) {
    return PageId(); 
  }
  {
    DataPage *dp = p->GetDataPage();
    dp->record_size = record_size;
    dp->record_count = 0;
    p->SetDirty(true);
  }
  bm->UnpinPage(p);

  // 4. Update directory page entry
  uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = new_pid.GetPageNum() / entries_per_dir_page;

  // Ensure the directory file has enough pages
  while (dir_page_num >= dir.GetPageCount()) {
    dir.CreatePage();
  }

  // Pin the directory page
  PageId dir_pid(dir.GetId(), dir_page_num);
  Page *dir_page_frame = bm->PinPage(dir_pid);
  if (!dir_page_frame) {
    return PageId(); 
  }
  {
    DirectoryPage *dirp = dir_page_frame->GetDirPage();
    uint32_t idx = new_pid.GetPageNum() % entries_per_dir_page;

    dirp->entries[idx].created = true;
    dirp->entries[idx].allocated = true;
    dirp->entries[idx].free_slots = DataPage::GetCapacity(record_size);

    dir_page_frame->SetDirty(true);
  }
  bm->UnpinPage(dir_page_frame);

  return new_pid;
}

bool File::DeallocatePage(PageId data_pid) {
  // Mark the data page as deallocated in its corresponding directory page entry 

  if (!data_pid.IsValid() || data_pid.GetFileId() != GetId()) {
    return false;
  }
  auto *bm = BufferManager::Get();

  uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = data_pid.GetPageNum() / entries_per_dir_page;
  if (dir_page_num >= dir.GetPageCount()) {
    // Directory page not exist => no record of this page
    return false;
  }

  PageId dir_pid(dir.GetId(), dir_page_num);
  Page *dir_page_frame = bm->PinPage(dir_pid);
  if (!dir_page_frame) {
    return false;
  }
  {
    DirectoryPage *dirp = dir_page_frame->GetDirPage();
    uint32_t idx = data_pid.GetPageNum() % entries_per_dir_page;

    // If it's already not allocated, do nothing
    if (!dirp->entries[idx].allocated) {
      bm->UnpinPage(dir_page_frame);
      return false;
    }

    // Mark it as not allocated, but keep created=true so we can reuse
    dirp->entries[idx].allocated = false;
    dirp->entries[idx].created = true;
    // Reset free_slots if you want to treat it as a fully empty page
    dirp->entries[idx].free_slots = DataPage::GetCapacity(record_size);

    dir_page_frame->SetDirty(true);
  }
  bm->UnpinPage(dir_page_frame);

  return true;
}

bool File::PageExists(PageId pid) {
  // Pin the directory page corresponding to the specifid page (pid) and check whether the page is
  // in the "allocated" state.
  if (!pid.IsValid() || pid.GetFileId() == GetId()) {
    return false;
  }

  auto *bm = BufferManager::Get();
  uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
  uint32_t dir_page_num = pid.GetPageNum() / entries_per_dir_page;
  if (dir_page_num >= dir.GetPageCount()) {
    return false;
  }

  PageId dir_pid(dir.GetId(), dir_page_num);
  Page *dir_page_frame = bm->PinPage(dir_pid);
  if (!dir_page_frame) {
    return false;
  }
  bool allocated = false;
  {
    DirectoryPage *dirp = dir_page_frame->GetDirPage();
    uint32_t idx = pid.GetPageNum() % entries_per_dir_page;
    allocated = dirp->entries[idx].allocated;
  }
  bm->UnpinPage(dir_page_frame);
  return allocated;
}

PageId File::ScavengePage() {
  // Loop over all directory pages, and for each page, check if any entry represents a "created" but
  // not "allocatd" page. If so, allocate and initialize it. 
  //
  // Return the page ID of the allocated data page; an invalid page ID should be returned if no page
  // is scavenged.

  auto *bm = BufferManager::Get();
  uint32_t dir_page_count = dir.GetPageCount();

  // Loop over all directory pages
  for (uint32_t dpn = 0; dpn < dir_page_count; dpn++) {
    Page *dir_page_frame = bm->PinPage(PageId(dir.GetId(), dpn));
    if (!dir_page_frame) {
      continue;
    }
    DirectoryPage *dirp = dir_page_frame->GetDirPage();

    uint32_t entries_per_dir_page = PAGE_SIZE / sizeof(DirectoryPage::Entry);
    for (uint32_t e = 0; e < entries_per_dir_page; e++) {
      // "created = true" but "allocated = false" => scavenge
      if (dirp->entries[e].created && !dirp->entries[e].allocated) {
        dirp->entries[e].allocated = true;
        dirp->entries[e].free_slots = DataPage::GetCapacity(record_size);
        dir_page_frame->SetDirty(true);

        bm->UnpinPage(dir_page_frame);

        // Compute the data page number
        PageId reused_pid(GetId(), dpn * entries_per_dir_page + e);
        return reused_pid;
      }
    }
    bm->UnpinPage(dir_page_frame);
  }

  // Not found
  return PageId();
}

}  // namespace yase