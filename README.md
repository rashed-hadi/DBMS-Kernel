# DBMS Kernel

A database storage engine written from scratch in C++17, implementing the core subsystems found in production relational databases: heap file storage, a buffer pool, record-level locking, write-ahead logging, and crash recovery.

## Architecture

### Storage

The storage layer is built in three levels from disk up to the user-facing API:

**BaseFile** handles raw disk I/O on fixed-size 4 KB pages by page number.

**File** builds on BaseFile, adding page allocation and free space tracking via directory pages. Each directory page holds 1024 entries, each recording the free slot count, allocation state, and creation state of a corresponding data page.

**Table** is the user-facing abstraction, exposing Insert, Read, Update, and Delete on fixed-size records. It uses the buffer manager to bring pages into memory and the file layer to allocate new pages when needed.

Pages use two layouts:

- **DataPage** records are packed left-to-right with a bit array tracking occupied slots growing right-to-left.
- **DirectoryPage** each hold 1024 entries tracking free space across a segment of data pages.

Records are addressed by a **RID**, a 64-bit value encoding a 32-bit file ID, 16-bit page number, and 16-bit slot ID, making any record in the system locatable from a single integer.

### Buffer Manager

Thread safe fixed-size buffer pool with LRU eviction where Pages are pinned while in use and unpinned when released. Dirty pages are flushed to disk on eviction or shutdown supports multiple registered files simultaneously.

### Index

An in-memory skip list mapping unclustered keys to RIDs with full CRUD and range scan support. Concurrent access uses per-level latches, allowing parallel reads across levels. Not yet integrated with the Table layer but would be the next step to allow for user queries in a full DBMS.

### Lock Manager

Record-level locking with shared (SH) and exclusive (XL) modes. Lock requests concurrently queue in FIFO order on a per-record lock head. Deadlock prevention uses wait-die where a younger transaction requesting a lock held by an older one is aborted rather than waiting, eliminating circular waits.

### Log Manager

Write-ahead log with an in-memory buffer flushed to a persistent log file. Supports Insert, Update, Delete, Commit, Abort, End, and DirectoryPage update records allowing for recovery to rebuild the data after a crash.

### Recovery

Three-phase ARIES-style recovery on startup:

1. **Analyze**: scan the log to reconstruct which transactions committed, aborted, or were in-flight at the time of the crash.
2. **Redo**: replay all operations from committed transactions to restore database state.
3. **Undo**: roll back all in-flight transactions using before-images from the log.

After recovery, dirty pages are flushed and the log is truncated.

## Build

**Dependencies:**
| Library | Purpose |
|---|---|
| CMake 3.10+ | Build system |
| GCC/Clang (C++17) | Compiler |
| [Google Test](https://github.com/google/googletest) | Unit testing framework |
| [glog](https://github.com/google/glog) | Logging |
| [gflags](https://github.com/gflags/gflags) | Command-line flag parsing |

```bash
mkdir build && cd build
cmake .. -DCMAKE_BUILD_TYPE=Debug
make -j$(nproc)
```

For a release build:

```bash
cmake .. -DCMAKE_BUILD_TYPE=Release
make -j$(nproc)
```

## Testing

Tests use Google Test across all five subsystems where concurrent components run an additional stress pass (5 repetitions, shuffled order) to surface non-deterministic race conditions.

```bash
cd build && make test
```

**Coverage (measured with lcov/gcov):**
| Metric | Result |
|---|---|
| Lines | 97.6% (5126 / 5253) |
| Functions | 100.0% (1277 / 1277) |
| Branches | 32.5% (5782 / 17790) |

> Branch coverage appears low due to compiler-generated branches from C++ exception handling and GTest macro internals, neither of which can be exercised by normal tests.

Run a specific suite:

```bash
./Tests/Storage/buffer_manager_test
./Tests/Storage/table_test
./Tests/Lock/lock_manager_test
./Tests/Log/log_manager_test
./Tests/Index/skiplist_test
./Tests/Recovery/recovery_test
```

## Future Work

**Buffer Pool Eviction**: the current buffer pool is fixed-size and does not resize at runtime. If all pages are pinned and a new page is requested, it fails. A production system would either support dynamic pool resizing or implement a more aggressive eviction strategy that can wait for a page to become unpinned.

**Checkpointed Recovery**: currently recovery replays the entire log from the previous session on every startup, then truncates it. A production system would periodically write checkpoints to mark a known stable state so recovery only needs to scan from the last checkpoint.
