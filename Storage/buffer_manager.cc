// DBMP - Database Management System
// Author - Rashed Hadi

#include "Storage/buffer_manager.h"
#include <mutex>
#include "../Log/log_manager.h"

namespace dbms_kernal {

BufferManager *BufferManager::instance = nullptr;

// Initialize a new buffer manager
BufferManager::BufferManager(uint32_t page_count) {

  //make sure page count is valid
  if (page_count <= 0) {
    LOG(ERROR) << "Page Count In Constructor Invalid";
    return;
  }

  // Allocate and initialize memory for page frames
  // 1. Initialize the page_count member variable
  this->page_count = page_count;

  // 2. Allocate and initialize the desired amount of memory (specified by page_count)
  //    and store the address in member variable page_frames
  this->page_frames = new Page[page_count]();
  if (!this->page_frames) {
    LOG(FATAL) << "Mem For Page Frames Not Allocated";
  }

  // 3. Clear the allocated memory to 0 iterate over the page frames and clear the data
  for (uint32_t i = 0; i < (page_count); i++) {
    Page *iterator = &this->page_frames[i];
    memset(iterator->page_data, 0, PAGE_SIZE);
  }
}

BufferManager::~BufferManager() {

  BaseFile* baseFile = nullptr;

  LogManager* lm = LogManager::Get();

  // flush the lm before pages for WAL
  if (lm != nullptr) {
    lm->Flush();
  }

  // Flush all dirty pages and free page frames
  for (uint32_t i = 0; i < this->page_count; i++) {

    //creat a temp pointer to iterate pages
    Page *temp = &page_frames[i];

    PageId temp_id = temp->GetPageId();
    //check if pageid is valid
    if (!temp_id.IsValid()) {
      continue;
    }

    //if its dirty call flush on the page
    if (temp->IsDirty()) {
      int fd = temp_id.GetFileId();
      auto it = file_map.find(fd);
      if (it != file_map.end()) {
        baseFile = it->second;
      } else {
        continue;
      }
      if (!baseFile->FlushPage(temp->GetPageId(), temp->page_data)) {
        LOG(FATAL) << "FlushPage Failed in Destructor";
      }
    }
  }

  //free all the mem for page_frames
  delete [] page_frames;
}

Page* BufferManager::PinPage(PageId page_id) {
  // Pin a page in the buffer pool:
  //   If the page already exists in the buffer pool, return it.
  //   Otherwise, setup a new PageID - page frame mapping and load the page from storage.
  // Notes:
  // 1. Before returning, make sure increment the page's pin_count and record page_id in Page.
  // 2. The pinned page should not appear in the LRU queue.
  // 3. If there is any error, return nullptr.

  buffer_lock.lock();

  //check if valid
  if (!page_id.IsValid()) {
    buffer_lock.unlock();
    return nullptr;
  }

  LogManager *lm = LogManager::Get();

  //check if allready mapped
  if (page_map.find(page_id) != page_map.end()) {
    //page already exists
    Page* page = page_map.at(page_id);
    //first we need to check if page is in lru queue to remove it
    auto it = std::find(lru_queue.begin(), lru_queue.end(), page);
    if (it != lru_queue.end()) {
        // If the page is found in the queue, remove it
        lru_queue.erase(it);
    }

    //increment pin count
    page->IncPinCount();
    //record page id
    page->page_id = page_id;

    buffer_lock.unlock();

    //return page
    return page;
  }

  //if we reached here it means the page is not mapped, so we need to map it

  //first we need to check if there is an empty frame
  bool found = false;
  int index = 0;
  for (uint32_t i = 0; i < this->page_count; i++) {
    if (!page_frames[i].page_id.IsValid()) {
      index = i;
      found = true;
      break;
    }
  }

  // if we did not find an empty page we evict
  if (!found) {
    if (!lru_queue.empty()) {
      //get front of LRU
      Page *victim = lru_queue.front();
      lru_queue.pop_front();

      //removing page from map
      page_map.erase(victim->page_id);

      PageId temp_id = victim->GetPageId();
      BaseFile *baseFile1;
      int fd = temp_id.GetFileId();
      auto it = file_map.find(fd);
      if (it != file_map.end()) {
          baseFile1 = it->second;
      } else {
          buffer_lock.unlock();
          return nullptr;
      }

      if (victim->IsDirty()) {
        //flush the log manager
        if (lm != nullptr) {
          if (!lm->Flush()) {
            buffer_lock.unlock();
            return nullptr;
          }
        }

        //if page is dirty we need to write it back to disk before evicting
        if (!baseFile1->FlushPage(victim->GetPageId(), victim->page_data)) {
          buffer_lock.unlock();
          return nullptr;
        }

        victim->SetDirty(false);
      }

      //now that victim is empty
      int fd_new = page_id.GetFileId();
      BaseFile *baseFile2;
      auto it2 = file_map.find(fd_new);
      if (it2 != file_map.end()) {
          baseFile2 = it2->second;
      } else {
        buffer_lock.unlock();
        return nullptr;
      }

      //ensure there are enough pages
      while (baseFile2->GetPageCount() <= page_id.GetPageNum()) {
        baseFile2->CreatePage();
      }

      //set free frame's page id
      victim->page_id = page_id;

      //load page into page frame
      if (!baseFile2->LoadPage(page_id, victim->page_data)) {
        buffer_lock.unlock();
        return nullptr;
      }

      //set pin count to 1
      victim->IncPinCount();

      //create mapping
      page_map.insert({page_id, victim});

      buffer_lock.unlock();

      return victim;
    } else {
      //if we reach here, this means there is no free space and all pages pinned
      //meaning the buffer manager is exhausted
      buffer_lock.unlock();
      return nullptr;
    }
  }

  //now we have a place to add the page through eviction or empty space
  int fd = page_id.GetFileId();
  auto it = file_map.find(fd);
  BaseFile *baseFile;
  if (it != file_map.end()) {
    baseFile = it->second;
  } else {
    buffer_lock.unlock();
    return nullptr;
  }

  //ensure there are enough pages
  while (baseFile->GetPageCount() <= page_id.GetPageNum()) {
    baseFile->CreatePage();
  }

  //load page into page frame
  if (!baseFile->LoadPage(page_id, &page_frames[index].page_data)) {
    buffer_lock.unlock();
    return nullptr;
  }

  //set free frame's page id
  page_frames[index].page_id = page_id;

  //inc pin count
  page_frames[index].IncPinCount();

  //create mapping
  page_map.insert({page_id, &page_frames[index]});

  buffer_lock.unlock();

  return &page_frames[index];

}

void BufferManager::UnpinPage(Page *page) {
  // 1. Unpin the provided page by decrementing the pin count. The page should stay in the buffer
  //    pool until another operation evicts it later.
  // 2. The page should be added to the LRU queue when its pin count becomes 0.

  buffer_lock.lock();

  //check if valid
  if (page == nullptr || !page->page_id.IsValid()) {
    buffer_lock.unlock();
    return;
  }

  // check if already in LRU queue, the pin count already 0
  if (page->GetPinCount() == 0) {
    buffer_lock.unlock();
    return;
  }

  //decrement pin count
  page->DecPinCount();

  //check if reached 0 to add to eviction queue
  if (page->GetPinCount() == 0) {
    lru_queue.push_back(page);
  }
  buffer_lock.unlock();
}

void BufferManager::RegisterFile(BaseFile *bf) {
  // Setup a mapping from [bf]'s file ID to [bf]

  //check validity
  if (bf == nullptr || bf->GetFd() < 0) {
    return;
  }

  std::lock_guard<std::mutex> lock(buffer_lock);
  //add to file map
  file_map.insert({bf->GetId(), bf});
}

void BufferManager::FlushAllDirtyPages() {

  BaseFile* baseFile = nullptr;
  LogManager* lm = LogManager::Get();

  if (lm != nullptr) {
    lm->Flush();
  }

  // Flush all dirty pages and free page frames
  for (uint32_t i = 0; i < this->page_count; i++) {

    //creat a temp pointer to iterate pages
    Page *temp = &page_frames[i];

    PageId temp_id = temp->GetPageId();
    //check if pageid is valid
    if (!temp_id.IsValid()) {
      continue;
    }

    //if its dirty call flush on the page
    if (temp->IsDirty()) {
      int fd = temp_id.GetFileId();
      auto it = file_map.find(fd);
      if (it != file_map.end()) {
        baseFile = it->second;
      } else {
        continue;
      }
      if (!baseFile->FlushPage(temp->GetPageId(), temp->page_data)) {
        LOG(FATAL) << "Flushpage failed in FlushAllDirtyPages";
      }
      temp->SetDirty(false);
    }
    }
}
}  // namespace dbms_kernal
