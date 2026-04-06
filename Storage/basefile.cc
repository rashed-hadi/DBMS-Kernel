#include <fcntl.h>
#include "basefile.h"
#include <unistd.h>
#include <mutex>

namespace yase {

BaseFile::BaseFile(std::string name) {
  // TODO: Your implementationize_t pread(int fd, void *buf, size_t count, off_t offset);

  if (name.empty()) {
    LOG(FATAL) << "File name cannot be empty.";
  }
  // open a new file with read write status
  //store in id
  this->id = open(name.c_str(), O_RDWR | O_CREAT | O_TRUNC, S_IRUSR | S_IWUSR);
  //initialize page count to 0
  page_count.store(0, std::memory_order_relaxed);
  
  //handle error
  LOG_IF(FATAL, this->id < 0) << "Open Failed For File: " << name;
}

BaseFile::~BaseFile() {
  // TODO: Your implementation
  
  //lock file
  file_lock.lock();

  //use fsync to sync the file
  if (fsync(id) < 0){
    //abort on error
    //unlock file
    file_lock.unlock();
    LOG(FATAL) << "Fsync Failed in Destructor, id: " << id 
               << ", errno: " << errno << " (" << strerror(errno) << ")";
  }

  //close the file
  if (close(id) < 0){
    //abort on error
    //unlock file
    file_lock.unlock();
    LOG(FATAL) << "Close Failed";
  }

  //unlock file
  file_lock.unlock();

}

bool BaseFile::FlushPage(PageId pid, void *page) {
  // TODO: Your implementation

   //check if pid is valid
  if(!pid.IsValid()){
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

  if (bytes_written != PAGE_SIZE){
    //if failed return false
    //unlock file
    file_lock.unlock();
    return false;
  }

  //use fsync to force page to storage
  if (fsync(pid.GetFileId()) < 0){
    //if failed return false
    //unlock file
    file_lock.unlock();
    return false;
  }

  //unlock file
  file_lock.unlock();

  //return true if no errors
  return true;
}

bool BaseFile::LoadPage(PageId pid, void *out_buf) {
  // TODO: Your implementation

  //check if pid is valid
  if(!pid.IsValid()){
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

  if (bytes_read != PAGE_SIZE){

    //if failed return false
    //unlock file
    file_lock.unlock();
    return false;
  }

  //unlock file
  file_lock.unlock();

  //return true if no errors
  return true;
}

PageId BaseFile::CreatePage() {
  // TODO: Your implementation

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
  if(!FlushPage(pid, page_buffer)){
    //return invalid pid on failure
    return PageId();
  }

  //on success return new pid
  return pid;
}

}  // namespace yase
