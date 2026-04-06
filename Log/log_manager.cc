
#include <fcntl.h>
#include <unistd.h>
#include "log_manager.h"

namespace yase {

LogManager *LogManager::instance = nullptr;

LogManager::LogManager(const char *log_filename, uint32_t logbuf_mb) {
  // TODO: Your implementation.
  //create a log file from params, if fil exists, truncate it
  fd = open(log_filename, O_CREAT | O_TRUNC | O_RDWR, 0644);
  if (fd < 0) {
    LOG(FATAL) << "Failed to open log file";
  }

  //allocate log buffer according to param, size givien in mb
  logbuf_size = logbuf_mb * 1024 * 1024;
  logbuf = new char[logbuf_size];
  //initialize durable, current LSN, and log buffer offset and other vairables
  logbuf_offset = 0;
  durable_lsn = 0;
  current_lsn = 0; 
};

LogManager::~LogManager() {
  // TODO: Your implementation.
  //flush buffer and any dynamically allocated mem be freed
  LOG(ERROR) << "destrucot started";
  this->Flush();
  close(fd);
  delete[] logbuf;
  LOG(ERROR) << "destructor done";
}

bool LogManager::LogInsert(RID rid, const char *record, uint32_t length) {
  // TODO: Your implementation.
  //check if record is too big and return false
  //if not enough sapce in buffer, flush it an retry
  //when record added to buffer, the LSN should be adjusted accordingly

  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  //check if record is too big
  uint32_t total_size = sizeof(LogRecord) + length + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false; 
  }

  //check if there is enough space in buffer
  if (logbuf_offset + total_size > logbuf_size) {
    
    log_latch.unlock();
    if (!Flush()){
      return false; 
    }
    //retry with flushed buffer
    return LogInsert(rid, record, length);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  // LogRecord *record_header= (LogRecord *)record_location;
  // record_header->id = rid.value;
  // record_header->type = LogRecord::Insert;
  // record_header->payload_size = length;
  LogRecord *record_header = new (record_location) LogRecord(rid.value, LogRecord::Insert, length);


  if (memcpy(record_header->payload, record, length) == nullptr){
    LOG(ERROR) << "memcopy failed in log inser";
    log_latch.unlock();
    return false;
  }

  //write the LSN
  *(LSN *)(record_header->payload + length) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogUpdate(RID rid, const char *record, uint32_t length) {
  // TODO: Your implementation.
  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  //check if record is too big
  uint32_t total_size = sizeof(LogRecord) + length + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false; 
  }

  //check if there is enough space in buffer
  if (logbuf_offset + total_size > logbuf_size) {
    
    log_latch.unlock();
    if (!Flush()){
      return false; 
    }
    //retry with flushed buffer
    return LogUpdate(rid, record, length);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  LogRecord *record_header= new (record_location) LogRecord(rid.value, LogRecord::Update, length);
  // record_header->id = rid.value;
  // record_header->type = LogRecord::Update;
  // record_header->payload_size = length;

  if (memcpy(record_header->payload, record, length) == nullptr){
    LOG(ERROR) << "memcopy failed in log inser";
    log_latch.unlock();
    return false;
  }

  //write the LSN
  *(LSN *)(record_header->payload + length) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;

}

bool LogManager::LogDelete(RID rid) {
  // TODO: Your implementation.
  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  //check if record is too big
  uint32_t total_size = sizeof(LogRecord) + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false; 
  }

  //check if there is enough space in buffer
  if (logbuf_offset + total_size > logbuf_size) {
    
    log_latch.unlock();
    if (!Flush()){
      return false; 
    }
    //retry with flushed buffer
    return LogDelete(rid);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  LogRecord *record_header= new (record_location) LogRecord(rid.value, LogRecord::Delete, 0);
  // record_header->id = rid.value;
  // record_header->type = LogRecord::Delete;
  // record_header->payload_size = 0;

  //write the LSN
  *(LSN *)(record_header->payload) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogCommit(uint64_t tid) {
  // TODO: Your implementation.
  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  //check if record is too big
  uint32_t total_size = sizeof(LogRecord) + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false; 
  }

  //check if there is enough space in buffer
  if (logbuf_offset + total_size > logbuf_size) {
    
    log_latch.unlock();
    if (!Flush()){
      return false; 
    }
    //retry with flushed buffer
    return LogCommit(tid);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  LogRecord *record_header= new (record_location) LogRecord(tid, LogRecord::Commit, 0); // or Abort, End
  // record_header->id = tid;
  // record_header->type = LogRecord::Commit;
  // record_header->payload_size = 0;

  //write the LSN
  *(LSN *)(record_header->payload) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogAbort(uint64_t tid) {
  // TODO: Your implementation.
   //get latch
   std::unique_lock<std::mutex> log_latch(logbuf_latch);

   //check if record is too big
   uint32_t total_size = sizeof(LogRecord) + sizeof(LSN);
   if (total_size > logbuf_size) {
     log_latch.unlock();
     return false; 
   }
 
   //check if there is enough space in buffer
   if (logbuf_offset + total_size > logbuf_size) {
     
     log_latch.unlock();
     if (!Flush()){
       return false; 
     }
     //retry with flushed buffer
     return LogAbort(tid);
   }
 
   //write the info to the buffer
   char *record_location = logbuf + logbuf_offset;
 
   LogRecord *record_header= new (record_location) LogRecord(tid, LogRecord::Abort, 0);
  //  record_header->id = tid;
  //  record_header->type = LogRecord::Abort;
  //  record_header->payload_size = 0;
 
   //write the LSN
   *(LSN *)(record_header->payload) = current_lsn;
 
   //update log buffer info
   logbuf_offset += total_size;
   current_lsn += total_size;
 
   log_latch.unlock();
   return true;
}

bool LogManager::LogEnd(uint64_t tid) {
  // TODO: Your implementation.
   //get latch
   std::unique_lock<std::mutex> log_latch(logbuf_latch);

   //check if record is too big
   uint32_t total_size = sizeof(LogRecord) + sizeof(LSN);
   if (total_size > logbuf_size) {
     log_latch.unlock();
     return false; 
   }
 
   //check if there is enough space in buffer
   if (logbuf_offset + total_size > logbuf_size) {
     
     log_latch.unlock();
     if (!Flush()){
       return false; 
     }
     //retry with flushed buffer
     return LogEnd(tid);
   }
 
   //write the info to the buffer
   char *record_location = logbuf + logbuf_offset;
 
   LogRecord *record_header= new (record_location) LogRecord(tid, LogRecord::End, 0);
  //  record_header->id = tid;
  //  record_header->type = LogRecord::End;
  //  record_header->payload_size = 0;
 
   //write the LSN
   *(LSN *)(record_header->payload) = current_lsn;
 
   //update log buffer info
   logbuf_offset += total_size;
   current_lsn += total_size;
 
   log_latch.unlock();
   return true;
}

bool LogManager::Flush() {
  // TODO: Your implementation.
  //after fluhsing a log buffer, the durable LSN should be adjsuted accordingly
    //get latch
    std::unique_lock<std::mutex> log_latch(logbuf_latch);

    //check if nothing to flush
    if (logbuf_offset == 0) {
      log_latch.unlock();
      return true;
    }

    //write and check if size correct
    ssize_t written = write(fd, logbuf, logbuf_offset);
    if (written != logbuf_offset) {
      LOG(ERROR) << "Flush failed";
      log_latch.unlock();
      return false;
    }

    fsync(fd);

    //update logging info
    durable_lsn = current_lsn; 
    //rest log buffer offset due to write
    logbuf_offset = 0;
    log_latch.unlock();
    return true;
}

}  // namespace yase
