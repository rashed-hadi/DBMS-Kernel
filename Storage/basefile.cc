// DBMS - Database Management System
// Author - Rashed Hadi

#include <fcntl.h>
#include "Storage/basefile.h"
#include <unistd.h>
#include <mutex>

namespace dbms_kernal {

BaseFile::BaseFile(std::string name) {
  // check for empty input
  if (name.empty()) {
    LOG(FATAL) << "File name cannot be empty.";
  }

  // open a new file with read write status and store in id
  this->id = open(name.c_str(), O_RDWR | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);

  //initialize page count to 0
  page_count.store(0, std::memory_order_relaxed);

  //handle error
  LOG_IF(FATAL, this->id < 0) << "Open Failed For File: " << name;
}

BaseFile::~BaseFile() {
  //lock file
  file_lock.lock();

  //use fsync to sync the file
  if (fsync(id) < 0) {
    //unlock and abort on error
    file_lock.unlock();
    LOG(FATAL) << "Fsync Failed in Destructor, id: " << id
               << ", errno: " << errno << " (" << strerror(errno) << ")";
  }

  //close the file
  if (close(id) < 0) {
    //unlock and abort on error
    file_lock.unlock();
    LOG(FATAL) << "Close Failed";
  }

  //unlock file
  file_lock.unlock();
}

bool BaseFile::FlushPage(PageId pid, void *page) {
  //check if pid is valid
  if (!pid.IsValid()) {
    return false;
  }

  // null page check
  if (!page) {
    return false;
  }

  //lock file
  file_lock.lock();

  //extract page num from pid
  uint32_t page_num = pid.GetPageNum();
  //calculate offset
  uint32_t w_offset = page_num * PAGE_SIZE;
  //read page into buffer

  ssize_t bytes_written = pwrite(pid.GetFileId(), page, PAGE_SIZE, w_offset);
  //pwrite check
  if (bytes_written != PAGE_SIZE) {
    //unlock and return false on failure
    file_lock.unlock();
    return false;
  }

  //use fsync to force page to storage
  if (fsync(pid.GetFileId()) < 0) {
    //unlock file and return false on failure
    file_lock.unlock();
    return false;
  }

  //unlock file
  file_lock.unlock();

  //return true if no errors
  return true;
}

bool BaseFile::LoadPage(PageId pid, void *out_buf) {
  //check if pid is valid
  if (!pid.IsValid()) {
    return false;
  }

  // out buf null check
  if (!out_buf) {
    return false;
  }

  //lock file
  file_lock.lock();

  //extract page num from pid
  uint32_t page_num = pid.GetPageNum();
  //calculate offset
  uint32_t r_offset = page_num * PAGE_SIZE;

  //read page into buffer
  ssize_t bytes_read = pread(pid.GetFileId(), out_buf, PAGE_SIZE, r_offset);
  //pread check
  if (bytes_read != PAGE_SIZE) {
    //unlock file and return false on failure
    file_lock.unlock();
    return false;
  }

  //unlock file
  file_lock.unlock();

  //return true if no errors
  return true;
}

PageId BaseFile::CreatePage() {
  //lock file
  file_lock.lock();

  PageId pid;

  //increment and grab page count
  uint32_t new_pnum = page_count.fetch_add(1, std::memory_order_relaxed);

  //create new pid
  pid = PageId(id, new_pnum);

  //create new zeroed out buffer
  char page_buffer[PAGE_SIZE] = {0};

  //unlock file
  file_lock.unlock();

  //append to end of file using FlushPage
  if (!FlushPage(pid, page_buffer)) {
    //return invalid pid on failure
    return PageId();
  }

  //on success return new pid
  return pid;

}
}  // namespace dbms_kernal
