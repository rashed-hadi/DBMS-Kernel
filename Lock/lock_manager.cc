
#include <Lock/lock_manager.h>
#include <Log/log_manager.h>

#include <thread>  // for sleep

namespace yase {

// Timestamp counter
std::atomic<uint64_t> Transaction::ts_counter(0);

// Active transactions list
std::list<Transaction *> Transaction::active_transactions;

// Static global lock manager instance
LockManager *LockManager::instance = nullptr;

LockManager::~LockManager() {
    // TODO: Your implementation
    for (auto &entry : lock_table) {
        if (entry.second) {
            delete entry.second;
        }
    }
    lock_table.clear();
}

bool LockManager::AcquireLock(Transaction *tx, RID &rid, LockRequest::Mode mode,
                              bool try_lock) {
    // TODO: Your implementation
    // Protect the lock table while accessing it
    std::unique_lock<std::mutex> table_lock(latch);

    // initial check
    if (tx == nullptr || !rid.IsValid()) {
        return false;
    }

    // get tx lock
    tx->t_latch.lock();

    // Using rid value to check if the lock exists or create a new entry
    uint64_t rid_value = rid.value;

    // if lock not found, add to manager (hash table)
    if (lock_table.find(rid_value) == lock_table.end()) {
        lock_table[rid_value] = new LockHead();
    }

    // get the lock from table
    LockHead *lock_head = lock_table[rid_value];

    // Protect the lock head while accessing it
    std::unique_lock<std::mutex> head_lock(lock_head->latch);

    // Release the lock table latch to move on to the lock head
    table_lock.unlock();

    // If the requested lock is already granted to the requesting transaction,
    // return true
    if (!lock_head->requests.empty()) {
        auto it = lock_head->requests.begin();
        while (it != lock_head->requests.end()) {
            if (it->requester == tx && it->mode == mode) {
                head_lock.unlock();
                tx->t_latch.unlock();
                return true;
            } else {
                ++it;
            }
        }
    }

    bool give_lock = false;

    // first situation nothing in requests
    if (lock_head->requests.empty()) {
        // give the lock right away and done nothing else ot do
        //  Add the transaction's lock request to the queue
        lock_head->requests.emplace_back(tx, mode, true);
        lock_head->current_mode = mode;
        tx->locks.push_back(rid);
        tx->t_latch.unlock();
        head_lock.unlock();
        return true;
    } else if (mode == LockRequest::Mode::SH) {
        // if not empty, we need to check with previous request to see if lock
        // can be granted
        auto &prev_req = lock_head->requests.back();
        if (prev_req.mode == LockRequest::Mode::SH &&
            prev_req.granted == true) {
            // here we know that we can give the lock to requester to share with
            // prev locks
            give_lock = true;
        }
    } else if (mode == LockRequest::Mode::XL) {
        // we know we cannot give this lock because queue is not empty so
        // someone is using the lock
        give_lock = false;
    }

    // If try_lock is true and the lock cannot be granted, return false
    if (try_lock && !give_lock) {
        // unlock latch
        head_lock.unlock();
        tx->t_latch.unlock();
        return false;
    }

    // Add the transaction's lock request to the queue
    lock_head->requests.emplace_back(tx, mode, give_lock);

    // Implement Wait-Die policy
    if (!give_lock) {
        auto it = lock_head->requests.begin();
        while (it != lock_head->requests.end()) {
            if ((it->granted.load() == true) && (tx->GetTimestamp() >= it->requester->GetTimestamp())) {
                // Current transaction is younger (higher timestamp) and must
                // remove it from queue
                auto it2 = lock_head->requests.begin();
                while (it2 != lock_head->requests.end()) {
                    if (it2->requester == tx && it2->mode == mode) {
                        lock_head->requests.erase(it2);
                        break;
                    }
                    ++it2;
                }
                head_lock.unlock();
                tx->t_latch.unlock();
                return false;
            } else {
                it++;
            }
        }

        // busy spin to wait for lock
        auto &request = lock_head->requests.back();

        // we have to add a timeout
        auto start_clock = std::chrono::steady_clock::now();

        head_lock.unlock();
        tx->t_latch.unlock();
        while (request.granted != true) {

            // check if waiting for more than 5 seconds
            auto clock_now = std::chrono::steady_clock::now();
            if (clock_now - start_clock > std::chrono::seconds(5)) {
                // timout so abort
                // remove it from queue
                head_lock.lock();
                tx->t_latch.lock();
                auto it1 = lock_head->requests.begin();
                while (it1 != lock_head->requests.end()) {
                    if (it1->requester == tx && it1->mode == mode) {
                        lock_head->requests.erase(it1);
                        break;
                    }
                    ++it1;
                }
                head_lock.unlock();
                tx->t_latch.unlock();
                return false;
            }

            // Sleep a little before retrying
            std::this_thread::sleep_for(std::chrono::milliseconds(10));
        }

        head_lock.lock();
        tx->t_latch.lock();    
        // add to transactions lock
        tx->locks.push_back(rid);
        // once its granted we can return true;
        tx->t_latch.unlock();
        head_lock.unlock();
        return true;
    }

    // add to transactions lock
    tx->locks.push_back(rid);
    // once its granted we can return true;
    tx->t_latch.unlock();
    head_lock.unlock();
    return true;

}

   

bool LockManager::ReleaseLock(Transaction *tx, RID &rid) {
    // TODO: Your implementation
    // Protect the lock table while accessing it
    std::unique_lock<std::mutex> table_lock(latch);

    // initial check
    if (tx == nullptr || !rid.IsValid()) {
        return false;
    }

    tx->t_latch.lock();

    // Using rid value to check if the lock exists
    uint64_t rid_value = rid.value;

    if (lock_table.find(rid_value) == lock_table.end()) {
        tx->t_latch.unlock();
        return false;  // Lock does not exist
    }

    LockHead *lock_head = lock_table[rid_value];

    // Protect the lock head while accessing it
    std::unique_lock<std::mutex> head_lock(lock_head->latch);

    // Release the lock table latch to move on to the lock head
    table_lock.unlock();

    // Look for the transaction's lock request in the queue
    auto it = lock_head->requests.begin();
    while (it != lock_head->requests.end()) {
        if (it->requester == tx && it->granted) {
            // Found the transaction's granted lock, remove it
            lock_head->requests.erase(it);

            // Update the lock mode if the queue is empty
            if (lock_head->requests.empty()) {
                lock_head->current_mode = LockRequest::Mode::NL;
                tx->t_latch.unlock();
                head_lock.unlock();
                return true;
            } else {
                // Assign the next request in FIFO order
                auto &next_request = lock_head->requests.front();
                // check if shared locks so no need to update anything
                if (next_request.granted == true) {
                    tx->t_latch.unlock();
                    head_lock.unlock();
                    return true;
                }
                // if not granted update
                next_request.granted = true;
                lock_head->current_mode =
                    static_cast<LockRequest::Mode>(next_request.mode);
                tx->t_latch.unlock();
                head_lock.unlock();
                return true;
            }
        } else {
            ++it;
        }
    }

    // Transaction does not hold the lock
    tx->t_latch.unlock();
    head_lock.unlock();
    return false;
}

bool Transaction::Commit() {
    // TODO: Your implementation
    // this function permanently stores all the changes made by tx
    // and release all locks by tx at once(2 phase locking) to prevent cascading
    // aborts

    // protecting lock table while accessing it
    //  std::unique_lock<std::mutex> table_lock(latch);

    // find all the records that are locked by tx via tx's lock list
    // release locks by calling releaseLock(tx, rid)
    //  letting other txs know that they can proceed
    //  need to release only after transaction is fully commited
    //  return false;

    auto *log = LogManager::Get();
    auto *lock_m = LockManager::Get();

    this->t_latch.lock();

    if (lock_m != nullptr) {
        lock_m->latch.lock();
    }

    // check if already commited
    if (this->IsCommitted()) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return true;
    }

    // set state to commited
    this->state = kStateCommitted;

    // remove transaction from active transactions
    active_tx_latch.lock();
    active_transactions.remove(this);
    active_tx_latch.unlock();

    // for the current txn, write commit log
    if (!log->LogCommit(this->GetTimestamp())) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return false;
    }

    // issue a flush
    if (!log->Flush()) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return false;
    }

    // write end log
    if (!log->LogEnd(this->GetTimestamp())) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return false;
    }

    // release locks in lock list

    if (lock_m != nullptr) {
        std::list<RID> locks_copy = this->locks;
        lock_m->latch.unlock();
        this->t_latch.unlock();
        for (RID &cur_rid : locks_copy) {
            lock_m->ReleaseLock(this, cur_rid);
        }
        lock_m->latch.lock();
        this->t_latch.lock();
    }

    if (lock_m != nullptr) {
        lock_m->latch.unlock();
    }

    this->t_latch.unlock();

    return true;
}

uint64_t Transaction::Abort() {
    // TODO: Your implementation
    // if tx fails due to deadlock or rollback all chnages needs to be undone
    // and all its locks must be released and need to implement wait-die to
    // prevent deadlocks make sure that waiting tx can proceed only after
    // aborted tx release all its locks

    auto *log = LogManager::Get();
    auto *lock_m = LockManager::Get();

    this->t_latch.lock();

    if (lock_m != nullptr) {
        lock_m->latch.lock();
    }
    // check if already commited
    if (this->IsAborted()) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return kInvalidTimestamp;
    }

    // set state to aborted
    this->state = kStateAborted;

    // remove transaction from active transactions
    active_tx_latch.lock();
    active_transactions.remove(this);
    active_tx_latch.unlock();

    // for the current txn, write commit log
    if (!log->LogAbort(this->GetTimestamp())) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return kInvalidTimestamp;
    }

    // issue a flush
    if (!log->Flush()) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return kInvalidTimestamp;
    }

    // write end log
    if (!log->LogEnd(this->GetTimestamp())) {
        if (lock_m != nullptr) {
            lock_m->latch.unlock();
        }
        this->t_latch.unlock();
        return kInvalidTimestamp;
    }

    // release locks in lock list
    if (lock_m != nullptr) {
        std::list<RID> locks_copy = this->locks;
        lock_m->latch.unlock();
        this->t_latch.unlock();
        for (RID &cur_rid : locks_copy) {
            lock_m->ReleaseLock(this, cur_rid);
        }
        lock_m->latch.lock();
        this->t_latch.lock();
    }

    if (lock_m != nullptr) {
        lock_m->latch.unlock();
    }
    this->t_latch.unlock();
    
    //return true;
    return this->GetTimestamp();
}

}  // namespace yase