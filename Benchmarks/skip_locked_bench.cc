#include "skip_locked_bench.h"
#include <glog/logging.h>
#include <gtest/gtest.h>
#include <random>

// Command line arguments defined using gflags:
DEFINE_uint64(threads, 1, "Number of worker threads");
DEFINE_uint64(seconds, 10, "Number of seconds to run the benchmark");
DEFINE_uint64(table_size, 10000, "Number of records to load in table");
DEFINE_uint64(bpool_pages, 50, "Number of buffer pool pages");
DEFINE_uint64(logbuf_mb, 1, "Size of log buffer in MB");
DEFINE_string(logfile, "skip_locked_bench.log", "Log file path and name");
DEFINE_string(tablefile, "skip_locked_bench.data", "Table file path and name");
DEFINE_uint64(scan_percent, 50,
              "Percentage of the scan transaction; remaining will be update");
DEFINE_uint64(scan_size, 20, "Number of keys to (attempt to) scan");

namespace yase {

SkipLockedBench::SkipLockedBench() : PerformanceTest(FLAGS_threads, FLAGS_seconds){
    // 1. Initialize benchmark including the base Performance Test class
    // 2. Create a table with the specified table file name (FLAGS_tablefile)
    // that stores 8-byte
    //    records
    // 3. Create an in-memory skiplist index that maps 8-byte keys to RIDs
    //
    // Note: use the provided [index] and [table] pointers defined
    // SkipLockedBench.
    //
    // TODO: Your implementation
    index = new SkipList(64, 64);
    table = new Table(FLAGS_tablefile, 64);
    Load();
}

SkipLockedBench::~SkipLockedBench() {
    // Any cleanup (if needed)
    //
    // TODO: Your implementation
    delete index;
    delete table;
}

void SkipLockedBench::Load() {
    // Populate the table with the specified number of records (by the
    // table_size parameter). For each record, also setup the key-RID mapping in
    // the previously created index.
    //
    // All keys are 8-byte unsigned integers (uint64_t) and should be converted
    // to big endian (e.g., using the __builtin_bswap64) being inserted into the
    // index, and after retrieved from the index. For simplicity, the n-th
    // record (count from 1) in the table should have a key of n.
    //
    // For any error that happened during loading, abort the program and output
    // an error message.
    //
    // TODO: Your implementation
    for (uint64_t i = 0; i < FLAGS_table_size; ++i) {
        char record[64];

        // insert into table
        RID rid = table->Insert(record);
        if (!rid.IsValid()) {
            LOG(ERROR) << "Load Failed invalid id";
            abort();
        }

        // swap for big endian
        uint64_t key = __builtin_bswap64(i);
        char key_buf[sizeof(uint64_t)];
        memcpy(key_buf, &key, sizeof(uint64_t));

        // insert into skiplist
        bool inserted =
            index->Insert(key_buf, reinterpret_cast<const char *>(&rid));
        if (inserted == false) {
            LOG(ERROR) << "Load Failed skiplist insert failed";
            abort();
        }
    }
}

void SkipLockedBench::WorkerRun(uint32_t thread_id) {
    // 1. Mark self as ready using the thread start barrier
    // 2. Wait (busy-spin) for other threads to become ready using the benchmark
    // start barrier
    // 3. Do real work until [shutdown] is set, by repeating the transaction mix
    // specified by
    //    [scan_percent].
    // 4. For each committed/aborted transaction, increment the
    // [ncommits]/[naborts] stats using
    //    [thread_id]
    // set as ready
    this->thread_start_barrier.fetch_add(1); 

    // wait till all ready
    while (bench_start_barrier.load() == false) {
        std::this_thread::yield();
    }

    // start real work
    while (shutdown.load() == false) {
        bool committed;
        // get random percent to check scan or update
        uint64_t op = rand() % 100;
        if (op < FLAGS_scan_percent) {
            committed = TxScan();
        } else {
            committed = TxUpdate();
        }

        // update the num commited /aborted counters
        if (committed == true) {
            ncommits[thread_id]++;
        } 
        else {
            naborts[thread_id]++;
        }
    }
}

bool SkipLockedBench::TxUpdate() {
    // Transaction profile: Read a single record.
    // 0. Start a transaction
    // 1. Randomly pick a key
    // 2. Update (blind write) the record represented by the key (any random
    // value)
    // 3. Commit the transaction
    //
    // If there an error occured in the above steps, abort the transaction and
    // return false
    //
    // TODO: Your implementation

    // start transaction and lock manager
    Transaction tx;
    LockManager *lm = LockManager::Get();

    // random key
    int key = __builtin_bswap64(rand() % FLAGS_table_size); //added bswap
    char key_buf[sizeof(int)];
    memcpy(key_buf, &key, sizeof(int));

    // blind write the record
    char payload[sizeof(RID)];
    bool found = index->Search(key_buf, payload);
    if (found == false) {
        tx.Abort();
        return false;
    }

    // aquire lock from lm
    RID rid = *reinterpret_cast<RID *>(payload);
    bool locked = lm->AcquireLock(&tx, rid, LockRequest::Mode::XL, false);
    if (locked == false) {
        tx.Abort();
        return false;
    }

    // update in table
    char new_record[64];
    if (!table->Update(rid, new_record)) {
        tx.Abort();
        lm->ReleaseLock(&tx, rid);
        return false;
    }

    // commit transaction
    tx.Commit();
    // release lock
    lm->ReleaseLock(&tx, rid);
    return true;
}

bool SkipLockedBench::TxScan() {
    // Transaction profile: Retrieve a range of records using "SCAN WITH SKIP
    // LOCKED" 0. Start a transaction
    // 1. Randomly pick a start key that is between [1, table_size - 20]
    // 2. Scan for another 20 keys following the start key (including the start
    // key); if the record is
    //    already locked, then skip it.
    // 3. Commit the transaction
    //
    // If there an error occured in the above steps, abort the transaction and
    // return false
    //
    // TODO: Your implementation

    // start transaction and lock manager
    Transaction tx;
    LockManager *lm = LockManager::Get();

    // get random key
    int start_key = __builtin_bswap64(rand() % (FLAGS_table_size - FLAGS_scan_size));
    char start_key_buf[sizeof(int)];
    memcpy(start_key_buf, &start_key, sizeof(int));

    // scan the scan size
    std::vector<std::pair<char *, char *>> records;
    index->Scan(start_key_buf, FLAGS_scan_size, true, &records);

    bool aquired_any = false;
    for (size_t i = 0; i < records.size(); ++i) {
        //char *key_ptr = records[i].first;
        char *payload_ptr = records[i].second;
        RID rid = *reinterpret_cast<RID *>(payload_ptr);
        bool aquired = lm->AcquireLock(&tx, rid, LockRequest::Mode::SH, true);
        if (aquired == true) {
            aquired_any = true;
            char new_record[64];
            table->Update(rid, new_record);
        }
    }

    if (aquired_any == false) {
        tx.Abort();
        return false;
    }

    bool committed = tx.Commit();
    for (std::list<RID>::iterator it = tx.locks.begin(); it != tx.locks.end();
         ++it) {
        lm->ReleaseLock(&tx, *it);
    }
    return committed;
}

}  // namespace yase

int main(int argc, char **argv) {
    ::google::InitGoogleLogging(argv[0]);
    ::testing::InitGoogleTest(&argc, argv);
    gflags::ParseCommandLineFlags(&argc, &argv, true);

    // Initialize buffer manager, lock manager and the log manager
    yase::BufferManager::Initialize(FLAGS_bpool_pages);
    yase::LockManager::Initialize();
    yase::LogManager::Initialize(FLAGS_logfile.c_str(), FLAGS_logbuf_mb);

    std::cout << "Setup: " << std::endl;
    std::cout << "  threads: " << FLAGS_threads << std::endl;
    std::cout << "  duration (s): " << FLAGS_seconds << "s" << std::endl;
    std::cout << "  buffer pool size (pages): " << FLAGS_bpool_pages
              << std::endl;
    std::cout << "  log buffer size (MB): " << FLAGS_logbuf_mb << std::endl;

    yase::SkipLockedBench test;
    test.Load();
    test.Run();

    // Uninitialize buffer manager, lock manager and log manager
    yase::LockManager::Uninitialize();
    yase::BufferManager::Uninitialize();
    std::cout << "log manager deinit";
    yase::LogManager::Uninitialize();

    return 0;
}
