// DBMS - Database Management System
// Author - Rashed Hadi

#include <fcntl.h>
#include <unistd.h>
#include "log_manager.h"

namespace dbms_kernel {

LogManager *LogManager::instance = nullptr;

LogManager::LogManager(const char *log_filename, uint32_t logbuf_mb) {
  //create a log file from params, if file exists open it for recovery
  fd = open(log_filename, O_CREAT | O_RDWR, 0644);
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
}

LogManager::~LogManager() {
  //flush buffer and any dynamically allocated mem be freed
  this->Flush();
  close(fd);
  delete[] logbuf;
}

bool LogManager::LogInsert(uint64_t tid, RID rid, const char *record, uint32_t length) {
  // null gaurd check
  if (record == nullptr && length > 0) {
    return false;
  }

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
    if (!Flush()) {
      return false;
    }
    //retry with flushed buffer
    return LogInsert(tid, rid, record, length);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  // LogRecord *record_header= (LogRecord *)record_location;
  // record_header->rid = rid.value;
  // record_header->tid = tid;
  // record_header->type = LogRecord::Insert;
  // record_header->payload_size = length;
  LogRecord *record_header = new (record_location) LogRecord(rid.value, tid, LogRecord::Insert, length);


  if (memcpy(record_header->payload, record, length) == nullptr) {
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
bool LogManager::LogUpdate(uint64_t tid, RID rid, const char *before, const char *after, uint32_t length) {
  // null gaurds check
  if ((before == nullptr || after == nullptr) && length > 0) {
    return false;

  }
  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  //check if record is too big
  uint32_t total_size = sizeof(LogRecord) + (2 * length) + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false;
  }

  //check if there is enough space in buffer
  if (logbuf_offset + total_size > logbuf_size) {
    log_latch.unlock();
    if (!Flush()) {
      return false;
    }
    //retry with flushed buffer
    return LogUpdate(tid, rid, before, after, length);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  LogRecord *record_header = new (record_location) LogRecord(rid.value, tid, LogRecord::Update, 2 * length);

  if (length > 0) {
    if (memcpy(record_header->payload, before, length) == nullptr ||
        memcpy(record_header->payload + length, after, length) == nullptr) {
        LOG(ERROR) << "memcopy failed in log inser";
        log_latch.unlock();
        return false;
      }
  }

  //write the LSN
  *(LSN *)(record_header->payload + (2 * length)) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogDelete(uint64_t tid, RID rid, const char *before, uint32_t length) {
  //initial null check
  if (before == nullptr && length > 0) {
    return false;
  }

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
    if (!Flush()) {
      return false;
    }
    //retry with flushed buffer
    return LogDelete(tid, rid, before, length);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;
  LogRecord *record_header = new (record_location) LogRecord(rid.value, tid, LogRecord::Delete, length);

  if (length > 0) {
    memcpy(record_header->payload, before, length);
  }

  //write the LSN
  *(LSN *)(record_header->payload + length) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogCommit(uint64_t tid) {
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
    if (!Flush()) {
      return false;
    }
    //retry with flushed buffer
    return LogCommit(tid);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  // record_header->rid = 0;
  // record_header->tid = tid;
  // record_header->type = LogRecord::Commit;
  // record_header->payload_size = 0;
  LogRecord *record_header = new (record_location) LogRecord(0, tid, LogRecord::Commit, 0);

  //write the LSN
  *(LSN *)(record_header->payload) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogAbort(uint64_t tid) {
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
  if (!Flush()) {
    return false;
  }
  //retry with flushed buffer
  return LogAbort(tid);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  //  record_header->rid = 0;
  //  record_header->tid = tid;
  //  record_header->type = LogRecord::Abort;
  //  record_header->payload_size = 0;
  LogRecord *record_header = new (record_location) LogRecord(0, tid, LogRecord::Abort, 0);

  //write the LSN
  *(LSN *)(record_header->payload) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::LogEnd(uint64_t tid) {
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
    if (!Flush()) {
      return false;
    }
    //retry with flushed buffer
    return LogEnd(tid);
  }

  //write the info to the buffer
  char *record_location = logbuf + logbuf_offset;

  //  record_header->rid = 0;
  //  record_header->tid = tid;
  //  record_header->type = LogRecord::End;
  //  record_header->payload_size = 0;
  LogRecord *record_header = new (record_location) LogRecord(0, tid, LogRecord::End, 0);

  //write the LSN
  *(LSN *)(record_header->payload) = current_lsn;

  //update log buffer info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

bool LogManager::Flush() {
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

bool LogManager::LogDirUpdate(uint64_t tid, PageId dir_pid, uint32_t entry_idx,
                              uint16_t old_free_slots, bool old_allocated, bool old_created,
                              uint16_t new_free_slots, bool new_allocated, bool new_created) {
  if (!dir_pid.IsValid()) {
    return false;
  }

  //get latch
  std::unique_lock<std::mutex> log_latch(logbuf_latch);

  // check if log is bigger than whole log buf
  uint32_t total_size = sizeof(LogRecord) + sizeof(DirUpdatePayload) + sizeof(LSN);
  if (total_size > logbuf_size) {
    log_latch.unlock();
    return false;
  }

  // check if there is enough space
  if (logbuf_offset + total_size > logbuf_size) {
    log_latch.unlock();
    if (!Flush()) {
      return false;
    }
    return LogDirUpdate(tid, dir_pid, entry_idx, old_free_slots, old_allocated,
                        old_created, new_free_slots, new_allocated, new_created);
  }

  char *record_location = logbuf + logbuf_offset;
  LogRecord *record_header = new (record_location) LogRecord(dir_pid.value, tid,
                                  LogRecord::DirUpdate, sizeof(DirUpdatePayload));

  // update payload
  DirUpdatePayload *p = (DirUpdatePayload *)record_header->payload;
  p->entry_idx = entry_idx;
  p->old_free_slots = old_free_slots;
  p->old_allocated = old_allocated;
  p->old_created = old_created;
  p->new_free_slots = new_free_slots;
  p->new_allocated = new_allocated;
  p->new_created = new_created;

  // write lsn
  *(LSN *)(record_header->payload + sizeof(DirUpdatePayload)) = current_lsn;

  // update logging info
  logbuf_offset += total_size;
  current_lsn += total_size;

  log_latch.unlock();
  return true;
}

LogRecord *LogManager::ReadRecord(uint64_t offset, uint64_t *next_offset) {
  if (next_offset == nullptr) {
    return nullptr;
  }

  // read just the fixed-size header so we can see payload_size.
  char header_buf[sizeof(LogRecord)];
  ssize_t header_read = pread(fd, header_buf, sizeof(LogRecord), offset);

  // check EOF or pread error
  if (header_read < static_cast<ssize_t>(sizeof(LogRecord))) {
    return nullptr;
  }

  // cast and get full size of log
  LogRecord *header = reinterpret_cast<LogRecord *>(header_buf);
  uint32_t full_size = sizeof(LogRecord) + header->payload_size + sizeof(LSN);

  // read whole log into a buffer
  char *buf = new char[full_size];
  ssize_t full_read = pread(fd, buf, full_size, offset);
  if (full_read < static_cast<ssize_t>(full_size)) {
    delete[] buf;
    return nullptr;
  }

  *next_offset = offset + full_size;
  return reinterpret_cast<LogRecord *>(buf);
}

bool LogManager::TruncateLog() {
  if (ftruncate(fd, 0) < 0) {
    LOG(ERROR) << "TruncateLog: ftruncate failed";
    return false;
  }
  lseek(fd, 0, SEEK_SET);
  logbuf_offset = 0;
  durable_lsn = 0;
  current_lsn = 0;
  return true;
}

}  // namespace dbms_kernel

